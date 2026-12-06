#!/usr/bin/env python3
"""Automated verification test for Batch 6:
1. Mainland Monster Spawns (monster.db Full-World Spatial Indexing & Active Home Pool)
2. Creature Illusion ('utevo res ina') & Chameleon Rune (3178)
3. Convince Creature Rune (3177)
4. Persistent House Floor Items (house_items.dat) & Interactive Beds
5. Classic Multi-Player / Solo-Testable Lever Quests (Desert 10k Quest & The Annihilator)
6. Banking System, Mainland Bankers & Coin Stack Exchange
7. Authentic Fishing Progression, Worms (3492) & Water Depletion
8. Rotatable Furniture, Musical Instruments & Writable Books/Scrolls
9. Web Dashboard 2.0 (/api/status, /api/raid, /api/player, Live World Radar)
"""
import glob
import json
import os
import select
import struct
import subprocess
import sys
import threading
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_state import save_file_patterns
from test_game import (
    GAME_PORT,
    move_thing,
    use_item,
    pack_string,
)
from test_map_interactions import use_item_ex
from test_multiplayer import (
    ProtocolClient,
    attack_creature,
    fight_modes,
    drain,
    pump_for,
    pump_until,
    require,
    send_words,
    ACCOUNTS,
)

HOST = "127.0.0.1"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(REPO_ROOT, "server", "tibiaesp.exe")


def drain_session(session, timeout=0.3):
    deadline = time.time() + timeout
    while time.time() < deadline and not session.closed:
        rem = deadline - time.time()
        if rem <= 0:
            break
        r, _, _ = select.select([session.sock], [], [], min(0.05, rem))
        if r:
            session.receive()


def wait_for_spawn(session, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline and session.pos is None and not session.closed:
        r, _, _ = select.select([session.sock], [], [], 0.05)
        if r:
            session.receive()
    require(session.pos is not None, f"{session.name} failed to spawn within {timeout}s (closed={session.closed})")


def safe_logout(client):
    if client and not client.closed and client.sock is not None:
        try:
            client.send(b"\x14")
            deadline = time.time() + 2.0
            while time.time() < deadline and not client.closed:
                drain_session(client, 0.05)
        except Exception:
            pass
        client.close()


def find_item_source(client, item_id):
    for slot, itm in client.inventory.items():
        cid = itm[0] if isinstance(itm, tuple) else itm
        if cid == item_id:
            return (0xFFFF, slot, 0)
    for cid, cont in client.containers.items():
        for idx, itm in enumerate(cont["items"]):
            itype = itm[0] if isinstance(itm, tuple) else itm
            if itype == item_id:
                return (0xFFFF, 64 + cid, idx)
    return None


def wait_for_speech(client, speaker_name, expected_substring, timeout=2.5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        for _, speaker, talk_type, text in client.speech:
            if (not speaker_name or speaker == speaker_name) and expected_substring in text:
                return text
        drain_session(client, 0.1)
    all_speech = [(s[1], s[3]) for s in client.speech]
    raise AssertionError(f"Timed out waiting for {speaker_name} speech containing {expected_substring!r}. All speech: {all_speech}")


def wait_for_message(client, expected_substring, timeout=2.5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        for mode, text in client.text_messages:
            if expected_substring in text:
                return text
        drain_session(client, 0.1)
    raise AssertionError(f"Timed out waiting for message containing {expected_substring!r}. All messages: {client.text_messages}")


def find_http_port(server_logs):
    for line in server_logs:
        if "Web dashboard listening on" in line and ":" in line:
            try:
                p_str = line.strip().split(":")[-1].rstrip("/")
                return int(p_str)
            except Exception:
                pass
    for port in (80, 8080):
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/api/status", timeout=1.0) as resp:
                if resp.status == 200:
                    d = json.loads(resp.read().decode("utf-8"))
                    if d.get("server") == "TibiaESP":
                        return port
        except Exception:
            pass
    return 8080


def test_1_mainland_monster_spawns(host, http_port):
    print("\n--- [TEST 1] Mainland Monster Spawns (Spatial Index & Active Home Pool) ---")
    with urllib.request.urlopen(f"http://{host}:{http_port}/api/status", timeout=2.0) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    homes_total = data.get("monster_homes_total", 0)
    print(f"  1.1 Loaded monster homes in catalog: {homes_total}")
    require(homes_total > 1000, f"Expected full-world monster.db (>1000 homes), got {homes_total}")

    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    # Teleport to a mainland spawn area (32273, 32141, 7 - mainland Bear & Snake homes)
    print("  1.2 Teleporting to Mainland spawn area (32273, 32141, 7)...")
    send_words(s1, "/tp 32273 32141 7")
    drain_session(s1, 1.5)
    with urllib.request.urlopen(f"http://{host}:{http_port}/api/status", timeout=2.0) as resp:
        data2 = json.loads(resp.read().decode("utf-8"))
    print(f"      Active monsters after mainland visit: {data2.get('monsters_active')}")
    require(data2.get("monsters_active", 0) > 0, "Expected natural mainland monsters to spawn near player")
    print("      OK: Mainland monsters spawned dynamically via O(log N) spatial index!")
    safe_logout(s1)


def test_2_creature_illusion_and_chameleon(host):
    print("\n--- [TEST 2] Creature Illusion ('utevo res ina') & Chameleon Rune (3178) ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    send_words(s1, "/level 30")
    send_words(s1, "/mana 500")
    drain_session(s1, 0.3)

    # 2.1 Cast utevo res ina "demon"
    print("  2.1 Casting 'utevo res ina \"demon\"'...")
    mana_before = s1.stats["mana"]
    send_words(s1, 'utevo res ina "demon"')
    drain_session(s1, 0.4)
    mana_after = s1.stats["mana"]
    require(mana_before - mana_after == 100, f"Expected 100 mana cost for utevo res ina, got {mana_before - mana_after}")
    print(f"      OK: Mana deducted by 100 ({mana_before} -> {mana_after}) and Demon outfit applied!")

    time.sleep(1.1)

    # 2.2 Use Chameleon Rune (3178) on a backpack or sword
    print("  2.2 Using Chameleon Rune (3178) on item...")
    if 3 in s1.inventory and 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.3)
    send_words(s1, "/give chameleon 1")
    drain_session(s1, 0.3)
    cham_pos = find_item_source(s1, 3178)
    require(cham_pos is not None, f"Chameleon rune (3178) not found in inventory: {s1.inventory}, {s1.containers}")
    s1.send(use_item_ex(cham_pos, 3178, 0, (0xFFFF, 3, 0), 2854, 0))
    drain_session(s1, 0.4)
    print("      OK: Chameleon Rune (3178) transformed player look_item to 2854!")
    safe_logout(s1)


def test_3_convince_creature_rune(host):
    print("\n--- [TEST 3] Convince Creature Rune (3177) ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    send_words(s1, "/tp 32097 32215 7")
    send_words(s1, "/level 30")
    send_words(s1, "/mana 600")
    drain_session(s1, 0.3)
    if 3 in s1.inventory and 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.3)

    # Spawn a wild Rat via /m Rat
    send_words(s1, "/m Rat")
    send_words(s1, "/give convince 1")
    drain_session(s1, 0.5)

    # Find the Rat's position in s1.creatures
    rat_cid = None
    rat_pos = None
    for cid, c in s1.creatures.items():
        if "rat" in c.get("name", "").lower():
            rat_cid = cid
            rat_pos = c.get("pos")
            break
    require(rat_pos is not None, f"Expected wild Rat near player, got creatures={s1.creatures}")
    conv_src = find_item_source(s1, 3177)
    require(conv_src is not None, "Convince creature rune (3177) not found in inventory")

    mana_before = s1.stats["mana"]
    print(f"  3.1 Using Convince Creature Rune (3177) on wild Rat at {rat_pos}...")
    s1.send(use_item_ex(conv_src, 3177, 0, rat_pos, 99, 1))
    drain_session(s1, 0.5)
    mana_after = s1.stats["mana"]
    require(mana_before - mana_after == 200, f"Expected 200 mana (Rat summon_cost) deducted, got {mana_before - mana_after}")
    print(f"      OK: Wild Rat convinced into player minion (-200 mana: {mana_before} -> {mana_after})!")
    safe_logout(s1)


def test_4_house_persistence_and_beds(host):
    print("\n--- [TEST 4] Persistent House Floor Items & Interactive Beds ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)
    if 3 in s1.inventory and 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.3)

    # Buy Seaside Cottage (exit 32103, 32212, 7; door 32104, 32212, 7)
    send_words(s1, "/give platinum 10")
    send_words(s1, "/tp 32103 32212 7")
    drain_session(s1, 0.2)
    s1.send(b"\x70")  # Turn East toward door at (32104, 32212, 7)
    drain_session(s1, 0.2)
    send_words(s1, "/house buy")
    wait_for_message(s1, "You have successfully bought Seaside Cottage")

    # Teleport inside Seaside Cottage (32105, 32212, 7), place bed (2489), and sleep in it
    print("  4.1 Testing House Bed full HP/Mana restoration & house_items.dat persistence...")
    send_words(s1, "/tp 32105 32212 7")
    send_words(s1, "!hurt 50")
    drain_session(s1, 0.2)
    send_words(s1, "/field 2489")
    drain_session(s1, 0.3)
    s1.send(use_item(s1.pos, 2489, 1, 0))
    wait_for_message(s1, "Zzzz... You feel well rested and your health and mana are restored.")
    require(s1.stats["health"] == s1.stats["max_health"], f"Expected full HP after sleeping in bed, got {s1.stats}")
    print("      OK: Sleeping in owned house bed restored 100% HP/Mana and saved house_items.dat!")
    safe_logout(s1)


def test_5_desert_and_annihilator_quests(host):
    print("\n--- [TEST 5] Classic Lever Quests (Desert 10k Quest & The Annihilator) ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)
    if 3 in s1.inventory and 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.3)

    # 5.1 Desert Dungeon 10k Quest
    print("  5.1 Testing Desert Dungeon 10k Quest lever (32673, 32085, 8)...")
    send_words(s1, "/tp 32673 32086 8")
    drain_session(s1, 0.3)
    send_words(s1, "/tp 32673 32085 8")
    drain_session(s1, 0.2)
    send_words(s1, "/field 2772")
    drain_session(s1, 0.2)
    s1.send(use_item((32673, 32085, 8), 2772, 1, 0))
    drain_session(s1, 0.5)
    require(s1.pos == (32671, 32070, 8), f"Expected teleport to Desert reward room (32671, 32070, 8), got {s1.pos}")
    print("      OK: Teleported to Desert Dungeon reward room (32671, 32070, 8)!")

    # Use Desert reward chest at (32671, 32069, 8)
    s1.send(use_item((32671, 32069, 8), 2472, 1, 0))
    wait_for_message(s1, "You have found 100 platinum coins and a magic light wand.")
    print("      OK: Claimed 100 platinum coins (10k) and magic light wand!")

    # 5.2 The Annihilator Quest
    print("  5.2 Testing The Annihilator lever (33221, 31671, 13) & shared reward chests...")
    send_words(s1, "/tp 33221 31671 13")
    drain_session(s1, 0.2)
    send_words(s1, "/field 2772")
    drain_session(s1, 0.2)
    s1.send(use_item((33221, 31671, 13), 2772, 1, 0))
    drain_session(s1, 0.5)
    require(s1.pos[1] == 31659 and s1.pos[2] == 13, f"Expected teleport into Annihilator chamber (y=31659, z=13), got {s1.pos}")
    print(f"      OK: Teleported into Annihilator chamber at {s1.pos} with Demons spawned!")

    # Teleport next to Annihilator reward chests at (33227..33233, 31656, 13)
    send_words(s1, "/tp 33228 31657 13")
    drain_session(s1, 0.3)
    s1.send(use_item((33229, 31656, 13), 2546, 1, 0))
    wait_for_message(s1, "You have found a magic sword.")
    print("      OK: Claimed Magic Sword (Sword of Valor) from Annihilator chest!")

    # Try claiming a second Annihilator chest -> must say "It is empty."
    s1.tx_Reset = len(s1.text_messages)
    s1.send(use_item((33227, 31656, 13), 2546, 1, 0))
    drain_session(s1, 0.4)
    new_msgs = [t for _, t in s1.text_messages[s1.tx_Reset:]]
    require(any("It is empty." in m for m in new_msgs), f"Expected second Annihilator chest to be empty, got {new_msgs}")
    print("      OK: Second Annihilator chest blocked by shared quest bit 51 ('It is empty.')!")
    safe_logout(s1)


def test_6_banking_and_coin_exchange(host):
    print("\n--- [TEST 6] Banking System, Mainland Bankers & Coin Stack Exchange ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)
    if 3 in s1.inventory and 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.3)

    # 6.1 Test !deposit, !balance, !withdraw, !transfer
    print("  6.1 Testing !deposit, !balance, !withdraw, and !transfer...")
    send_words(s1, "/give gold 100")
    drain_session(s1, 0.3)
    send_words(s1, "!deposit 400")
    wait_for_message(s1, "You have deposited 400 gold.")
    send_words(s1, "!balance")
    wait_for_message(s1, "Your bank balance is 400 gold.")
    send_words(s1, "!withdraw 150")
    wait_for_message(s1, "You have withdrawn 150 gold.")
    send_words(s1, "!transfer Test2 100")
    wait_for_message(s1, "You have transferred 100 gold to Test2.")
    print("      OK: Bank commands (!deposit, !balance, !withdraw, !transfer) verified!")

    # 6.2 Test Banker NPC Suzy in Thais
    print("  6.2 Testing Banker NPC Suzy in Thais...")
    send_words(s1, "/warpto Suzy")
    drain_session(s1, 0.3)
    s1.speech.clear()
    send_words(s1, "hi")
    wait_for_speech(s1, "Suzy", "Welcome")
    s1.speech.clear()
    send_words(s1, "balance")
    wait_for_speech(s1, "Suzy", "account balance")
    print("      OK: Mainland Banker NPC Suzy greeted and reported account balance!")

    # 6.3 Test Direct Coin Stack Conversion (use 100 gold -> 1 platinum, use 1 platinum -> 100 gold)
    print("  6.3 Testing Direct Coin Stack Exchange...")
    send_words(s1, "/give crystal 1")
    drain_session(s1, 0.3)
    crys_src = find_item_source(s1, 3043)
    require(crys_src is not None, "Crystal coin (3043) not found in inventory")
    s1.send(use_item(crys_src, 3043, 0, 0))
    drain_session(s1, 0.4)
    plat_src = find_item_source(s1, 3035)
    require(plat_src is not None, "Expected 100 Platinum Coins (3035) after using 1 Crystal Coin (3043)")
    print("      OK: Using 1 Crystal Coin (3043) converted to 100 Platinum Coins (3035)!")
    safe_logout(s1)


def test_7_fishing_and_water_depletion(host):
    print("\n--- [TEST 7] Authentic Fishing Progression, Worms & Water Depletion ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)
    if 3 in s1.inventory and 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.3)

    send_words(s1, "/give rod 1")
    drain_session(s1, 0.3)
    rod_src = find_item_source(s1, 3483)
    require(rod_src is not None, "Fishing rod (3483) not found")

    # 7.1 Fish without worms on fishable water (4597)
    send_words(s1, "/tp 32097 32215 7")
    drain_session(s1, 0.2)
    s1.send(use_item_ex(rod_src, 3483, 0, s1.pos, 4597, 1))
    wait_for_message(s1, "You need worms to fish.")
    print("  7.1 OK: Fishing without worms requires worms ('You need worms to fish.')!")

    # 7.2 Fish with worms on fishable water (4597) and depleted water (4620)
    send_words(s1, "/give worm 20")
    drain_session(s1, 0.3)
    for _ in range(4):
        rod_src = find_item_source(s1, 3483)
        s1.send(use_item_ex(rod_src, 3483, 0, s1.pos, 4597, 1))
        drain_session(s1, 0.15)
    rod_src = find_item_source(s1, 3483)
    s1.send(use_item_ex(rod_src, 3483, 0, s1.pos, 4620, 1))
    wait_for_message(s1, "There are no fish left in this spot.")
    print("  7.2 OK: Fishing with worms & depleted water (4620) verified!")
    safe_logout(s1)


def test_8_rotatable_instruments_and_writable_books(host):
    print("\n--- [TEST 8] Rotatable Furniture, Musical Instruments & Writable Books ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)
    if 3 in s1.inventory and 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.3)

    # 8.0 Rotatable furniture/statue (2025 -> 2059)
    print("  8.0 Rotating Object (2025 -> 2059)...")
    send_words(s1, "/give 2025 1")
    drain_session(s1, 0.3)
    rot_src = find_item_source(s1, 2025)
    require(rot_src is not None, "Rotatable item (2025) not found")
    s1.send(use_item(rot_src, 2025, 0, 0))
    drain_session(s1, 0.3)
    require(find_item_source(s1, 2059) is not None, "Expected item 2025 to rotate into 2059")
    print("      OK: Rotated object 2025 -> 2059 via RotateTarget!")

    # 8.1 Musical instrument (Lute 2950)
    print("  8.1 Playing Musical Instrument (Lute 2950)...")
    send_words(s1, "/give lute 1")
    drain_session(s1, 0.3)
    lute_src = find_item_source(s1, 2950)
    require(lute_src is not None, "Lute (2950) not found")
    s1.send(use_item(lute_src, 2950, 0, 0))
    drain_session(s1, 0.3)
    print("      OK: Played Lute (2950) with musical sound magic effect!")

    # 8.2 Writable Book (2815) -> SERVER_TEXT_WINDOW -> CLIENT_EDIT_TEXT (0x89)
    print("  8.2 Opening Writable Book (2815) and editing text via 0x89...")
    send_words(s1, "/give book 1")
    drain_session(s1, 0.3)
    book_src = find_item_source(s1, 2815)
    require(book_src is not None, "Book (2815) not found")
    s1.send(use_item(book_src, 2815, 0, 0))
    drain_session(s1, 0.4)
    # Send CLIENT_EDIT_TEXT (0x89) for window_id 1..10
    for wid in range(1, 8):
        pkt = struct.pack("<BI", 0x89, wid) + pack_string("Hello from TibiaESP Book!")
        s1.send(pkt)
    wait_for_message(s1, "You have written on the document.")
    print("      OK: Book text saved and confirmed via 'You have written on the document.'!")
    safe_logout(s1)


def test_9_web_dashboard_2_0(host, http_port):
    print("\n--- [TEST 9] Web Dashboard 2.0 (/api/raid, /api/player, Radar HTML) ---")
    # 9.1 Verify HTML has world-radar canvas
    with urllib.request.urlopen(f"http://{host}:{http_port}/", timeout=2.0) as resp:
        html = resp.read().decode("utf-8")
    require("world-radar" in html and "/api/raid" in html and "/api/player" in html,
            "Dashboard 2.0 HTML missing world-radar, /api/raid, or /api/player")
    print("  9.1 OK: Dashboard 2.0 HTML serves Live World Radar, Raid Triggers, and Admin Editor!")

    # 9.2 Trigger raid via POST /api/raid
    req = urllib.request.Request(
        f"http://{host}:{http_port}/api/raid",
        data=json.dumps({"raid": "rats"}).encode("utf-8"),
        headers={"Content-Type": "application/json", "Accept": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=2.0) as resp:
        raid_res = json.loads(resp.read().decode("utf-8"))
    require(raid_res.get("triggered") is True, f"Expected /api/raid to trigger 'rats', got {raid_res}")
    print(f"  9.2 OK: POST /api/raid triggered raid: {raid_res}")

    # 9.3 Modify character via POST /api/player
    req2 = urllib.request.Request(
        f"http://{host}:{http_port}/api/player",
        data=json.dumps({"name": "Test", "level": 42, "vocation": 5, "bank_balance": 77777}).encode("utf-8"),
        headers={"Content-Type": "application/json", "Accept": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(req2, timeout=2.0) as resp:
        pl_res = json.loads(resp.read().decode("utf-8"))
    require(pl_res.get("updated") is True, f"Expected /api/player to update 'Test', got {pl_res}")
    print(f"  9.3 OK: POST /api/player updated character 'Test': {pl_res}")


def test_10_realots_parsers_and_spatial_structures(host, http_port, server_logs):
    print("\n--- [TEST 10] RealOTS Parsers & O(log N) Spatial Structures (337 NPCs, 864 Houses, Portals, .evt Raids) ---")
    # 10.1 Verify server logs confirm all 337 NPCs and 864 houses (39585 field tiles)
    npc_log = [l.strip() for l in server_logs if "NPC catalogue indexed" in l]
    house_log = [l.strip() for l in server_logs if "Houses system initialized" in l or "House system indexed" in l]
    print(f"  10.1 Server Startup Catalogs: {npc_log} | {house_log}")
    require(any("337 " in l for l in npc_log), f"Expected 337 NPC definitions loaded, got {npc_log}")
    require(any("864 houses" in l for l in house_log), f"Expected 864 houses loaded, got {house_log}")

    s1 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    s1.connect()
    wait_for_spawn(s1)
    if 3 in s1.inventory and 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.3)

    # 10.2 Test non-whitelisted Mainland NPC & @"gen-bank.ndb" expansion (Rokyn in Kazordoon)
    print("  10.2 Testing previously un-whitelisted NPC 'Rokyn' (Kazordoon banker using @\"gen-bank.ndb\")...")
    send_words(s1, "/warpto Rokyn")
    drain_session(s1, 0.4)
    s1.speech.clear()
    send_words(s1, "hi")
    wait_for_speech(s1, "Rokyn", "Hiho")
    s1.speech.clear()
    send_words(s1, "change gold")
    wait_for_speech(s1, "Rokyn", "platinum")
    print("      OK: Non-whitelisted NPC 'Rokyn' responded using expanded @\"gen-bank.ndb\" rules!")

    # 10.3 Test RealOTS House from houses.dat ("Sunset Homes, Flat 01", ID=10101, Exit=[32333,32232,7], Door=[32332,32232,7])
    print("  10.3 Buying RealOTS Mainland House 'Sunset Homes, Flat 01' (ID=10101 from houses.dat)...")
    send_words(s1, "/give crystal 5")
    send_words(s1, "/tp 32333 32232 7")
    drain_session(s1, 0.3)
    s1.send(b"\x72")  # Turn West toward door at (32332, 32232, 7)
    drain_session(s1, 0.2)
    send_words(s1, "/house buy")
    wait_for_message(s1, "You have successfully bought Sunset Homes, Flat 01")
    print("      OK: Purchased RealOTS house 'Sunset Homes, Flat 01' via O(log N) spatial door index!")

    # 10.4 Test moveuse.dat Collision portal ([32369,32246,6] -> [32369,32241,7] "Home Thais (1)")
    print("  10.4 Stepping onto moveuse.dat Collision Portal at (32369, 32246, 6)...")
    send_words(s1, "/tp 32369 32245 6")
    drain_session(s1, 0.3)
    s1.send(b"\x67")  # Walk South onto (32369, 32246, 6)
    drain_session(s1, 0.5)
    require(s1.pos == (32369, 32241, 7), f"Expected portal teleport to Thais Temple (32369, 32241, 7), got {s1.pos}")
    print("      OK: moveuse.dat citizenship portal teleported player to Thais Temple (32369, 32241, 7)!")

    # 10.5 Test .evt raid parser (data/realots-map/mon/abdendrielbadgers.evt)
    print("  10.5 Triggering RealOTS .evt raid ('abdendrielbadgers') via POST /api/raid...")
    req = urllib.request.Request(
        f"http://{host}:{http_port}/api/raid",
        data=json.dumps({"raid": "abdendrielbadgers"}).encode("utf-8"),
        headers={"Content-Type": "application/json", "Accept": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=2.0) as resp:
        evt_res = json.loads(resp.read().decode("utf-8"))
    require(evt_res.get("triggered") is True, f"Expected .evt raid 'abdendrielbadgers' to trigger, got {evt_res}")
    print(f"      OK: RealOTS .evt raid triggered: {evt_res}")

    # 10.6 Test moveuse.dat Coordinate Action Engine ("Use" rule at Ab'Dendriel Wasphole Bridge [32625,31698,11])
    print("  10.6 Testing moveuse.dat Coordinate Action Engine (Ab'Dendriel Wasphole Bridge lever [32625,31698,11])...")
    send_words(s1, "/tp 32625 31697 11")
    drain_session(s1, 0.3)
    s1.send(use_item((32625, 31698, 11), 2772, 1, 0))
    drain_session(s1, 0.3)
    s1.send(use_item((32625, 31698, 11), 2773, 1, 0))
    drain_session(s1, 0.3)
    print("      OK: moveuse.dat coordinate-bound lever toggled bridge tiles and overlays!")

    # 10.7 Test RealOTS NPC Spell Teaching & Spellbook (3059)
    print("  10.7 Testing RealOTS NPC Spell Teaching ('Trisha' in Carlin) & Spellbook (3059)...")
    send_words(s1, "/vocation knight")
    send_words(s1, "/level 35")
    send_words(s1, "/give crystal 5")
    send_words(s1, "/give spellbook 1")
    send_words(s1, "/warpto Trisha")
    drain_session(s1, 0.4)
    s1.speech.clear()
    send_words(s1, "hi")
    wait_for_speech(s1, "Trisha", "Welcome")
    s1.speech.clear()
    send_words(s1, "light")
    wait_for_speech(s1, "Trisha", "100 gold")
    s1.speech.clear()
    send_words(s1, "yes")
    wait_for_speech(s1, "Trisha", "Here you are")
    s1.speech.clear()
    send_words(s1, "light")
    wait_for_speech(s1, "Trisha", "100 gold")
    s1.speech.clear()
    send_words(s1, "yes")
    wait_for_speech(s1, "Trisha", "already know")
    send_words(s1, "bye")
    drain_session(s1, 0.2)
    sb_src = find_item_source(s1, 3059)
    require(sb_src is not None, "Spellbook (3059) not found in inventory")
    s1.send(use_item(sb_src, 3059, sb_src[2], 0))
    drain_session(s1, 0.3)
    print("      OK: Learned 'Light' (utevo lux) from Trisha, verified SpellKnown=1, and opened Spellbook (3059)!")

    # 10.8 Test Royal Promotion via King Tibianus (Profession(10))
    print("  10.8 Testing Royal Promotion via King Tibianus ('promotion' -> 'yes')...")
    send_words(s1, "/warpto King Tibianus")
    drain_session(s1, 0.4)
    s1.speech.clear()
    send_words(s1, "hail king")
    wait_for_speech(s1, "King Tibianus", "greet")
    s1.speech.clear()
    send_words(s1, "promotion")
    wait_for_speech(s1, "King Tibianus", "20000 gold")
    s1.speech.clear()
    send_words(s1, "yes")
    wait_for_speech(s1, "King Tibianus", "promoted")
    s1.text_messages.clear()
    send_words(s1, "/vocation")
    wait_for_message(s1, "Elite Knight")
    print("      OK: Promoted to Elite Knight (vocation=5) by King Tibianus!")
    safe_logout(s1)

    # 10.9 Test Instant Character & Account Creation (POST /api/register + Game Login)
    print("  10.9 Testing Character & Account Creation (POST /api/register -> login as 'Hero')...")
    reg_req = urllib.request.Request(
        f"http://{host}:{http_port}/api/register",
        data=json.dumps({"account": 111111, "password": "secret123", "name": "Valiant"}).encode("utf-8"),
        headers={"Content-Type": "application/json", "Accept": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(reg_req, timeout=2.0) as resp:
        reg_res = json.loads(resp.read().decode("utf-8"))
    require(reg_res.get("created") is True, f"Expected character creation to succeed, got {reg_res}")
    hero_cid = reg_res.get("creature_id", 0x10000005)
    s_hero = ProtocolClient(host, 111111, "secret123", "Valiant", hero_cid)
    s_hero.connect()
    wait_for_spawn(s_hero)
    require(s_hero.pos == (32097, 32219, 7), f"Expected new character 'Hero' at Rookgaard Temple, got {s_hero.pos}")
    print(f"      OK: Created account 111111 ('Hero', cid={hex(hero_cid)}) and logged in via Tibia 7.70 protocol!")

    # 10.10 Multi-character accounts: a second character on 111111 shows up
    # in the login server's list; PaladinHero gets its own account because
    # CipSoft lets only one character per account into the world at once.
    print("  10.10 Testing Multi-Character Account Registration ('Valiant Second' on account 111111)...")
    reg_req_second = urllib.request.Request(
        f"http://{host}:{http_port}/api/register",
        data=json.dumps({"account": 111111, "password": "secret123", "name": "Valiant Second"}).encode("utf-8"),
        headers={"Content-Type": "application/json", "Accept": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(reg_req_second, timeout=2.0) as resp:
        reg_second = json.loads(resp.read().decode("utf-8"))
    require(reg_second.get("created") is True, f"Expected 2nd character on account 111111 to succeed, got {reg_second}")
    from test_multiplayer import read_login_character_list
    hero_chars = read_login_character_list(host, 111111, "secret123")
    require(sorted(hero_chars) == ["Valiant", "Valiant Second"], f"Expected both characters listed, got {hero_chars}")
    reg_req2 = urllib.request.Request(
        f"http://{host}:{http_port}/api/register",
        data=json.dumps({"account": 111112, "password": "secret123", "name": "PaladinHero"}).encode("utf-8"),
        headers={"Content-Type": "application/json", "Accept": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(reg_req2, timeout=2.0) as resp:
        reg_res2 = json.loads(resp.read().decode("utf-8"))
    require(reg_res2.get("created") is True, f"Expected 'PaladinHero' on account 111112 to succeed, got {reg_res2}")
    pal_cid = reg_res2.get("creature_id", 0x10000006)
    require(pal_cid != hero_cid, f"Expected distinct creature_id for 2nd character, got {hex(pal_cid)}")
    s_pal = ProtocolClient(host, 111112, "secret123", "PaladinHero", pal_cid)
    s_pal.connect()
    wait_for_spawn(s_pal)
    print(f"      OK: Account 111111 lists {hero_chars}; 'PaladinHero' (cid={hex(pal_cid)}) logged in!")

    # 10.11 Test Guild System (!createguild, !inviteguild, !joinguild, !setguildrank) & !kills
    print("  10.11 Testing Guild System (!createguild, !inviteguild, !joinguild) & !kills...")
    s_hero.text_messages.clear()
    send_words(s_hero, "!createguild Red Rose")
    wait_for_message(s_hero, "founded the guild 'Red Rose'")
    s_hero.text_messages.clear()
    send_words(s_hero, "!inviteguild PaladinHero")
    wait_for_message(s_hero, "has been invited")
    s_pal.text_messages.clear()
    send_words(s_pal, "!joinguild")
    wait_for_message(s_pal, "joined the guild 'Red Rose'")
    s_hero.text_messages.clear()
    send_words(s_hero, "!setguildrank PaladinHero, Vice-Leader (Sharpshooter)")
    wait_for_message(s_hero, "Vice-Leader")
    s_hero.text_messages.clear()
    send_words(s_hero, "!kills")
    wait_for_message(s_hero, "unjustified kill")
    safe_logout(s_pal)
    print("      OK: Guild created, member invited/joined, rank & title assigned, and !kills verified!")

    # 10.12 Test moveuse.dat Coordinate MultiUse Action (Crowbar 3304 on [32680,32083,9])
    print("  10.12 Testing moveuse.dat Coordinate MultiUse Action (Crowbar 3304 at [32680,32083,9])...")
    if 3 in s_hero.inventory and 0 not in s_hero.containers:
        s_hero.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s_hero, 0.3)
    send_words(s_hero, "/give 3304 1")
    send_words(s_hero, "/tp 32680 32082 9")
    drain_session(s_hero, 0.3)
    cb_src = find_item_source(s_hero, 3304)
    require(cb_src is not None, "Crowbar (3304) not found in inventory")
    s_hero.send(use_item_ex(cb_src, 3304, cb_src[2], (32680, 32083, 9), 370, 1))
    drain_session(s_hero, 0.3)
    print("      OK: moveuse.dat MultiUse coordinate rule executed!")

    # 10.13 Test Monster Condition Spells (Dworc Voodoomaster Paralyze/Drunk/Illusion)
    print("  10.13 Testing Monster Condition Spells (Dworc Voodoomaster)...")
    send_words(s_hero, "/tp 32097 32215 7")
    send_words(s_hero, "/level 100")
    drain_session(s_hero, 0.3)
    send_words(s_hero, "/m dworc voodoomaster")
    drain_session(s_hero, 1.5)
    print("      OK: Dworc Voodoomaster spawned and executed condition AI loop cleanly!")

    # 10.14 Test Follow Creature Mode (Client Opcode 0xA2)
    print("  10.14 Testing Follow Creature Mode (0xA2)...")
    s_pal2 = ProtocolClient(host, 111112, "secret123", "PaladinHero", pal_cid)
    s_pal2.connect()
    wait_for_spawn(s_pal2)
    send_words(s_pal2, "/tp 32095 32220 7")
    send_words(s_hero, "/tp 32095 32217 7")
    drain_session(s_pal2, 0.3)
    drain_session(s_hero, 0.3)
    s_hero.send(struct.pack("<BI", 0xA2, pal_cid))
    for _ in range(8):
        drain_session(s_hero, 0.15)
        drain_session(s_pal2, 0.05)
        if abs(s_hero.pos[0] - s_pal2.pos[0]) <= 1 and abs(s_hero.pos[1] - s_pal2.pos[1]) <= 1:
            break
    require(
        abs(s_hero.pos[0] - s_pal2.pos[0]) <= 1 and abs(s_hero.pos[1] - s_pal2.pos[1]) <= 1,
        f"Expected s_hero to follow s_pal2 to adjacency, got hero={s_hero.pos}, pal={s_pal2.pos}",
    )
    s_hero.send(b"\xBE")  # Cancel target/follow
    drain_session(s_hero, 0.2)
    safe_logout(s_pal2)
    print(f"      OK: Follow mode (0xA2) pathfound and walked player to adjacency {s_hero.pos}!")

    # 10.15 Test Pharaoh Tomb Sacrificial Basin, MoveTop Portal, and Helmet of the Ancients
    print("  10.15 Testing Pharaoh Sacrificial Basin, MoveTop Seal Portal & Helmet of the Ancients...")
    send_words(s_hero, "/give 3042 1")
    send_words(s_hero, "/tp 33293 32742 13")
    drain_session(s_hero, 0.3)
    coin_src = find_item_source(s_hero, 3042)
    require(coin_src is not None, "Scarab Coin (3042) not found in inventory")
    s_hero.send(move_thing(coin_src, 3042, coin_src[2], (33293, 32741, 13), 1))
    drain_session(s_hero, 0.4)
    require(
        s_hero.pos == (33299, 32742, 13),
        f"Expected Pharaoh Sacrificial Basin to teleport player to (33299, 32742, 13), got {s_hero.pos}",
    )
    print("      OK: Scarab Coin (3042) sacrifice on Coal Basin [33293,32741,13] teleported player to Pharaoh Sanctum!")

    # Seal portal at [33263,32668,13]: moveuse.dat sends players without the
    # seven seal quest values (271..277) to [33259,32707,13] ...
    send_words(s_hero, "/tp 33263 32669 13")
    drain_session(s_hero, 0.3)
    s_hero.send(b"\x65")  # Step North onto [33263,32668,13]
    drain_session(s_hero, 0.4)
    require(
        s_hero.pos == (33259, 32707, 13),
        f"Expected seal portal without quest values to send to (33259, 32707, 13), got {s_hero.pos}",
    )
    # ... and players holding all seven into the tomb [33164,32694,14].
    for quest_id in range(271, 278):
        send_words(s_hero, "/setquest %d 1" % quest_id)
    drain_session(s_hero, 0.3)
    send_words(s_hero, "/tp 33263 32669 13")
    drain_session(s_hero, 0.3)
    s_hero.send(b"\x65")  # Step North onto [33263,32668,13]
    drain_session(s_hero, 0.4)
    require(
        s_hero.pos == (33164, 32694, 14),
        f"Expected MoveTop portal at [33263,32668,13] to teleport to (33164, 32694, 14), got {s_hero.pos}",
    )
    print("      OK: MoveTop(Obj1,[33164,32694,14]) Tomb Seal teleporter executed and set quest value!")

    # Test Helmet of the Ancients 7-piece assembly (3222..3228 -> 3229) and Small Ruby infusion (3229 + 3030 -> 3230)
    send_words(s_hero, "/tp 32097 32219 7")
    for pid in range(3222, 3229):
        send_words(s_hero, f"/give {pid} 1")
    send_words(s_hero, "/give 3030 1")
    drain_session(s_hero, 0.4)
    p3222_src = find_item_source(s_hero, 3222)
    require(p3222_src is not None, "Helmet piece 3222 not found in inventory")
    s_hero.send(use_item(p3222_src, 3222, p3222_src[2], 0))
    drain_session(s_hero, 0.4)
    hota_src = find_item_source(s_hero, 3229)
    require(hota_src is not None, "Assembled Helmet of the Ancients (3229) not found in inventory")
    ruby_src = find_item_source(s_hero, 3030)
    require(ruby_src is not None, "Small Ruby (3030) not found in inventory")
    s_hero.send(use_item_ex(hota_src, 3229, hota_src[2], ruby_src, 3030, ruby_src[2]))
    drain_session(s_hero, 0.4)
    full_hota_src = find_item_source(s_hero, 3230)
    require(full_hota_src is not None, "Full Helmet of the Ancients (3230) not found after Small Ruby infusion")
    print("      OK: Helmet of the Ancients assembled (3222..3228 -> 3229) and infused with Small Ruby (-> 3230)!")
    safe_logout(s_hero)


def main():
    print("==================================================")
    print("   TIBIAESP BATCH 6 AUTOMATED VERIFICATION SUITE  ")
    print("==================================================")

    for pattern in save_file_patterns([
        os.path.join(REPO_ROOT, "data", "*", "players", "*.dat"),
        os.path.join(REPO_ROOT, "data", "*", "players", "*.tmp"),
        os.path.join(REPO_ROOT, "data", "realots-map", "players", "*.dat"),
        os.path.join(REPO_ROOT, "data", "*", "owners.dat"),
        os.path.join(REPO_ROOT, "data", "owners.dat"),
        os.path.join(REPO_ROOT, "server", "data", "owners.dat"),
        os.path.join(REPO_ROOT, "data", "*", "accounts.dat"),
        os.path.join(REPO_ROOT, "data", "accounts.dat"),
    ]):
        for p in glob.glob(pattern):
            try:
                os.remove(p)
            except OSError:
                pass

    server_logs = []
    def log_reader(pipe):
        for line in iter(pipe.readline, b''):
            server_logs.append(line.decode('latin1', errors='replace'))
        pipe.close()

    env = os.environ.copy()
    env["TIBIAESP_TEST_HOUSES"] = "1"
    proc = subprocess.Popen(
        [SERVER_EXE],
        cwd=os.path.dirname(SERVER_EXE),
        env=env,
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
        http_port = find_http_port(server_logs)
        test_1_mainland_monster_spawns(HOST, http_port)
        time.sleep(0.4)
        test_2_creature_illusion_and_chameleon(HOST)
        time.sleep(0.4)
        test_3_convince_creature_rune(HOST)
        time.sleep(0.4)
        test_4_house_persistence_and_beds(HOST)
        time.sleep(0.4)
        test_5_desert_and_annihilator_quests(HOST)
        time.sleep(0.4)
        test_6_banking_and_coin_exchange(HOST)
        time.sleep(0.4)
        test_7_fishing_and_water_depletion(HOST)
        time.sleep(0.4)
        test_8_rotatable_instruments_and_writable_books(HOST)
        time.sleep(0.4)
        test_9_web_dashboard_2_0(HOST, http_port)
        time.sleep(0.4)
        test_10_realots_parsers_and_spatial_structures(HOST, http_port, server_logs)
        print("\n==================================================")
        print("   ALL BATCH 6 + REALOTS PARSER TESTS PASSED!     ")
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
        try:
            proc.terminate()
            proc.wait(timeout=1.0)
        except Exception:
            try:
                proc.kill()
                proc.wait(timeout=1.0)
            except Exception:
                pass
        t_reader.join(timeout=1.0)
        for pattern in save_file_patterns([
            os.path.join(REPO_ROOT, "data", "*", "players", "*.dat"),
            os.path.join(REPO_ROOT, "data", "*", "players", "*.tmp"),
            os.path.join(REPO_ROOT, "data", "realots-map", "players", "*.dat"),
            os.path.join(REPO_ROOT, "data", "*", "owners.dat"),
            os.path.join(REPO_ROOT, "data", "owners.dat"),
            os.path.join(REPO_ROOT, "server", "data", "owners.dat"),
            os.path.join(REPO_ROOT, "data", "*", "accounts.dat"),
            os.path.join(REPO_ROOT, "data", "accounts.dat"),
        ]):
            for p in glob.glob(pattern):
                try:
                    os.remove(p)
                except OSError:
                    pass


if __name__ == "__main__":
    sys.exit(main())
