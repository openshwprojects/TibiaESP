#!/usr/bin/env python3
"""Fake Tibia 7.72 client for the game server.

Logs a character into the game world, decodes the initial map, walks a few
inventory and nested containers, movement, speech and visual effects, then
answers one ping and logs out again.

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
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAP_ROOT = os.environ.get("TIBIAESP_MAP_ROOT", os.path.join(REPO_ROOT, "data", "realots-map"))
CLIENT_DAT = os.path.join(REPO_ROOT, "Tibia 7.7", "Tibia.dat")


def load_client_item_metadata():
    """Parse subtype and stack-order flags from the real 7.70 Tibia.dat."""
    subtype_ids = set()
    before_creature_ids = set()
    item_flags = {}
    ground_speeds = {}
    with open(CLIENT_DAT, "rb") as source:
        data = source.read()

    if len(data) < 12:
        raise ValueError("Tibia.dat header is truncated")
    signature, item_count, looktype_count, effect_count, missile_count = struct.unpack_from(
        "<I4H", data, 0
    )
    if signature != 0x439D5A33:
        raise ValueError("unexpected Tibia.dat signature 0x%08X" % signature)

    pos = 12

    def take_u8():
        nonlocal pos
        if pos >= len(data):
            raise ValueError("Tibia.dat ended inside a thing definition")
        value = data[pos]
        pos += 1
        return value

    def skip_u16(count=1):
        nonlocal pos
        pos += 2 * count
        if pos > len(data):
            raise ValueError("Tibia.dat ended inside flag data")

    def take_u16():
        nonlocal pos
        if pos + 2 > len(data):
            raise ValueError("Tibia.dat ended inside flag data")
        value = struct.unpack_from("<H", data, pos)[0]
        pos += 2
        return value

    def read_thing(thing_id, is_item):
        nonlocal pos
        flags = set()
        while True:
            flag = take_u8()
            if flag == 0xFF:
                break
            flags.add(flag)
            if flag == 0x00:
                ground_speeds[thing_id] = take_u16()
            elif flag in (0x08, 0x09, 0x19, 0x1C, 0x1D):
                skip_u16()
            elif flag in (0x15, 0x18):
                skip_u16(2)
            elif flag > 0x1E:
                raise ValueError("unknown Tibia.dat flag 0x%02X on thing %d" % (flag, thing_id))

        width = take_u8()
        height = take_u8()
        if width > 1 or height > 1:
            take_u8()  # exact sprite size
        layers = take_u8()
        pattern_x = take_u8()
        pattern_y = take_u8()
        pattern_z = take_u8()
        animation = take_u8()
        sprite_count = width * height * layers * pattern_x * pattern_y * pattern_z * animation
        skip_u16(sprite_count)

        if is_item:
            item_flags[thing_id] = flags
            if flags.intersection((0x05, 0x0A, 0x0B)):
                subtype_ids.add(thing_id)
            if flags.intersection((0x00, 0x01, 0x02, 0x03)):
                before_creature_ids.add(thing_id)

    for thing_id in range(100, item_count + 1):
        read_thing(thing_id, True)
    for count in (looktype_count, effect_count, missile_count):
        for thing_id in range(1, count + 1):
            read_thing(thing_id, False)
    if pos != len(data):
        raise ValueError("Tibia.dat has %d unparsed trailing bytes" % (len(data) - pos))
    return subtype_ids, before_creature_ids, item_flags, ground_speeds


# Client sprite ids whose Tibia.dat metadata requires a subtype byte. Keeping
# this independent from objects.srv catches server/client metadata drift.
SUBTYPE_ITEMS, BEFORE_CREATURE_ITEMS, CLIENT_ITEM_FLAGS, CLIENT_GROUND_SPEEDS = (
    load_client_item_metadata()
)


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


def read_item(buf, pos):
    (item_id,) = struct.unpack_from("<H", buf, pos)
    pos += 2
    count = 0
    if item_id in SUBTYPE_ITEMS:
        count = buf[pos]
        pos += 1
    return (item_id, count), pos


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


def read_until_moves(sock, key, client, count=1):
    """Consume interleaved pings until the requested movement replies arrive."""
    target = len(client.movement_stack_checks) + count
    while len(client.movement_stack_checks) < target:
        client.parse(read_frame(sock, key))


def read_until_tile_refresh(sock, key, client):
    """Consume interleaved packets until one complete tile refresh arrives."""
    target = len(client.tile_refreshes) + 1
    while len(client.tile_refreshes) < target:
        client.parse(read_frame(sock, key))


def drain_pending(sock, key, client, quiet=0.15):
    """Consume frames already queued by the previous step (e.g. the icons
    frame a spell sends after its stats) so strict one-frame steps line up."""
    import select
    while select.select([sock], [], [], quiet)[0]:
        client.parse(read_frame(sock, key))


def read_until_light(sock, key, client, count=1):
    """Consume inventory updates until the requested creature-light event."""
    target = len(client.light_updates) + count
    while len(client.light_updates) < target:
        client.parse(read_frame(sock, key))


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


def move_thing(from_pos, sprite_id, from_stackpos, to_pos, count):
    return b"\x78" + struct.pack(
        "<HHBHBHHBB",
        from_pos[0], from_pos[1], from_pos[2], sprite_id, from_stackpos,
        to_pos[0], to_pos[1], to_pos[2], count,
    )


def use_item(pos, sprite_id, stackpos, window_id):
    return b"\x82" + struct.pack(
        "<HHBHBB", pos[0], pos[1], pos[2], sprite_id, stackpos, window_id,
    )


class Client:
    """Decodes server packets the way the real client would."""

    def __init__(self):
        self.pos = None
        self.player_id = None
        self.tiles_seen = 0
        self.map_tiles = {}
        self.tile_refreshes = []
        self.movement_stack_checks = []
        self.walk_cancel_count = 0
        self.creatures = []
        self.inventory = {}
        self.containers = {}
        self.speech = []
        self.magic_effects = []
        self.animated_texts = []
        self.text_messages = []
        self.stats = []
        self.creature_lights = {}
        self.light_updates = []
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

    def parse_tile_description(self, buf, pos, tile_pos):
        """Decode one tile through its 0xFFxx end/skip marker."""
        items = []
        while True:
            (thing_id,) = struct.unpack_from("<H", buf, pos)
            if (thing_id & 0xFF00) == 0xFF00:
                pos += 2
                return pos, thing_id & 0xFF, items

            if thing_id in (0x61, 0x62):
                pos += 2
                if thing_id == 0x61:
                    pos += 4  # creature to remove
                    (cid,) = struct.unpack_from("<I", buf, pos)
                    pos += 4
                    name, pos = read_string(buf, pos)
                else:
                    (cid,) = struct.unpack_from("<I", buf, pos)
                    pos += 4
                    name = "(known)"
                pos, info = self.parse_creature_tail(buf, pos)
                info.update(id=cid, name=name, pos=tile_pos)
                self.creatures.append(info)
            else:
                item, pos = read_item(buf, pos)
                items.append(item)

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
                    tile_pos = (x + nx + offset, y + ny + offset, nz)
                    pos, skip, items = self.parse_tile_description(buf, pos, tile_pos)
                    if items:
                        self.tiles_seen += 1
                        self.map_tiles[tile_pos] = items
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
            elif op == 0x69:
                x, y, z = struct.unpack_from("<HHB", body, pos)
                pos += 5
                tile_pos = (x, y, z)
                pos, skip, items = self.parse_tile_description(body, pos, tile_pos)
                self.map_tiles[tile_pos] = items
                self.tile_refreshes.append((tile_pos, list(items)))
                self.events.append("tile refresh at %d,%d,%d: %d items (skip %d)" % (
                    x, y, z, len(items), skip))
            elif op == 0x6B:
                x, y, z, stack, marker, cid, direction = struct.unpack_from("<HHBBHIB", body, pos)
                pos += 13
                self.events.append("creature 0x%08X turns %s" % (cid, DIR_NAMES[direction]))
            elif op == 0x6D:
                ox, oy, oz, stack, nx, ny, nz = struct.unpack_from("<HHBBHHB", body, pos)
                pos += 11
                old_items = self.map_tiles.get((ox, oy, oz), [])
                expected_stack = sum(item[0] in BEFORE_CREATURE_ITEMS for item in old_items)
                self.movement_stack_checks.append(((ox, oy, oz), stack, expected_stack))
                self.pos = (nx, ny, nz)
                self.events.append("creature moves %d,%d,%d -> %d,%d,%d (stack %d)" % (
                    ox, oy, oz, nx, ny, nz, stack))
            elif op == 0x6E:
                cid = body[pos]
                pos += 1
                (container_item,) = struct.unpack_from("<H", body, pos)
                pos += 2
                name, pos = read_string(body, pos)
                capacity, has_parent, item_count = struct.unpack_from("<BBB", body, pos)
                pos += 3
                items = []
                for _ in range(item_count):
                    item, pos = read_item(body, pos)
                    items.append(item)
                self.containers[cid] = {
                    "item": container_item,
                    "name": name,
                    "capacity": capacity,
                    "has_parent": bool(has_parent),
                    "items": items,
                }
                self.events.append("container %d: %s (%d/%d items%s)" % (
                    cid, name, item_count, capacity, ", has parent" if has_parent else ""))
            elif op == 0x78:
                slot = body[pos]
                pos += 1
                item, pos = read_item(body, pos)
                self.inventory[slot] = item
                self.events.append("inventory slot %d: item %d%s" % (
                    slot, item[0], " x%d" % item[1] if item[1] else ""))
            elif op == 0x79:
                slot = body[pos]
                pos += 1
                self.inventory.pop(slot, None)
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
                creature_id, level, color = struct.unpack_from("<IBB", body, pos)
                pos += 6
                self.creature_lights[creature_id] = (level, color)
                self.light_updates.append((creature_id, level, color))
                self.events.append("creature 0x%08X light %d/%d" % (
                    creature_id, level, color))
            elif op == 0x8E:
                creature_id, looktype = struct.unpack_from("<IH", body, pos)
                pos += 6
                pos += 4 if looktype else 2
                self.events.append("creature 0x%08X outfit %d" % (creature_id, looktype))
            elif op == 0xA0:
                hp, maxhp, cap, exp, level, lvlpct, mana, maxmana, ml, mlpct, soul = struct.unpack_from("<HHHIHBHHBBB", body, pos)
                pos += 20
                self.stats.append((hp, maxhp, mana, maxmana))
                self.events.append("stats: hp %d/%d, level %d, mana %d/%d, soul %d" % (hp, maxhp, level, mana, maxmana, soul))
            elif op == 0xA1:
                pos += 14
                self.events.append("skills")
            elif op == 0xA2:
                icons = body[pos]
                pos += 1
                self.events.append("icons 0x%02X" % icons)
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
                self.text_messages.append((kind, text))
                self.events.append("message (type 0x%02X): %s" % (kind, text))
            elif op == 0xB5:
                self.events.append("walk cancelled, facing %s" % DIR_NAMES[body[pos]])
                pos += 1
                self.walk_cancel_count += 1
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
    if client.stats != [(185, 185, 100, 100)]:
        print("bad initial health/mana stats: %r" % (client.stats,))
        return 1
    if os.path.isdir(os.path.join(MAP_ROOT, "origmap")) and client.pos != (32097, 32219, 7):
        print("original map data exists but server used unexpected start: %r" % (client.pos,))
        return 1

    expected_inventory = {
        1: (3351, 0), 2: (3572, 0), 3: (2854, 0), 4: (3358, 0),
        5: (3264, 0), 6: (3412, 0), 7: (3362, 0), 8: (3552, 0),
        9: (3007, 0), 10: (3447, 20),
    }
    if client.inventory != expected_inventory:
        print("bad initial inventory: %r" % (client.inventory,))
        return 1

    print("open backpack:")
    sock.sendall(frame(use_item((0xFFFF, 3, 0), 2854, 0, 0), key))
    client.parse(read_frame(sock, key))
    client.flush()
    backpack = client.containers.get(0)
    if not backpack or backpack["item"] != 2854 or backpack["capacity"] != 20 or backpack["has_parent"]:
        print("    bad backpack header: %r" % (backpack,))
        return 1
    if backpack["items"] != [(3003, 0), (3031, 75), (2853, 0),
                             (3577, 1), (2874, 7)]:
        print("    bad backpack contents: %r" % (backpack["items"],))
        return 1

    print("open nested bag:")
    sock.sendall(frame(use_item((0xFFFF, 0x40, 2), 2853, 0, 1), key))
    client.parse(read_frame(sock, key))
    client.flush()
    bag = client.containers.get(1)
    if not bag or bag["item"] != 2853 or bag["capacity"] != 8 or not bag["has_parent"]:
        print("    bad nested bag header: %r" % (bag,))
        return 1
    if bag["items"] != [(3031, 37), (3585, 1), (3600, 1),
                        (2920, 0), (3046, 0)]:
        print("    bad nested bag contents: %r" % (bag["items"],))
        return 1

    print("toggle and equip a source-backed torch:")
    sock.sendall(frame(use_item((0xFFFF, 0x41, 3), 2920, 0, 1), key))
    client.parse(read_frame(sock, key))
    if client.containers[1]["items"][3] != (2921, 0):
        print("    torch did not change to its lit stage")
        return 1
    before_light = len(client.light_updates)
    sock.sendall(frame(move_thing((0xFFFF, 0x41, 3), 2921, 0,
                                  (0xFFFF, 10, 0), 1), key))
    read_until_light(sock, key, client)
    if (client.inventory.get(10) != (2921, 0) or
            client.creature_lights.get(client.player_id) != (7, 206) or
            len(client.light_updates) != before_light + 1):
        print("    equipped torch did not emit catalogue light")
        return 1
    sock.sendall(frame(use_item((0xFFFF, 10, 0), 2921, 0, 0), key))
    read_until_light(sock, key, client)
    if (client.inventory.get(10) != (2920, 0) or
            client.creature_lights.get(client.player_id) != (0, 0)):
        print("    equipped torch did not turn off")
        return 1
    sock.sendall(frame(move_thing((0xFFFF, 0x41, 3), 3447, 0,
                                  (0xFFFF, 10, 0), 20), key))
    client.parse(read_frame(sock, key))
    if (client.inventory.get(10) != (3447, 20) or
            client.containers[1]["items"][3] != (2920, 0)):
        print("    torch/arrow exchange did not restore equipment")
        return 1

    print("toggle and equip the source-backed magic light wand:")
    sock.sendall(frame(use_item((0xFFFF, 0x41, 4), 3046, 0, 1), key))
    client.parse(read_frame(sock, key))
    before_light = len(client.light_updates)
    sock.sendall(frame(move_thing((0xFFFF, 0x41, 4), 3047, 0,
                                  (0xFFFF, 10, 0), 1), key))
    read_until_light(sock, key, client)
    if (client.inventory.get(10) != (3047, 0) or
            client.creature_lights.get(client.player_id) != (8, 209) or
            len(client.light_updates) != before_light + 1):
        print("    equipped magic light wand did not emit catalogue light")
        return 1

    print("item light wins an equal-level spell tie:")
    before_light = len(client.light_updates)
    before_stats = len(client.stats)
    sock.sendall(frame(b"\x96\x01" + pack_string("utevo gran lux"), key))
    # Earlier steps may leave a stats frame queued; wait for the cast's own
    # mana deduction rather than for the first stats frame to arrive.
    while len(client.stats) == before_stats or client.stats[-1][2] != 40:
        client.parse(read_frame(sock, key))
    if (len(client.light_updates) != before_light or
            client.creature_lights.get(client.player_id) != (8, 209) or
            client.stats[-1] != (185, 185, 40, 100)):
        print("    spell incorrectly replaced equal-level item light: lights %d->%d %r stats %r" % (
              before_light, len(client.light_updates), client.creature_lights.get(client.player_id), client.stats[-1]))
        return 1

    sock.sendall(frame(use_item((0xFFFF, 10, 0), 3047, 0, 0), key))
    read_until_light(sock, key, client)
    if (client.inventory.get(10) != (3046, 0) or
            client.creature_lights.get(client.player_id) != (8, 215)):
        print("    turning off wand did not reveal spell light")
        return 1
    sock.sendall(frame(move_thing((0xFFFF, 0x41, 4), 3447, 0,
                                  (0xFFFF, 10, 0), 20), key))
    client.parse(read_frame(sock, key))
    if (client.inventory.get(10) != (3447, 20) or
            client.containers[1]["items"][3:] != [(2920, 0), (3046, 0)] or
            client.creature_lights.get(client.player_id) != (8, 215)):
        print("    portable-light test did not restore starter equipment")
        return 1

    drain_pending(sock, key, client)
    client.flush()
    print("refresh nested bag:")
    sock.sendall(frame(b"\xCA\x01", key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.containers.get(1) != bag:
        print("    refreshed bag changed: %r" % (client.containers.get(1),))
        return 1

    print("navigate nested bag up:")
    sock.sendall(frame(b"\x88\x01", key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.containers.get(1, {}).get("item") != 2854:
        print("    parent backpack was not opened in window 1")
        return 1

    print("look at equipped helmet:")
    before_messages = len(client.text_messages)
    sock.sendall(frame(b"\x8C" + struct.pack("<HHBHB", 0xFFFF, 1, 0, 3351, 0), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.text_messages[before_messages:] != [(0x16, "You see a steel helmet.")]:
        print("    bad inventory look response: %r" % (client.text_messages[before_messages:],))
        return 1

    print("move helmet into backpack:")
    sock.sendall(frame(move_thing((0xFFFF, 1, 0), 3351, 0,
                                  (0xFFFF, 0x40, 0xFF), 1), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if 1 in client.inventory or client.containers[0]["items"][-1] != (3351, 0):
        print("    helmet did not move into backpack")
        return 1

    print("move helmet back to equipment:")
    sock.sendall(frame(move_thing((0xFFFF, 0x40, 5), 3351, 0,
                                  (0xFFFF, 1, 0), 1), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.inventory.get(1) != (3351, 0) or len(client.containers[0]["items"]) != 5:
        print("    helmet did not move back to slot 1")
        return 1

    print("reject incompatible body-slot exchange:")
    before_messages = len(client.text_messages)
    sock.sendall(frame(move_thing((0xFFFF, 5, 0), 3264, 0,
                                  (0xFFFF, 1, 0), 1), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.inventory.get(1) != (3351, 0) or client.inventory.get(5) != (3264, 0):
        print("    incompatible sword/helmet exchange was accepted: %r" % (client.inventory,))
        return 1
    if client.text_messages[before_messages:] != [(0x14, "Sorry, not possible.")]:
        print("    missing equipment rejection message: %r" % (client.text_messages[before_messages:],))
        return 1

    print("exchange occupied hand slots:")
    sock.sendall(frame(move_thing((0xFFFF, 5, 0), 3264, 0,
                                  (0xFFFF, 6, 0), 1), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.inventory.get(5) != (3412, 0) or client.inventory.get(6) != (3264, 0):
        print("    hand-slot exchange failed: %r" % (client.inventory,))
        return 1
    sock.sendall(frame(move_thing((0xFFFF, 5, 0), 3412, 0,
                                  (0xFFFF, 6, 0), 1), key))
    client.parse(read_frame(sock, key))
    client.flush()

    print("put an ordinary item in the permissive ammo slot:")
    sock.sendall(frame(move_thing((0xFFFF, 0x40, 0), 3003, 0,
                                  (0xFFFF, 10, 0), 1), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.inventory.get(10) != (3003, 0) or client.containers[0]["items"][0] != (3447, 20):
        print("    ammo slot did not accept rope: %r" % (client.inventory,))
        return 1
    sock.sendall(frame(move_thing((0xFFFF, 0x40, 0), 3447, 0,
                                  (0xFFFF, 10, 0), 20), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.inventory.get(10) != (3447, 20) or client.containers[0]["items"][0] != (3003, 0):
        print("    ammo-slot exchange did not restore inventory")
        return 1

    print("split and merge arrow stack:")
    sock.sendall(frame(move_thing((0xFFFF, 10, 0), 3447, 0,
                                  (0xFFFF, 0x40, 0xFF), 10), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.inventory.get(10) != (3447, 10) or client.containers[0]["items"][-1] != (3447, 10):
        print("    arrow split failed")
        return 1
    sock.sendall(frame(move_thing((0xFFFF, 0x40, 5), 3447, 0,
                                  (0xFFFF, 10, 0), 10), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.inventory.get(10) != (3447, 20) or len(client.containers[0]["items"]) != 5:
        print("    arrow merge failed")
        return 1

    print("eat meat:")
    before_speech = len(client.speech)
    sock.sendall(frame(use_item((0xFFFF, 0x40, 3), 3577, 0, 0), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.containers[0]["items"] != [(3003, 0), (3031, 75),
                                         (2853, 0), (2874, 7)]:
        print("    meat was not consumed: %r" % (client.containers[0]["items"],))
        return 1
    if len(client.speech) != before_speech + 1 or client.speech[-1][2:] != (0x10, "Munch."):
        print("    bad eating speech: %r" % (client.speech[-1:],))
        return 1

    print("eat apple and bread from nested bag:")
    sock.sendall(frame(use_item((0xFFFF, 0x40, 2), 2853, 0, 1), key))
    client.parse(read_frame(sock, key))
    client.flush()
    for sprite_id, sound in ((3585, "Yum."), (3600, "Crunch.")):
        before_speech = len(client.speech)
        sock.sendall(frame(use_item((0xFFFF, 0x41, 1), sprite_id, 0, 1), key))
        client.parse(read_frame(sock, key))
        client.flush()
        if len(client.speech) != before_speech + 1 or client.speech[-1][2:] != (0x10, sound):
            print("    bad eating speech for %d: %r" % (sprite_id, client.speech[-1:]))
            return 1
    if client.containers[1]["items"] != [(3031, 37),
                                         (2920, 0), (3046, 0)]:
        print("    nested food was not consumed: %r" % (client.containers[1]["items"],))
        return 1

    print("drop rope on an adjacent floor tile and pick it back up:")
    x, y, z = client.pos
    creature_positions = set(creature["pos"] for creature in client.creatures)
    drop_pos = next((candidate for candidate in (
        (x, y - 1, z), (x + 1, y, z), (x, y + 1, z), (x - 1, y, z),
    ) if candidate in client.map_tiles and
        candidate not in creature_positions and
        len(client.map_tiles[candidate]) < 9), None)
    if drop_pos is None:
        print("    no suitable adjacent tile was decoded")
        return 1
    original_tile = list(client.map_tiles[drop_pos])

    sock.sendall(frame(move_thing((0xFFFF, 0x40, 0), 3003, 0,
                                  drop_pos, 1), key))
    read_until_tile_refresh(sock, key, client)
    client.flush()
    dropped_tile = client.map_tiles.get(drop_pos, [])
    if dropped_tile != original_tile + [(3003, 0)]:
        print("    dropped rope missing from refreshed tile: %r -> %r" % (
            original_tile, dropped_tile))
        return 1
    if client.containers[0]["items"] != [(3031, 75), (2853, 0), (2874, 7)]:
        print("    dropped rope remained in backpack: %r" % (
            client.containers[0]["items"],))
        return 1

    rope_stackpos = len(original_tile)
    sock.sendall(frame(move_thing(drop_pos, 3003, rope_stackpos,
                                  (0xFFFF, 0x40, 0xFF), 1), key))
    read_until_tile_refresh(sock, key, client)
    client.flush()
    if client.map_tiles.get(drop_pos, []) != original_tile:
        print("    picked-up rope remained on refreshed tile: %r" % (
            client.map_tiles.get(drop_pos, []),))
        return 1
    if client.containers[0]["items"] != [(3031, 75), (2853, 0),
                                         (2874, 7), (3003, 0)]:
        print("    picked-up rope was not appended to backpack: %r" % (
            client.containers[0]["items"],))
        return 1

    sock.sendall(frame(b"\x87\x00", key))
    sock.sendall(frame(b"\x87\x01", key))

    steps = [(b"\x65", "north"), (b"\x66", "east"), (b"\x6B", "southeast"), (b"\x68", "west")]
    for opcode, name in steps:
        print("walk %s:" % name)
        sock.sendall(frame(opcode, key))
        read_until_moves(sock, key, client)
        client.flush()

    print("walk across a decorated tile:")
    # A real 7.7 client can submit more than one pre-walk before receiving the
    # first acknowledgement. Exercise that burst separately from lockstep IO.
    for opcode in [b"\x65"] * 3:
        sock.sendall(frame(opcode, key))
    read_until_moves(sock, key, client, 3)
    for opcode in [b"\x65"] * 2 + [b"\x66", b"\x68"]:
        sock.sendall(frame(opcode, key))
        read_until_moves(sock, key, client)
    client.flush()
    decorated_checks = [check for check in client.movement_stack_checks if check[2] > 1]
    if not decorated_checks or any(actual != expected for _, actual, expected in decorated_checks):
        print("    bad decorated-tile stack positions: %r" % (decorated_checks,))
        return 1

    print("four-step map-click/autowalk:")
    before_pos = client.pos
    sock.sendall(frame(b"\x64\x04\x07\x07\x03\x03", key))
    read_until_moves(sock, key, client, 4)
    client.flush()
    if client.pos != before_pos:
        print("    autowalk did not return to its starting tile: %r -> %r" % (before_pos, client.pos))
        return 1

    print("cancel an in-progress map-click route:")
    before_cancel = client.walk_cancel_count
    before_moves = len(client.movement_stack_checks)
    sock.sendall(frame(b"\x64\x02\x07\x07", key))
    read_until_moves(sock, key, client)
    sock.sendall(frame(b"\x69", key))
    while client.walk_cancel_count == before_cancel:
        client.parse(read_frame(sock, key))
    client.flush()
    if len(client.movement_stack_checks) != before_moves + 1:
        print("    stop did not clear the remaining autowalk step")
        return 1
    sock.sendall(frame(b"\x65", key))
    read_until_moves(sock, key, client)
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
        # A nearby NPC may answer a greeting in the same coalesced frame, so
        # look for the player's own echo among the new statements.
        while not any(s[1] == character for s in client.speech[before:]):
            client.parse(read_frame(sock, key))
        client.flush()
        own = [s for s in client.speech[before:] if s[1] == character][0]
        statement_id, speaker, received_kind, received_text = own
        if statement_id == 0 or speaker != character or received_kind != kind or received_text != expected_text:
            print("    bad speech response: %r" % (own,))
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

    print("all effects test:")
    before_effects = len(client.magic_effects)
    before_texts = len(client.animated_texts)
    sock.sendall(frame(b"\x96\x01" + pack_string("!effects all"), key))
    client.parse(read_frame(sock, key))
    client.flush()
    expected_effects = [
        ((x + (effect % 5 - 2) * 2, y + (effect // 5 - 2) * 2, z), effect + 1)
        for effect in range(25)
    ]
    if client.magic_effects[before_effects:] != expected_effects:
        print("    bad full effects grid: %r" % (client.magic_effects[before_effects:],))
        return 1
    expected_text = ((x, y - 5, z), 210, "Effects 0-24")
    if client.animated_texts[before_texts:] != [expected_text]:
        print("    bad full-grid label: %r" % (client.animated_texts[before_texts:],))
        return 1

    print("single effect test:")
    before_effects = len(client.magic_effects)
    before_texts = len(client.animated_texts)
    sock.sendall(frame(b"\x96\x01" + pack_string("!effect 17"), key))
    client.parse(read_frame(sock, key))
    client.flush()
    if client.magic_effects[before_effects:] != [((x, y, z), 18)]:
        print("    bad single effect: %r" % (client.magic_effects[before_effects:],))
        return 1
    expected_text = ((x, y, z), 210, "Effect 17")
    if client.animated_texts[before_texts:] != [expected_text]:
        print("    bad single-effect label: %r" % (client.animated_texts[before_texts:],))
        return 1

    print("look at the current tile (server resolves the top-visible thing):")
    sock.sendall(frame(b"\x8C" + struct.pack(
        "<HHB", client.pos[0], client.pos[1], client.pos[2]), key))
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
