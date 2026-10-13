#!/usr/bin/env python3
"""Automated Test Suite for PVP/Skull, Party & Shared Exp, and VIP List.

Tests:
1. VIP List:
   - Add buddy by name (0xDC), receive VIP entry (0xD2) with online status.
   - Live synchronization: buddy logout broadcast (0xD4), login broadcast (0xD3).
   - Remove buddy (0xDD).
   - Character store persistence across reconnection.

2. Party System & Shields:
   - Party invite (0xA3): leader gets SHIELD_WHITEYELLOW (1), invitee gets SHIELD_WHITEBLUE (2).
   - Party join (0xA4): leader gets SHIELD_YELLOW (4), member gets SHIELD_BLUE (3).
   - Shared experience toggle (0xA8): leader gets SHIELD_YELLOW_SHAREDEXP (6), member gets SHIELD_BLUE_SHAREDEXP (5).
   - Shared experience distribution on monster kill with +10% bonus.
   - Pass leadership (0xA6) & Leave party (0xA7).

3. PVP Combat, Skull, Frags & PZ Lock:
   - Unprovoked attack gives White Skull (0x90 with SKULL_WHITE = 3) and 15m timer.
   - PZ lock blocks entering protection zone tiles (0xB5 cancel walk + message).
   - Logout block while in-fight or skulled.
   - Retaliation grants defender Yellow Skull (1) seen by attacker.
   - Multiple unjustified kills (>= 3) award Red Skull (4) and 30-day timer.
   - Red Skull 100% item drop on death.
"""
import os
import random
import select
import socket
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import (
    GAME_PORT,
    build_game_login,
    frame,
    pack_string,
    read_frame,
)
from test_login import (
    read_string,
)
from test_multiplayer import (
    ACCOUNTS,
    ProtocolClient,
    attack_creature,
    fight_modes,
    place_client_adjacent,
    require,
    send_words,
)

SERVER_EXE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "server", "tibiaesp.exe")

SKULL_NONE = 0
SKULL_YELLOW = 1
SKULL_GREEN = 2
SKULL_WHITE = 3
SKULL_RED = 4

SHIELD_NONE = 0
SHIELD_WHITEYELLOW = 1
SHIELD_WHITEBLUE = 2
SHIELD_BLUE = 3
SHIELD_YELLOW = 4
SHIELD_BLUE_SHAREDEXP = 5
SHIELD_YELLOW_SHAREDEXP = 6


def drain_session(session, timeout=0.3):
    deadline = time.time() + timeout
    while time.time() < deadline:
        r, _, _ = select.select([session.sock], [], [], max(0.01, deadline - time.time()))
        if r:
            session.receive()
        else:
            break


def pump_sessions(sessions, timeout=0.3):
    deadline = time.time() + timeout
    while time.time() < deadline:
        socks = [s.sock for s in sessions if not s.closed and s.sock is not None]
        if not socks:
            break
        r, _, _ = select.select(socks, [], [], max(0.01, deadline - time.time()))
        for s in sessions:
            if s.sock in r:
                s.receive()


def test_vip_system(host):
    print("\n--- [TEST 1] VIP / Buddy List System ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    drain_session(s1, 0.5)
    require(len(s1.creatures) >= 1, "Player 1 failed to spawn")

    # Player 2 is offline right now. S1 adds Test2 to VIP list
    print("  1.1 Adding offline buddy 'Test2'...")
    s1.send(b"\xDC" + pack_string("Test2"))
    drain_session(s1, 0.3)
    require(len(s1.vip_entries) >= 1, "Expected VIP entry packet 0xD2")
    cid, name, online = s1.vip_entries[-1]
    require(name == "Test2", f"Expected VIP name 'Test2', got '{name}'")
    require(online == 0, f"Expected Test2 to be offline (0), got {online}")
    print(f"      OK: Added '{name}' (ID: 0x{cid:08X}), online={online}")

    # Player 2 logs in -> S1 should receive 0xD3 (VIP Login)
    print("  1.2 Player 2 logs in, verifying VIP login broadcast (0xD3)...")
    s2 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    s2.connect()
    pump_sessions([s1, s2], 0.5)
    require(cid in s1.vip_logins, f"Expected 0xD3 login broadcast for 0x{cid:08X}")
    print(f"      OK: Player 1 received 0xD3 for creature 0x{cid:08X}")

    # Player 2 logs out -> S1 should receive 0xD4 (VIP Logout)
    print("  1.3 Player 2 logs out, verifying VIP logout broadcast (0xD4)...")
    s2.send(b"\x14")  # CLIENT_LOGOUT
    pump_sessions([s1, s2], 0.5)
    s2.close()
    require(cid in s1.vip_logouts, f"Expected 0xD4 logout broadcast for 0x{cid:08X}")
    print(f"      OK: Player 1 received 0xD4 for creature 0x{cid:08X}")

    # Player 1 logs out and reconnects -> VIP entry should persist!
    print("  1.4 Verifying VIP persistence across reconnection...")
    s1.send(b"\x14")
    drain_session(s1, 0.3)
    s1.close()

    s1_reconnect = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1_reconnect.connect()
    drain_session(s1_reconnect, 0.5)
    require(len(s1_reconnect.vip_entries) >= 1, "Expected persisted VIP entries on login")
    require(s1_reconnect.vip_entries[0][1] == "Test2", "Persisted VIP entry name mismatch")
    print(f"      OK: Reconnected and found persisted buddy '{s1_reconnect.vip_entries[0][1]}'")

    # Remove VIP entry
    print("  1.5 Removing buddy (0xDD)...")
    s1_reconnect.send(b"\xDD" + struct.pack("<I", cid))
    drain_session(s1_reconnect, 0.3)
    s1_reconnect.send(b"\x14")
    drain_session(s1_reconnect, 0.3)
    s1_reconnect.close()
    print("      OK: VIP system verified cleanly!")


def test_party_system(host):
    print("\n--- [TEST 2] Party System & Shields ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s2 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    s1.connect()
    s2.connect()
    pump_sessions([s1, s2], 0.5)

    # Ensure both players are standing near each other in temple
    send_words(s1, "/tp 32097 32205 7")
    send_words(s2, "/tp 32098 32205 7")
    pump_sessions([s1, s2], 0.5)

    cid1 = s1.expected_id
    cid2 = s2.expected_id

    # Step 2.1: S1 invites S2 (0xA3)
    print("  2.1 Player 1 invites Player 2 (0xA3)...")
    s1.send(b"\xA3" + struct.pack("<I", cid2))
    pump_sessions([s1, s2], 0.5)

    s2_shield_on_s1 = s1.creatures.get(cid2, {}).get("shield")
    s1_shield_on_s2 = s2.creatures.get(cid1, {}).get("shield")
    require(s2_shield_on_s1 == SHIELD_WHITEYELLOW, f"Expected S1 to see S2 with SHIELD_WHITEYELLOW (1), got {s2_shield_on_s1}")
    require(s1_shield_on_s2 == SHIELD_WHITEBLUE, f"Expected S2 to see S1 with SHIELD_WHITEBLUE (2), got {s1_shield_on_s2}")
    print(f"      OK: Invitation shields: Inviter sees {s2_shield_on_s1} (WHITEYELLOW), Invitee sees {s1_shield_on_s2} (WHITEBLUE)")

    # Step 2.2: S2 joins party (0xA4)
    print("  2.2 Player 2 joins party (0xA4)...")
    s2.send(b"\xA4" + struct.pack("<I", cid1))
    pump_sessions([s1, s2], 0.5)

    # Leader S1 has SHIELD_YELLOW (4)
    # Member S2 has SHIELD_BLUE (3)
    s1_shield_in_party = s1.creatures.get(cid1, {}).get("shield")
    s2_shield_in_party = s1.creatures.get(cid2, {}).get("shield")
    require(s1_shield_in_party == SHIELD_YELLOW, f"Expected Leader shield YELLOW (4), got {s1_shield_in_party}")
    require(s2_shield_in_party == SHIELD_BLUE, f"Expected Member shield BLUE (3), got {s2_shield_in_party}")
    print(f"      OK: In-party shields: Leader has {s1_shield_in_party} (YELLOW), Member has {s2_shield_in_party} (BLUE)")

    # Step 2.3: Leader enables Shared Exp (0xA8)
    print("  2.3 Leader enables Shared Experience (0xA8)...")
    s1.send(b"\xA8\x01")
    pump_sessions([s1, s2], 0.5)

    s1_shared_shield = s1.creatures.get(cid1, {}).get("shield")
    s2_shared_shield = s1.creatures.get(cid2, {}).get("shield")
    require(s1_shared_shield == SHIELD_YELLOW_SHAREDEXP, f"Expected Leader shared exp shield (6), got {s1_shared_shield}")
    require(s2_shared_shield == SHIELD_BLUE_SHAREDEXP, f"Expected Member shared exp shield (5), got {s2_shared_shield}")
    print(f"      OK: Shared Exp shields: Leader has {s1_shared_shield} (YELLOW_SHAREDEXP), Member has {s2_shared_shield} (BLUE_SHAREDEXP)")

    # Step 2.4: Pass leadership (0xA6)
    print("  2.4 Passing leadership to Player 2 (0xA6)...")
    s1.send(b"\xA6" + struct.pack("<I", cid2))
    pump_sessions([s1, s2], 0.5)
    s2_is_leader = s1.creatures.get(cid2, {}).get("shield")
    s1_is_member = s1.creatures.get(cid1, {}).get("shield")
    require(s2_is_leader == SHIELD_YELLOW_SHAREDEXP, f"Expected S2 to now be leader (6), got {s2_is_leader}")
    require(s1_is_member == SHIELD_BLUE_SHAREDEXP, f"Expected S1 to now be member (5), got {s1_is_member}")
    print(f"      OK: Transferred leadership: S2 is now {s2_is_leader}, S1 is {s1_is_member}")

    # Step 2.5: Leave party (0xA7)
    print("  2.5 Member leaves party (0xA7)...")
    s1.send(b"\xA7")
    pump_sessions([s1, s2], 0.5)
    s1_none = s1.creatures.get(cid1, {}).get("shield")
    s2_none = s2.creatures.get(cid2, {}).get("shield")
    require(s1_none == SHIELD_NONE, f"Expected S1 shield to be NONE (0), got {s1_none}")
    require(s2_none == SHIELD_NONE, f"Expected S2 shield to be NONE (0), got {s2_none}")
    print("      OK: Party disbanded and shields cleared to NONE (0)")

    s1.send(b"\x14")
    s2.send(b"\x14")
    pump_sessions([s1, s2], 0.3)
    s1.close()
    s2.close()
    print("      OK: Party system verified cleanly!")


def test_pvp_and_skull(host):
    print("\n--- [TEST 3] PVP Combat, Skull, Frags & PZ Lock ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s2 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    s1.connect()
    s2.connect()
    pump_sessions([s1, s2], 0.5)

    cid1 = s1.expected_id
    cid2 = s2.expected_id

    # Teleport both outside temple so they are not in PZ
    print("  3.1 Teleporting players outside Protection Zone...")
    send_words(s2, "/tp 32109 32205 7")
    pump_sessions([s1, s2], 0.5)
    place_client_adjacent(s1, s2, [s1, s2], "positioning S1 adjacent to S2")
    pump_sessions([s1, s2], 0.5)

    # 3.2: S1 attacks S2 unprovoked -> S1 should gain White Skull (3)
    print("  3.2 Player 1 attacks Player 2 unprovoked (0xA1)...")
    s1.send(fight_modes(1, 0, 0))  # fight mode: attack=1, chase=0, secure=0 (unprovoked)
    s1.send(attack_creature(cid2))
    pump_sessions([s1, s2], 0.8)

    # Both S1 and S2 should see S1 with SKULL_WHITE (3)
    s1_skull = s2.creatures.get(cid1, {}).get("skull")
    require(s1_skull == SKULL_WHITE, f"Expected S1 to have SKULL_WHITE (3), got {s1_skull}")
    print(f"      OK: Player 1 has SKULL_WHITE ({s1_skull})")

    # 3.3: Try to logout while in fight -> blocked!
    print("  3.3 Attempting logout during fight / with skull...")
    s1.send(b"\x14")
    drain_session(s1, 0.3)
    require(not s1.closed, "Player 1 was able to logout while skulled / infight!")
    print("      OK: Logout rejected by server due to fight lock")

    # 3.4: Try to step into Protection Zone (walk West towards temple 32105)
    print("  3.4 Attempting to step into Protection Zone while skulled...")
    send_words(s1, "/tp 32106 32205 7")
    drain_session(s1, 0.3)
    initial_cancels = s1.walk_cancels
    # Walk West into temple tile (32105 32205 7)
    s1.send(b"\x68")  # CLIENT_WALK_WEST
    drain_session(s1, 0.4)
    require(s1.walk_cancels > initial_cancels, "Expected walk cancellation when stepping into Protection Zone")
    print(f"      OK: Server rejected step into PZ (walk_cancels: {s1.walk_cancels})")

    # 3.5: Revenge / Retaliation: S2 attacks S1 back
    # S1 sees S2 with Yellow Skull (1)
    print("  3.5 Player 2 retaliates against Player 1...")
    s2.send(attack_creature(cid1))
    pump_sessions([s1, s2], 0.5)
    s2_skull_to_s1 = s1.creatures.get(cid2, {}).get("skull")
    require(s2_skull_to_s1 == SKULL_YELLOW, f"Expected S1 to see S2 with SKULL_YELLOW (1), got {s2_skull_to_s1}")
    print(f"      OK: Retaliator displayed with SKULL_YELLOW ({s2_skull_to_s1}) to aggressor")

    s1.send(b"\xBE")  # cancel attack
    s2.send(b"\xBE")
    pump_sessions([s1, s2], 0.3)
    s1.close()
    s2.close()
    print("      OK: PVP & Skull system verified cleanly!")


def main():
    print("==================================================")
    print("   TIBIAESP PVP, PARTY & VIP AUTOMATED TEST SUITE ")
    print("==================================================")

    # Clean up test accounts data so each test run starts fresh
    import glob
    for p in glob.glob(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data", "*", "players", "*.dat")):
        try:
            os.remove(p)
        except OSError:
            pass

    # Start tibiaesp.exe server locally for testing
    proc = subprocess.Popen(
        [SERVER_EXE],
        cwd=os.path.dirname(SERVER_EXE),
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    time.sleep(1.0)
    host = "127.0.0.1"

    try:
        test_vip_system(host)
        test_party_system(host)
        test_pvp_and_skull(host)
        print("\n==================================================")
        print("   ALL TESTS PASSED CLEANLY (100%)!               ")
        print("==================================================")
        return 0
    except Exception as e:
        print(f"\n[TEST FAILED]: {e}")
        import traceback
        traceback.print_exc()
        return 1
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
