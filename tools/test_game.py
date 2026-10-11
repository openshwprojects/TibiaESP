#!/usr/bin/env python3
"""Fake Tibia 7.72 client for the game server.

Logs a character into the game world, decodes the initial map, walks a few
steps, turns, speech and visual effects, answers one ping and logs out again.

Usage:
    test_game.py [host] [account] [password] [character] [--v770]

Defaults: host 192.168.0.213, account 1234, password 1234, character Test,
7.72 login layout. --v770 sends the 7.70 layout (OS and version inside the
RSA block), which is what the attached client does.
"""
import os
import random
import socket
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_login import E, N_CIPSOFT, xtea_decrypt, recv_exact, read_string  # noqa: E402

MASK = 0xFFFFFFFF
DELTA = 0x9E3779B9
GAME_PORT = 7172
VERSION = 772

DIR_NAMES = ["north", "east", "south", "west", "southwest", "southeast", "northwest", "northeast"]


def xtea_encrypt(buf, key):
    out = bytearray()
    for i in range(0, len(buf), 8):
        v0, v1 = struct.unpack_from("<II", buf, i)
        s = 0
        for _ in range(32):
            v0 = (v0 + (((((v1 << 4) & MASK) ^ (v1 >> 5)) + v1) ^ ((s + key[s & 3]) & MASK))) & MASK
            s = (s + DELTA) & MASK
            v1 = (v1 + (((((v0 << 4) & MASK) ^ (v0 >> 5)) + v0) ^ ((s + key[(s >> 11) & 3]) & MASK))) & MASK
        out += struct.pack("<II", v0, v1)
    return bytes(out)


def pack_string(s):
    data = s.encode("latin-1")
    return struct.pack("<H", len(data)) + data


def frame(payload, key):
    inner = struct.pack("<H", len(payload)) + payload
    inner += b"\x33" * ((8 - len(inner) % 8) % 8)
    enc = xtea_encrypt(inner, key)
    return struct.pack("<H", len(enc)) + enc


def read_frame(sock, key):
    (total,) = struct.unpack("<H", recv_exact(sock, 2))
    data = recv_exact(sock, total)
    plain = xtea_decrypt(data, key)
    (n,) = struct.unpack_from("<H", plain, 0)
    return plain[2:2 + n]


def build_game_login(account, password, character, key, v770=False):
    os_version = struct.pack("<HH", 2, 770 if v770 else VERSION)
    block = b"\x00" + struct.pack("<4I", *key)
    if v770:
        block += os_version                 # 7.70 keeps OS/version inside the RSA block
    block += b"\x00" + struct.pack("<I", account)
    block += pack_string(character) + pack_string(password)
    block += bytes(random.randrange(256) for _ in range(128 - len(block)))
    cipher = pow(int.from_bytes(block, "big"), E, N_CIPSOFT).to_bytes(128, "big")
    payload = b"\x0A" + (b"" if v770 else os_version) + cipher
    return struct.pack("<H", len(payload)) + payload


class Client:
    """Decodes server packets the way the real client would."""

    def __init__(self):
        self.pos = None
        self.player_id = None
        self.tiles_seen = 0
        self.creatures = []
        self.speech = []
        self.magic_effects = []
        self.animated_texts = []
        self.events = []

    # -- map ---------------------------------------------------------------
    def parse_creature_tail(self, buf, pos):
        health, direction = buf[pos], buf[pos + 1]
        pos += 2
        (looktype,) = struct.unpack_from("<H", buf, pos)
        pos += 2
        pos += 4 if looktype != 0 else 2
        pos += 2  # light
        (speed,) = struct.unpack_from("<H", buf, pos)
        pos += 2
        pos += 2  # skull, shield
        return pos, dict(health=health, direction=direction, looktype=looktype, speed=speed)

    def parse_map(self, buf, pos, x, y, z, width, height):
        floors = range(7, -1, -1) if z <= 7 else range(z - 2, min(15, z + 2) + 1)
        skip = 0
        for nz in floors:
            offset = z - nz
            for nx in range(width):
                for ny in range(height):
                    if skip > 0:
                        skip -= 1
                        continue
                    items = []
                    while True:
                        (v,) = struct.unpack_from("<H", buf, pos)
                        if (v & 0xFF00) == 0xFF00:
                            pos += 2
                            skip = v & 0xFF
                            break
                        pos += 2
                        if v in (0x61, 0x62):
                            if v == 0x61:
                                pos += 4  # creature to remove
                                (cid,) = struct.unpack_from("<I", buf, pos)
                                pos += 4
                                name, pos = read_string(buf, pos)
                            else:
                                (cid,) = struct.unpack_from("<I", buf, pos)
                                pos += 4
                                name = "(known)"
                            pos, info = self.parse_creature_tail(buf, pos)
                            info.update(id=cid, name=name, pos=(x + nx + offset, y + ny + offset, nz))
                            self.creatures.append(info)
                        else:
                            items.append(v)
                    if items:
                        self.tiles_seen += 1
        return pos

    # -- packets -----------------------------------------------------------
    def parse(self, body):
        pos = 0
        while pos < len(body):
            op = body[pos]
            pos += 1
            if op == 0x0A:
                self.player_id, beat, bugs = struct.unpack_from("<IHB", body, pos)
                pos += 7
                self.events.append("init: player id 0x%08X, beat %d ms" % (self.player_id, beat))
            elif op == 0x14:
                msg, pos = read_string(body, pos)
                self.events.append("login error: " + msg)
            elif op == 0x1E:
                self.events.append("ping")
            elif op == 0x64:
                x, y, z = struct.unpack_from("<HHB", body, pos)
                pos += 5
                self.pos = (x, y, z)
                pos = self.parse_map(body, pos, x - 8, y - 6, z, 18, 14)
                self.events.append("map: player at %d,%d,%d, %d tiles with ground" % (x, y, z, self.tiles_seen))
            elif op in (0x65, 0x67):
                x, y, z = self.pos
                pos = self.parse_map(body, pos, x - 8, y - 6 if op == 0x65 else y + 7, z, 18, 1)
                self.events.append("map row %s" % ("north" if op == 0x65 else "south"))
            elif op in (0x66, 0x68):
                x, y, z = self.pos
                pos = self.parse_map(body, pos, x + 9 if op == 0x66 else x - 8, y - 6, z, 1, 14)
                self.events.append("map column %s" % ("east" if op == 0x66 else "west"))
            elif op == 0x6B:
                x, y, z, stack, marker, cid, direction = struct.unpack_from("<HHBBHIB", body, pos)
                pos += 13
                self.events.append("creature 0x%08X turns %s" % (cid, DIR_NAMES[direction]))
            elif op == 0x6D:
                ox, oy, oz, stack, nx, ny, nz = struct.unpack_from("<HHBBHHB", body, pos)
                pos += 11
                self.pos = (nx, ny, nz)
                self.events.append("creature moves %d,%d,%d -> %d,%d,%d" % (ox, oy, oz, nx, ny, nz))
            elif op == 0x79:
                pos += 1
            elif op == 0x82:
                self.events.append("world light %d/%d" % (body[pos], body[pos + 1]))
                pos += 2
            elif op == 0x83:
                x, y, z, effect = struct.unpack_from("<HHBB", body, pos)
                pos += 6
                self.magic_effects.append(((x, y, z), effect))
                self.events.append("magic effect %d at %d,%d,%d" % (effect, x, y, z))
            elif op == 0x84:
                x, y, z, color = struct.unpack_from("<HHBB", body, pos)
                pos += 6
                text, pos = read_string(body, pos)
                self.animated_texts.append(((x, y, z), color, text))
                self.events.append("animated text color %d at %d,%d,%d: %s" % (color, x, y, z, text))
            elif op == 0x8D:
                pos += 6
            elif op == 0xA0:
                hp, maxhp, cap, exp, level, lvlpct, mana, maxmana, ml, mlpct, soul = struct.unpack_from("<HHHIHBHHBBB", body, pos)
                pos += 20
                self.events.append("stats: hp %d/%d, level %d, mana %d/%d, soul %d" % (hp, maxhp, level, mana, maxmana, soul))
            elif op == 0xA1:
                pos += 14
                self.events.append("skills")
            elif op == 0xAA:
                (statement_id,) = struct.unpack_from("<I", body, pos)
                pos += 4
                name, pos = read_string(body, pos)
                kind = body[pos]
                pos += 1
                if kind in (0x01, 0x02, 0x03, 0x10, 0x11):
                    pos += 5
                elif kind in (0x05, 0x0A, 0x0C, 0x0E):
                    pos += 2
                elif kind == 0x06:
                    pos += 4
                text, pos = read_string(body, pos)
                self.speech.append((statement_id, name, kind, text))
                self.events.append("speech %d: %s (type %d): %s" % (statement_id, name, kind, text))
            elif op == 0xB4:
                kind = body[pos]
                pos += 1
                text, pos = read_string(body, pos)
                self.events.append("message (type 0x%02X): %s" % (kind, text))
            elif op == 0xB5:
                self.events.append("walk cancelled, facing %s" % DIR_NAMES[body[pos]])
                pos += 1
            else:
                self.events.append("unknown opcode 0x%02X at %d of %d bytes, stopping" % (op, pos - 1, len(body)))
                break

    def flush(self):
        for e in self.events:
            print("   ", e)
        self.events = []


def main(argv):
    v770 = "--v770" in argv
    args = [a for a in argv[1:] if not a.startswith("--")]
    host = args[0] if len(args) > 0 else "192.168.0.213"
    account = int(args[1]) if len(args) > 1 else 1234
    password = args[2] if len(args) > 2 else "1234"
    character = args[3] if len(args) > 3 else "Test"

    key = [random.getrandbits(32) for _ in range(4)]
    client = Client()

    print("connecting to %s:%d as %s (account %d, %s login layout)" % (host, GAME_PORT, character, account, "7.70" if v770 else "7.72"))
    sock = socket.create_connection((host, GAME_PORT), timeout=8)
    sock.sendall(build_game_login(account, password, character, key, v770))

    print("initial state:")
    client.parse(read_frame(sock, key))
    client.flush()
    for c in client.creatures:
        print("    creature: %s id 0x%08X at %s facing %s, speed %d" % (c["name"], c["id"], c["pos"], DIR_NAMES[c["direction"]], c["speed"]))
    if client.player_id is None:
        print("no init packet received, giving up")
        return 1

    steps = [(b"\x65", "north"), (b"\x66", "east"), (b"\x6B", "southeast"), (b"\x68", "west")]
    for opcode, name in steps:
        print("walk %s:" % name)
        sock.sendall(frame(opcode, key))
        client.parse(read_frame(sock, key))
        client.flush()

    print("turn east:")
    sock.sendall(frame(b"\x70", key))
    client.parse(read_frame(sock, key))
    client.flush()

    speech_tests = [
        (0x01, "say", "hello from the fake client", "hello from the fake client"),
        (0x02, "whisper", "quiet test", "quiet test"),
        (0x03, "yell", "loud test", "LOUD TEST"),
    ]
    for kind, label, sent_text, expected_text in speech_tests:
        print("%s:" % label)
        before = len(client.speech)
        sock.sendall(frame(b"\x96" + bytes([kind]) + pack_string(sent_text), key))
        client.parse(read_frame(sock, key))
        client.flush()
        if len(client.speech) != before + 1:
            print("    missing speech response")
            return 1
        statement_id, speaker, received_kind, received_text = client.speech[-1]
        if statement_id == 0 or speaker != character or received_kind != kind or received_text != expected_text:
            print("    bad speech response: %r" % (client.speech[-1],))
            return 1

    print("effects test:")
    x, y, z = client.pos
    before_effects = len(client.magic_effects)
    before_texts = len(client.animated_texts)
    sock.sendall(frame(b"\x96\x01" + pack_string("!effects"), key))
    client.parse(read_frame(sock, key))
    client.flush()
    expected_effects = [
        ((x - 2, y - 1, z), 3),
        ((x,     y - 1, z), 5),
        ((x + 2, y - 1, z), 7),
        ((x - 2, y + 1, z), 8),
        ((x,     y + 1, z), 11),
        ((x + 2, y + 1, z), 13),
    ]
    if client.magic_effects[before_effects:] != expected_effects:
        print("    bad magic effects: %r" % (client.magic_effects[before_effects:],))
        return 1
    expected_text = ((x, y, z), 210, "Effects OK")
    if client.animated_texts[before_texts:] != [expected_text]:
        print("    bad animated text: %r" % (client.animated_texts[before_texts:],))
        return 1

    print("look at the ground:")
    sock.sendall(frame(b"\x8C" + struct.pack("<HHBHB", client.pos[0], client.pos[1], client.pos[2], 106, 0), key))
    client.parse(read_frame(sock, key))
    client.flush()

    print("waiting for a server ping:")
    client.parse(read_frame(sock, key))
    client.flush()
    sock.sendall(frame(b"\x1E", key))

    print("logout:")
    sock.sendall(frame(b"\x14", key))
    sock.settimeout(3)
    try:
        leftover = sock.recv(16)
    except (ConnectionError, socket.timeout) as exc:
        leftover = b""
        print("    (%s)" % exc)
    print("    server closed the connection" if not leftover else "    unexpected data after logout: %r" % leftover)
    sock.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
