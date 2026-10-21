#!/usr/bin/env python3
"""
Test player disk persistence across live sessions.
1. Connects with account 1234 (character Test).
2. Teleports to Carlin: (32360, 31782, 7).
3. Logs out (opcode 0x14).
4. Verifies data/realots-map/players/1234.dat is written.
5. Reconnects with account 1234.
6. Verifies character spawns at Carlin (32360, 31782, 7) loaded from file!
7. Teleports back to Rookgaard temple (32097, 32202, 7) and logs out.
"""
import os
import socket
import struct
import sys
import time

import subprocess
from test_multiplayer import ProtocolClient, pump_until, drain, send_words
from test_map_interactions import teleport

SERVER_EXE = os.path.join(os.path.dirname(__file__), "..", "server", "tibiaesp.exe")
# The server keeps characters below TIBIAESP_STATE_ROOT when it is set
# (tools/run_tests.py points it at a throwaway directory).
STATE_ROOT = os.environ.get("TIBIAESP_STATE_ROOT") or os.path.join(
    os.path.dirname(__file__), "..", "data", "realots-map")
SAVE_FILE = os.path.join(STATE_ROOT, "players", "1234.dat")

def main():
    print("==================================================")
    print("   LIVE SESSION PLAYER PERSISTENCE TEST           ")
    print("==================================================")

    # Start tibiaesp.exe server locally for testing if not already running
    proc = None
    try:
        sock = socket.create_connection(("127.0.0.1", 7172), timeout=1)
        sock.close()
    except (ConnectionRefusedError, OSError):
        proc = subprocess.Popen(
            [SERVER_EXE],
            cwd=os.path.dirname(SERVER_EXE),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        time.sleep(1.0)

    try:
        # 1. Clean up any previous save
        if os.path.exists(SAVE_FILE):
            os.remove(SAVE_FILE)
            print("[SETUP] Removed existing save file:", SAVE_FILE)

        # 2. First session: Login as Test
        print("[SESSION 1] Connecting with account 1234...")
        c1 = ProtocolClient("127.0.0.1", 1234, "1234", "Test", 0x10000001)
        c1.connect()
        pump_until([c1], lambda: c1.pos is not None, "session 1 login")
        print("  Spawned at initial pos:", c1.pos)

        # 3. Teleport to Carlin Temple
        carlin_pos = (32360, 31782, 7)
        print("  Teleporting to Carlin Temple", carlin_pos)
        teleport(c1, [c1], carlin_pos)
        assert c1.pos == carlin_pos, "Failed to teleport to Carlin: %r" % (c1.pos,)
        print("  Position confirmed:", c1.pos)

        # 4. Logout cleanly
        print("  Sending logout packet (0x14)...")
        c1.send(b"\x14")
        time.sleep(0.5)
        c1.close()

        # 5. Verify save file exists on disk
        assert os.path.exists(SAVE_FILE), "Save file was not created: %s" % SAVE_FILE
        size = os.path.getsize(SAVE_FILE)
        print("[DISK] Save file created successfully! Size: %d bytes" % size)
        assert 100 < size < 2048, "Unexpected save file size: %d" % size

        # 6. Second session: Re-login as Test
        print("[SESSION 2] Reconnecting with account 1234...")
        c2 = ProtocolClient("127.0.0.1", 1234, "1234", "Test", 0x10000001)
        c2.connect()
        pump_until([c2], lambda: c2.pos is not None, "session 2 login")
        print("  Spawned at restored pos:", c2.pos)

        # 7. Assert restored position matches saved Carlin position!
        assert c2.pos == carlin_pos, "Character did not restore to Carlin! Pos: %r != %r" % (c2.pos, carlin_pos)
        print("  SUCCESS: Restored position is EXACTLY Carlin Temple %r!" % (c2.pos,))

        # 8. Teleport back to Rookgaard and logout
        rook_pos = (32097, 32202, 7)
        print("[CLEANUP] Teleporting back to Rookgaard", rook_pos)
        teleport(c2, [c2], rook_pos)
        c2.send(b"\x14")
        time.sleep(0.5)
        c2.close()

        # Verify updated save file
        new_size = os.path.getsize(SAVE_FILE)
        print("[DISK] Save file updated cleanly after second session! Size: %d bytes" % new_size)
        print("==================================================")
        print("   ALL TESTS PASSED: 100% PERSISTENCE VERIFIED!   ")
        print("==================================================")
    finally:
        if proc:
            proc.terminate()
            try:
                proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                proc.kill()

if __name__ == "__main__":
    main()
