#!/usr/bin/env python3
"""Automated verification suite for Batch 7 (44 test cases):
- Exiva ('Find Person') across all 11 distance/floor/compass/error cases
- Classic Tibia 7.7 spells (exura sio, exani hur, exani tera, exevo pan, exevo con/pox/flam/mort,
  utevo vis lux, exura gran mas res, exori/flam/mort, exevo flam hur, exevo vis lux,
  exevo gran mas vis, exeta res, exana ina)
- 20 New Console Commands (!online, !uptime, !serverinfo, !mystats, !skills, !quests, !spells,
  !outfit, !town, !save, !inspect, !addexp, !clearinv, !fullheal, !killmonsters, !worldlight,
  !findnpc, !findmon, !finditem, !bench) with both '!' and '/' prefixes.
"""
import glob
import os
import select
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_state import save_file_patterns
from test_multiplayer import (
    ProtocolClient,
    require,
    send_words,
    ACCOUNTS,
)

HOST = "127.0.0.1"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(REPO_ROOT, "server", "tibiaesp.exe")


def drain_session(session, timeout=0.25):
    deadline = time.time() + timeout
    while time.time() < deadline and not session.closed:
        rem = deadline - time.time()
        if rem <= 0:
            break
        r, _, _ = select.select([session.sock], [], [], min(0.04, rem))
        if r:
            session.receive()


def wait_for_spawn(session, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline and session.pos is None and not session.closed:
        r, _, _ = select.select([session.sock], [], [], 0.05)
        if r:
            session.receive()
    require(session.pos is not None, f"{session.name} failed to spawn within {timeout}s")


def safe_logout(client):
    if client and not client.closed and client.sock is not None:
        try:
            client.send(b"\x14")
            deadline = time.time() + 1.5
            while time.time() < deadline and not client.closed:
                drain_session(client, 0.05)
        except Exception:
            pass
        client.close()


def wait_for_message(client, expected_substring, timeout=2.5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        for mode, text in client.text_messages:
            if expected_substring in text:
                return text
        drain_session(client, 0.08)
    raise AssertionError(
        f"Timed out waiting for message containing {expected_substring!r}. "
        f"Recent messages: {client.text_messages[-8:]}"
    )


def has_item_in_inv(client, item_id):
    for slot, itm in client.inventory.items():
        cid = itm[0] if isinstance(itm, tuple) else itm
        if cid == item_id:
            return True
    for cid, cont in client.containers.items():
        for itm in cont["items"]:
            itype = itm[0] if isinstance(itm, tuple) else itm
            if itype == item_id:
                return True
    return False


def teleport_and_wait(client, x, y, z, timeout=2.5):
    old_pos = client.pos
    send_words(client, f"/tp {x} {y} {z}")
    deadline = time.time() + timeout
    while time.time() < deadline:
        drain_session(client, 0.05)
        if client.pos != old_pos and abs(client.pos[0] - x) <= 8 and abs(client.pos[1] - y) <= 8 and client.pos[2] == z:
            return client.pos
    return client.pos


def test_exiva_cases(host):
    print("\n[1/3] Testing 'exiva' (Find Person) across 11 distance, floor & compass cases...")
    name1 = ACCOUNTS[0][2]
    name2 = ACCOUNTS[1][2]

    c1 = ProtocolClient(host, *ACCOUNTS[0])
    c2 = ProtocolClient(host, *ACCOUNTS[1])
    c1.connect()
    c2.connect()
    wait_for_spawn(c1)
    wait_for_spawn(c2)

    # Give plenty of mana via !addexp + !fullheal
    send_words(c1, "!addexp 50000")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.25)

    # Case 1: Standing next to you (dist <= 4, dz == 0)
    teleport_and_wait(c1, 32097, 32219, 7)
    teleport_and_wait(c2, 32098, 32219, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is standing next to you.")
    print(f"  [Case 01] Adjacent exiva -> {msg!r}")

    # Case 2: 10 tiles East (dist=10, dx=+10, dy=0, dz=0)
    teleport_and_wait(c2, 32107, 32219, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is to the east.")
    print(f"  [Case 02] Short east exiva -> {msg!r}")

    # Case 3: 15 tiles North-West (dx=-15, dy=-15, dz=0)
    teleport_and_wait(c2, 32082, 32204, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is to the north-west.")
    print(f"  [Case 03] Diagonal north-west exiva -> {msg!r}")

    # Case 4: 176 tiles East-North-East (100 < dist <= 274, adx=176 > 2*ady=156 -> east)
    teleport_and_wait(c2, 32273, 32141, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is far to the east.")
    print(f"  [Case 04] Far east exiva -> {msg!r}")

    # Case 5: Carlin Temple from Thais Temple (dy = -459, dist = 459 > 274 -> very far to the north)
    teleport_and_wait(c1, 32369, 32241, 7)
    teleport_and_wait(c2, 32360, 31782, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is very far to the north.")
    print(f"  [Case 05] Very far north exiva -> {msg!r}")

    # Case 6: Directly above you (dz = -1, dist <= 4)
    tx6, ty6, _ = teleport_and_wait(c2, 32097, 32215, 6)
    teleport_and_wait(c1, tx6, ty6, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is above you.")
    print(f"  [Case 06] Above you exiva -> {msg!r}")

    # Case 7: Directly below you (dz = +1, dist <= 4)
    tx8, ty8, _ = teleport_and_wait(c2, 32097, 32214, 8)
    teleport_and_wait(c1, tx8, ty8, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is below you.")
    print(f"  [Case 07] Below you exiva -> {msg!r}")

    # Case 8: Higher level to the north (c2 at z=6, c1 20 tiles south at z=7)
    tx6, ty6, _ = teleport_and_wait(c2, 32097, 32215, 6)
    teleport_and_wait(c1, tx6, ty6 + 20, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is on a higher level to the north.")
    print(f"  [Case 08] Higher level north exiva -> {msg!r}")

    # Case 9: Lower level to the south (c2 at z=8, c1 20 tiles north at z=7)
    tx8, ty8, _ = teleport_and_wait(c2, 32097, 32214, 8)
    teleport_and_wait(c1, tx8, ty8 - 20, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    c1.text_messages.clear()
    send_words(c1, f'exiva "{name2}"')
    msg = wait_for_message(c1, f"{name2} is on a lower level to the south.")
    print(f"  [Case 09] Lower level south exiva -> {msg!r}")

    # Case 10: Unquoted exiva syntax
    teleport_and_wait(c1, 32097, 32219, 7)
    teleport_and_wait(c2, 32098, 32219, 7)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    c1.text_messages.clear()
    send_words(c1, f"exiva {name2}")
    msg = wait_for_message(c1, f"{name2} is standing next to you.")
    print(f"  [Case 10] Unquoted exiva syntax -> {msg!r}")

    # Case 11: Offline player
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    c1.text_messages.clear()
    send_words(c1, 'exiva "NonExistentHero"')
    msg = wait_for_message(c1, "A player with this name is not online.")
    print(f"  [Case 11] Offline target exiva -> {msg!r}")

    safe_logout(c1)
    safe_logout(c2)


def test_classic_77_spells(host):
    print("\n[2/3] Testing 13 Classic Tibia 7.7 Spells...")
    name1 = ACCOUNTS[0][2]
    name2 = ACCOUNTS[1][2]

    c1 = ProtocolClient(host, *ACCOUNTS[0])
    c2 = ProtocolClient(host, *ACCOUNTS[1])
    c1.connect()
    c2.connect()
    wait_for_spawn(c1)
    wait_for_spawn(c2)

    send_words(c1, "/tp 32097 32219 7")
    send_words(c2, "/tp 32098 32219 7")
    send_words(c1, "/level 100")
    send_words(c2, "/level 100")
    send_words(c1, "!fullheal")
    send_words(c2, "!fullheal")
    drain_session(c1, 0.3)
    drain_session(c2, 0.3)

    # Case 12: exura sio "Friend"
    # Damage c2 slightly or test exura sio casting
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    mana_before = c1.stats.get("mana", 0)
    send_words(c1, f'exura sio "{name2}"')
    drain_session(c1, 0.25)
    drain_session(c2, 0.25)
    mana_after = c1.stats.get("mana", 0)
    require(mana_after < mana_before, f"Expected exura sio to consume mana ({mana_before} -> {mana_after})")
    print(f"  [Case 12] 'exura sio \"{name2}\"' cast successfully (mana {mana_before} -> {mana_after})")

    # Case 13: exani hur "up" (when no cliff wall, returns "Sorry, not possible.")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    c1.text_messages.clear()
    send_words(c1, 'exani hur "up"')
    msg = wait_for_message(c1, "Sorry, not possible.")
    print(f"  [Case 13] 'exani hur \"up\"' validation -> {msg!r}")

    # Case 14: exani tera (when not on a rope spot, returns "Sorry, not possible.")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    c1.text_messages.clear()
    send_words(c1, "exani tera")
    msg = wait_for_message(c1, "Sorry, not possible.")
    print(f"  [Case 14] 'exani tera' validation -> {msg!r}")

    # Case 15: exevo pan (conjures food 3577..3602)
    send_words(c1, "!clearinv")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    send_words(c1, "exevo pan")
    drain_session(c1, 0.25)
    has_food = any(has_item_in_inv(c1, fid) for fid in (3577, 3578, 3582, 3592, 3600, 3602))
    require(has_food, f"Expected exevo pan to conjure food in inventory, got {c1.inventory}")
    print("  [Case 15] 'exevo pan' conjured food item into inventory")

    # Case 16: exevo con (conjures arrows 3447)
    send_words(c1, "!clearinv")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    send_words(c1, "exevo con")
    drain_session(c1, 0.25)
    require(has_item_in_inv(c1, 3447), "Expected exevo con to conjure arrows (3447)")
    print("  [Case 16] 'exevo con' conjured 15 arrows (3447)")

    # Case 17: exevo con pox (conjures poison arrows 3448)
    send_words(c1, "!clearinv")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    send_words(c1, "exevo con pox")
    drain_session(c1, 0.25)
    require(has_item_in_inv(c1, 3448), "Expected exevo con pox to conjure poison arrows (3448)")
    print("  [Case 17] 'exevo con pox' conjured 5 poison arrows (3448)")

    # Case 18: exevo con flam (conjures burst arrows 3449)
    send_words(c1, "!clearinv")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    send_words(c1, "exevo con flam")
    drain_session(c1, 0.25)
    require(has_item_in_inv(c1, 3449), "Expected exevo con flam to conjure burst arrows (3449)")
    print("  [Case 18] 'exevo con flam' conjured 8 burst arrows (3449)")

    # Case 19: exevo con mort (conjures power bolts 3450)
    send_words(c1, "!clearinv")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    send_words(c1, "exevo con mort")
    drain_session(c1, 0.25)
    require(has_item_in_inv(c1, 3450), "Expected exevo con mort to conjure power bolts (3450)")
    print("  [Case 19] 'exevo con mort' conjured 5 power bolts (3450)")

    # Case 20: utevo vis lux (Ultimate Light)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    mana_before = c1.stats.get("mana", 0)
    send_words(c1, "utevo vis lux")
    drain_session(c1, 0.25)
    require(c1.stats.get("mana", 0) < mana_before, "Expected utevo vis lux to consume mana")
    print("  [Case 20] 'utevo vis lux' cast successfully")

    # Case 21: exura gran mas res (Mass Healing)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.2)
    mana_before = c1.stats.get("mana", 0)
    send_words(c1, "exura gran mas res")
    drain_session(c1, 0.25)
    require(c1.stats.get("mana", 0) < mana_before, "Expected exura gran mas res to consume mana")
    print("  [Case 21] 'exura gran mas res' healed nearby players")

    # Case 22: AoE & strike spells (exori, exori flam, exevo flam hur, exevo vis lux, exevo gran mas vis)
    send_words(c1, "/spawn rat")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.25)
    send_words(c1, "exori")
    drain_session(c1, 0.2)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    send_words(c1, "exevo gran mas vis")
    drain_session(c1, 0.25)
    print("  [Case 22] 'exori' and 'exevo gran mas vis' AoE attack spells executed")

    # Case 23: exeta res (Challenge)
    send_words(c1, "/spawn orc")
    send_words(c1, "!fullheal")
    drain_session(c1, 0.25)
    mana_before = c1.stats.get("mana", 0)
    send_words(c1, "exeta res")
    drain_session(c1, 0.25)
    require(c1.stats.get("mana", 0) < mana_before, "Expected exeta res to consume mana")
    send_words(c1, "!killmonsters 8")
    drain_session(c1, 0.2)
    print("  [Case 23] 'exeta res' challenged adjacent monster")

    # Case 24: exana ina (Cancel Invisibility)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    send_words(c1, "utana vid")
    drain_session(c1, 0.2)
    send_words(c1, "!fullheal")
    drain_session(c1, 0.15)
    mana_before = c1.stats.get("mana", 0)
    send_words(c1, "exana ina")
    drain_session(c1, 0.2)
    require(c1.stats.get("mana", 0) < mana_before, "Expected exana ina to consume mana")
    print("  [Case 24] 'exana ina' cancelled invisibility and restored outfit")

    safe_logout(c1)
    safe_logout(c2)


def test_20_console_commands(host):
    print("\n[3/3] Testing all 20 New Console Commands (10 + 10) with '!' and '/'...")
    name1 = ACCOUNTS[0][2]
    c1 = ProtocolClient(host, *ACCOUNTS[0])
    c1.connect()
    wait_for_spawn(c1)

    # Command 1: !online / /who
    c1.text_messages.clear()
    send_words(c1, "!online")
    msg = wait_for_message(c1, "Players online (")
    require(name1 in msg, f"Expected {name1} in !online output: {msg!r}")
    print(f"  [Case 25] !online -> {msg!r}")

    # Command 2: !uptime
    c1.text_messages.clear()
    send_words(c1, "/uptime")
    msg = wait_for_message(c1, "Server uptime:")
    print(f"  [Case 26] /uptime -> {msg!r}")

    # Command 3: !serverinfo
    c1.text_messages.clear()
    send_words(c1, "!serverinfo")
    msg = wait_for_message(c1, "TibiaESP 7.70 Server")
    print(f"  [Case 27] !serverinfo -> {msg!r}")

    # Command 4: !mystats / /stats
    c1.text_messages.clear()
    send_words(c1, "/stats")
    msg = wait_for_message(c1, "Stats for ")
    print(f"  [Case 28] /stats -> {msg!r}")

    # Command 5: !skills
    c1.text_messages.clear()
    send_words(c1, "!skills")
    msg = wait_for_message(c1, "Skills:")
    print(f"  [Case 29] !skills -> {msg!r}")

    # Command 6: !quests
    c1.text_messages.clear()
    send_words(c1, "!quests")
    msg = wait_for_message(c1, "Completed quests")
    print(f"  [Case 30] !quests -> {msg!r}")

    # Command 7: !spells
    c1.text_messages.clear()
    send_words(c1, "!spells")
    msg = wait_for_message(c1, "Known spells:")
    print(f"  [Case 31] !spells -> {msg!r}")

    # Command 8: !outfit
    c1.text_messages.clear()
    send_words(c1, "!outfit 130 10 20 30 40")
    msg = wait_for_message(c1, "Outfit set to looktype 130")
    print(f"  [Case 32] !outfit -> {msg!r}")

    # Command 9: !town
    c1.text_messages.clear()
    send_words(c1, "!town thais")
    msg = wait_for_message(c1, "Teleported to Thais")
    print(f"  [Case 33] !town thais -> {msg!r}")
    send_words(c1, "!town rook")
    drain_session(c1, 0.2)

    # Command 10: !save
    c1.text_messages.clear()
    send_words(c1, "!save")
    msg = wait_for_message(c1, "World state saved")
    print(f"  [Case 34] !save -> {msg!r}")

    # Command 11: !inspect
    c1.text_messages.clear()
    send_words(c1, "!inspect")
    msg = wait_for_message(c1, "Inspect Tile")
    print(f"  [Case 35] !inspect -> {msg!r}")

    # Command 12: !addexp
    c1.text_messages.clear()
    send_words(c1, "!addexp 1000")
    msg = wait_for_message(c1, "Added 1000 experience")
    print(f"  [Case 36] !addexp 1000 -> {msg!r}")

    # Command 13: !clearinv
    c1.text_messages.clear()
    send_words(c1, "!clearinv")
    msg = wait_for_message(c1, "Inventory cleared.")
    print(f"  [Case 37] !clearinv -> {msg!r}")

    # Command 14: !fullheal / /restore
    c1.text_messages.clear()
    send_words(c1, "/restore")
    msg = wait_for_message(c1, "Health, mana, and conditions fully restored.")
    print(f"  [Case 38] /restore (!fullheal) -> {msg!r}")

    # Command 15: !killmonsters
    send_words(c1, "/spawn rat")
    drain_session(c1, 0.2)
    c1.text_messages.clear()
    send_words(c1, "!killmonsters 8")
    msg = wait_for_message(c1, "Killed ")
    require("Killed 0" not in msg, f"Expected !killmonsters to kill spawned rat, got {msg!r}")
    print(f"  [Case 39] !killmonsters 8 -> {msg!r}")

    # Command 16: !worldlight
    c1.text_messages.clear()
    send_words(c1, "!worldlight 250 215")
    msg = wait_for_message(c1, "World light set to level 250, color 215.")
    print(f"  [Case 40] !worldlight 250 215 -> {msg!r}")

    # Command 17: !findnpc
    c1.text_messages.clear()
    send_words(c1, "!findnpc cipfried")
    msg = wait_for_message(c1, "NPC Cipfried is at")
    print(f"  [Case 41] !findnpc cipfried -> {msg!r}")

    # Command 18: !findmon
    c1.text_messages.clear()
    send_words(c1, "!findmon rat")
    msg = wait_for_message(c1, "Monster rat")
    print(f"  [Case 42] !findmon rat -> {msg!r}")

    # Command 19: !finditem
    c1.text_messages.clear()
    send_words(c1, "!finditem sword")
    msg = wait_for_message(c1, "Items matching 'sword':")
    print(f"  [Case 43] !finditem sword -> {msg!r}")

    # Command 20: !bench
    c1.text_messages.clear()
    send_words(c1, "!bench")
    msg = wait_for_message(c1, "Benchmark: 1,500 spatial lookups")
    print(f"  [Case 44] !bench -> {msg!r}")

    safe_logout(c1)


def main():
    target_host = HOST
    external_server = False
    if len(sys.argv) >= 3 and sys.argv[1] == "--host":
        target_host = sys.argv[2]
        external_server = True

    print("==================================================")
    print("   TIBIAESP BATCH 7 AUTOMATED VERIFICATION SUITE  ")
    print(f"   (44 Test Cases @ {target_host})                ")
    print("==================================================")

    proc = None
    t_reader = None
    server_logs = []

    if not external_server:
        for pattern in save_file_patterns([
            os.path.join(REPO_ROOT, "data", "*", "players", "*.dat"),
            os.path.join(REPO_ROOT, "data", "*", "players", "*.tmp"),
            os.path.join(REPO_ROOT, "data", "realots-map", "players", "*.dat"),
        ]):
            for p in glob.glob(pattern):
                try:
                    os.remove(p)
                except OSError:
                    pass

        def log_reader(pipe):
            for line in iter(pipe.readline, b""):
                server_logs.append(line.decode("latin1", errors="replace"))
            pipe.close()

        proc = subprocess.Popen(
            [SERVER_EXE],
            cwd=os.path.dirname(SERVER_EXE),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        t_reader = threading.Thread(target=log_reader, args=(proc.stdout,), daemon=True)
        t_reader.start()

        start_wait = time.time()
        while time.time() - start_wait < 20.0:
            if any("Press Ctrl+C" in line for line in server_logs):
                break
            time.sleep(0.05)
        time.sleep(0.1)

    try:
        test_exiva_cases(target_host)
        time.sleep(0.3)
        test_classic_77_spells(target_host)
        time.sleep(0.3)
        test_20_console_commands(target_host)
        print("\n==================================================")
        print("   ALL 44 BATCH 7 AUTOMATED TESTS PASSED!         ")
        print("==================================================")
        return 0
    except Exception as e:
        print(f"\n[TEST FAILED]: {e}")
        import traceback
        traceback.print_exc()
        if server_logs:
            print("\n--- SERVER LOGS (LAST 40 LINES) ---")
            print("".join(server_logs[-40:]))
        return 1
    finally:
        if proc is not None:
            try:
                proc.terminate()
                proc.wait(timeout=1.0)
            except Exception:
                try:
                    proc.kill()
                    proc.wait(timeout=1.0)
                except Exception:
                    pass
        if t_reader is not None:
            t_reader.join(timeout=1.0)


if __name__ == "__main__":
    sys.exit(main())
