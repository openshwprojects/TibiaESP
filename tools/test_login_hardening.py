#!/usr/bin/env python3
"""Account, registration and login hardening regression.

Runs against a freshly started server (tools/run_tests.py sets
TIBIAESP_STATE_ROOT so accounts.dat can be inspected):

  * registration (/api/register): Tibia name rules and capitalisation,
    reserved, creature and duplicate names, account-number range, salted
    password hashes on disk, and no password reset through re-registration
  * login server: wrong passwords disable the account for five minutes
    (CipSoft "Account disabled for five minutes. Please wait.")
  * game server: "Accountnumber or password is not correct.", one character
    per account in the world, malformed RSA blocks
  * a full player pool answers with the 0x16 waiting list instead of a
    silent disconnect
  * finally, repeated failures block the whole address for 30 minutes

    python tools/test_login_hardening.py [host]
"""
import json
import os
import random
import socket
import struct
import sys
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import build_game_login, read_frame, read_string
from test_login import N_CIPSOFT, build_login_packet, recv_exact, xtea_decrypt
from test_multiplayer import TestFailure, require

HTTP_PORT = 8080


def register(host, account, password, name):
    body = json.dumps({"account": account, "password": password, "name": name}).encode()
    req = urllib.request.Request("http://%s:%d/api/register" % (host, HTTP_PORT), data=body,
                                 headers={"Content-Type": "application/json",
                                          "Accept": "application/json"})
    with urllib.request.urlopen(req, timeout=5) as resp:
        return json.loads(resp.read().decode())


def login_server(host, account, password):
    """Return ("error", text) or ("chars", [names]) from port 7171."""
    key = [random.getrandbits(32) for _ in range(4)]
    with socket.create_connection((host, 7171), timeout=5) as sock:
        sock.sendall(build_login_packet(account, password, key, N_CIPSOFT, 770))
        (total,) = struct.unpack("<H", recv_exact(sock, 2))
        plain = xtea_decrypt(recv_exact(sock, total), key)
    (size,) = struct.unpack_from("<H", plain, 0)
    body = plain[2:2 + size]
    pos = 0
    names = []
    while pos < len(body):
        opcode = body[pos]
        pos += 1
        if opcode == 0x0A:
            return "error", read_string(body, pos)[0]
        if opcode == 0x14:
            pos = read_string(body, pos)[1]
        elif opcode == 0x64:
            count = body[pos]
            pos += 1
            for _ in range(count):
                name, pos = read_string(body, pos)
                pos = read_string(body, pos)[1] + 6
                names.append(name)
            pos += 2
        else:
            raise TestFailure("unexpected login opcode 0x%02X" % opcode)
    return "chars", names


def game_login(host, account, password, name):
    """Return (sock, key, first_opcode, payload) for a game login."""
    key = [random.getrandbits(32) for _ in range(4)]
    sock = socket.create_connection((host, 7172), timeout=5)
    sock.sendall(build_game_login(account, password, name, key, v770=True))
    body = read_frame(sock, key)
    return sock, key, body[0], body


def game_error(host, account, password, name):
    sock, _, opcode, body = game_login(host, account, password, name)
    sock.close()
    require(opcode == 0x14, "expected a login error, got opcode 0x%02X" % opcode)
    return read_string(body, 1)[0]


def test_registration(host, state_root):
    ok = register(host, 777777, "secret1", "john  doe")
    require(ok.get("created") and ok.get("character") == "John Doe",
            "registration did not normalise the name: %r" % ok)
    for bad_name, reason in (("Bob2", "digits"), ("GM Bob", "reserved prefix"),
                             ("Cipfried", "NPC name"), ("Rat", "monster name"),
                             ("x", "too short")):
        res = register(host, 777778, "pw", bad_name)
        require(not res.get("created"), "%s accepted (%s): %r" % (bad_name, reason, res))
    res = register(host, 4294967296 + 1234, "pw", "Wrapped Number")
    require(not res.get("created"), "out-of-range account number accepted: %r" % res)
    print("  [PASS] registration enforces Tibia name rules and account range")

    if state_root:
        text = open(os.path.join(state_root, "accounts.dat"), encoding="latin-1").read()
        require("$5$" in text and "secret1" not in text,
                "accounts.dat must hold a salted hash, not the password: %r" % text)
        print("  [PASS] accounts.dat stores salted SHA-256, never the plain password")

    res = register(host, 777777, "hijack", "John Doe")
    require(not res.get("created"), "re-registration with another password succeeded: %r" % res)
    kind, chars = login_server(host, 777777, "secret1")
    require(kind == "chars" and chars == ["John Doe"], "original password stopped working: %r" % chars)
    kind, _ = login_server(host, 777777, "hijack")
    require(kind == "error", "attacker password was accepted")
    print("  [PASS] re-registering cannot reset an existing password")

    res = register(host, 777777, "secret1", "Jane Doe")
    require(res.get("created"), "owner could not add a second character: %r" % res)
    kind, chars = login_server(host, 777777, "secret1")
    require(sorted(chars) == ["Jane Doe", "John Doe"], "character list %r" % chars)
    print("  [PASS] owner adds a second character with the account password")


def test_one_character_per_account(host):
    sock, key, opcode, _ = game_login(host, 777777, "secret1", "John Doe")
    require(opcode == 0x0A, "John Doe could not enter the game (opcode 0x%02X)" % opcode)
    text = game_error(host, 777777, "secret1", "Jane Doe")
    require("only login with one character" in text, "second character was let in: %r" % text)
    sock.sendall(b"")
    sock.close()
    print("  [PASS] one character per account in the world: %r" % text.replace("\n", " "))


def test_game_wrong_password(host):
    text = game_error(host, 1235, "wrong", "Test2")
    require(text == "Accountnumber or password is not correct.", "message %r" % text)
    print("  [PASS] game server rejects wrong passwords with the CipSoft message")


def test_account_lockout(host):
    for _ in range(5):
        kind, text = login_server(host, 1236, "bad-guess")
        require(kind == "error", "wrong password accepted")
    kind, text = login_server(host, 1236, "1236")
    require(kind == "error" and text == "Account disabled for five minutes. Please wait.",
            "account not disabled after five failures: %r %r" % (kind, text))
    text = game_error(host, 1236, "1236", "Test3")
    require(text == "Account disabled for five minutes. Please wait.",
            "game server ignored the account lockout: %r" % text)
    kind, chars = login_server(host, 1234, "1234")
    require(kind == "chars", "lockout spilled over to another account")
    print("  [PASS] five wrong passwords disable the account for five minutes")


def test_malformed_rsa(host):
    payload = b"\x01" + struct.pack("<HH", 2, 770) + b"\x00" * 12 + os.urandom(128)
    with socket.create_connection((host, 7171), timeout=5) as sock:
        sock.sendall(struct.pack("<H", len(payload)) + payload)
        sock.settimeout(3)
        try:
            data = sock.recv(64)
        except socket.timeout:
            data = b"timeout"
        require(data == b"", "garbage RSA block got a reply: %r" % data[:16])
    kind, _ = login_server(host, 1234, "1234")
    require(kind == "chars", "server unusable after a garbage RSA block")
    print("  [PASS] garbage RSA blocks are dropped")


def test_waiting_list(host):
    idle = []
    try:
        # Unauthenticated sockets occupy game sessions until their login
        # deadline; fill every slot, then a real login must be queued.
        pool_cap = 64
        try:
            with urllib.request.urlopen("http://%s:%d/api/status" % (host, HTTP_PORT), timeout=5) as resp:
                st = json.loads(resp.read().decode())
                pool_cap = max(1, int(st.get("max_players", 64)) - int(st.get("player_count", 0)))
        except Exception:
            pass
        for idx in range(pool_cap):
            idle.append(socket.create_connection((host, 7172), timeout=5))
            if (idx & 63) == 63:
                time.sleep(0.01)
        time.sleep(0.3)
        sock, key, opcode, body = game_login(host, 1234, "1234", "Test")
        sock.close()
        require(opcode == 0x16, "full pool answered with opcode 0x%02X" % opcode)
        text, pos = read_string(body, 1)
        retry = body[pos]
        require("waiting list" in text and retry > 0, "waiting list packet %r %d" % (text, retry))
        print("  [PASS] full player pool answers 0x16 %r (retry %ds)" %
              (text.replace("\n", " "), retry))
    finally:
        for s in idle:
            s.close()
    time.sleep(0.5)


def test_ip_block(host):
    for i in range(15):
        login_server(host, 880000 + i, "nope")
    kind, text = login_server(host, 1234, "1234")
    require(kind == "error" and text == "IP address blocked for 30 minutes. Please wait.",
            "address not blocked after 15 failures: %r %r" % (kind, text))
    print("  [PASS] fifteen failures from one address block it for 30 minutes")


def run(host):
    state_root = os.environ.get("TIBIAESP_STATE_ROOT")
    test_registration(host, state_root)
    test_one_character_per_account(host)
    test_game_wrong_password(host)
    test_account_lockout(host)
    test_malformed_rsa(host)
    test_waiting_list(host)
    test_ip_block(host)                     # last: blocks 127.0.0.1
    print("PASS: login hardening")
    return 0


def main(argv):
    host = argv[1] if len(argv) > 1 else "127.0.0.1"
    try:
        return run(host)
    except (TestFailure, OSError) as exc:
        print("FAIL: %r" % (exc,))
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
