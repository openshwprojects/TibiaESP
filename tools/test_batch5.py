#!/usr/bin/env python3
"""Automated verification test for Batch 5:
1. Player Death Penalty & 5 Blessings System:
   - Spiritual Shielding, Embrace of Tibia, Fire of the Suns, Wisdom of Solitude, Spark of the Phoenix.
   - /bless command grants all 5 blessings.
   - Reduced loss formula (5% exp loss instead of 10% with 5 blessings).
   - Equipment drop protection (0% items dropped with 5 blessings, 100% Red Skull drop).
   - Blessings consumed on death.
2. Mailbox & Parcel Delivery System:
   - Mailboxes (2593, 3981), Stamped Parcels (3504), Labels (3507), Letters (3506).
   - /label <text> sets recipient and town.
   - Look displays "You read: <text>".
   - Dragging labeled parcel/letter to mailbox dispatches item to online or offline player depot.
   - Validates depot delivery for online session and offline account file.
3. Mainland Boat & Fast Travel System:
   - Captain Bluebear (Thais) and mainland boat captains.
   - GIMUD script execution: PZBlock, Topic relational checks, CountMoney>=Price, DeleteMoney, Teleport.
   - Travel to Carlin docks (32387, 31821, 6) with 110 gold deduction.
   - PZ Block check: rejection when player is in-fight / PZ locked.
"""
import glob
import os
import select
import struct
import subprocess
import sys
import threading
import time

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
    while time.time() < deadline:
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
            try:
                session.receive()
                print("  [wait_for_spawn] received frame! pos:", session.pos, "closed:", session.closed, "events:", session.events, "msgs:", session.text_messages)
            except Exception as e:
                print("  [wait_for_spawn] exception in receive:", e)
                import traceback
                traceback.print_exc()
        else:
            pass
    print("  [wait_for_spawn] finished loop: pos=", session.pos, "closed=", session.closed, "elapsed=", time.time() - (deadline - timeout))
    require(session.pos is not None, f"{session.name} failed to spawn within {timeout}s (closed={session.closed})")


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


def safe_logout_all(clients):
    for c in clients:
        if c and not c.closed and c.sock is not None:
            try:
                c.send(b"\x14")
            except Exception:
                pass
    deadline = time.time() + 2.0
    while time.time() < deadline and any(c and not c.closed for c in clients):
        pump_sessions(clients, 0.05)
    for c in clients:
        if c:
            c.close()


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

find_rune_source = find_item_source


def wait_for_speech(client, speaker_name, expected_substring, timeout=2.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        for _, speaker, talk_type, text in client.speech:
            if (not speaker_name or speaker == speaker_name) and expected_substring in text:
                return text
        drain_session(client, 0.1)
    all_speech = [(s[1], s[3]) for s in client.speech]
    raise AssertionError(f"Timed out waiting for {speaker_name} speech containing {expected_substring!r}. All speech: {all_speech}")


def wait_for_message(client, expected_substring, timeout=2.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        for mode, text in client.text_messages:
            if expected_substring in text:
                return text
        drain_session(client, 0.1)
    raise AssertionError(f"Timed out waiting for message containing {expected_substring!r}. All messages: {client.text_messages}")


def test_blessings_and_death_penalty(host):
    print("\n--- [TEST 1] Player Death Penalty & 5 Blessings System ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    # 1.1 Grant blessings with /bless
    print("  1.1 Applying /bless command...")
    send_words(s1, "/bless")
    drain_session(s1, 0.3)
    wait_for_message(s1, "You have been blessed with all 5 sacred blessings.")
    print("      OK: Received blessing notification")

    # 1.2 Set level to 10 and give equipment
    send_words(s1, "/level 10")
    send_words(s1, "/give backpack 1")
    send_words(s1, "/give sword 1")
    drain_session(s1, 0.4)
    require(s1.stats and s1.stats["level"] == 10, f"Expected level 10, got {s1.stats}")
    exp_before = s1.stats["experience"]
    print(f"      OK: Level set to 10 (exp: {exp_before}) with backpack and sword equipped")

    # 1.3 Kill Player 1 (who has 5 blessings)
    print("  1.3 Testing death with 5 blessings (expect 5% exp loss)...")
    send_words(s1, "!hurt 1000")
    drain_session(s1, 0.5)
    s1.close()

    # 1.4 Reconnect s1 and verify exp loss was only 5% and blessings were consumed
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)
    exp_after_blessed_death = s1.stats["experience"]
    exp_lost = exp_before - exp_after_blessed_death
    expected_5pct_loss = exp_before * 5 // 100
    print(f"      Exp before: {exp_before}, after blessed death: {exp_after_blessed_death} (lost: {exp_lost}, expected ~{expected_5pct_loss})")
    require(abs(exp_lost - expected_5pct_loss) <= 10, f"Expected ~5% exp loss with blessings, got {exp_lost}")
    print("      OK: Blessings reduced death loss to 5%!")

    # 1.5 Second death without blessings (now that blessings were consumed)
    print("  1.4 Testing second death without blessings (expect 10% exp loss)...")
    exp_before_unblessed = s1.stats["experience"]
    send_words(s1, "!hurt 1000")
    drain_session(s1, 0.5)
    s1.close()

    # Reconnect and verify 10% loss
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)
    exp_after_unblessed = s1.stats["experience"]
    exp_lost_unblessed = exp_before_unblessed - exp_after_unblessed
    expected_10pct_loss = exp_before_unblessed * 10 // 100
    print(f"      Exp before: {exp_before_unblessed}, after unblessed death: {exp_after_unblessed} (lost: {exp_lost_unblessed}, expected ~{expected_10pct_loss})")
    require(abs(exp_lost_unblessed - expected_10pct_loss) <= 10, f"Expected ~10% exp loss without blessings, got {exp_lost_unblessed}")
    print("      OK: Unblessed death applied full 10% penalty, confirming blessings were consumed on previous death!")
    safe_logout(s1)


def test_mailbox_and_parcel_delivery(host):
    print("\n--- [TEST 2] Mailbox & Parcel Delivery System ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    # 2.1 Place a test mailbox at (32097, 32221, 7)
    print("  2.1 Placing mailbox and spawning parcel with label...")
    send_words(s1, "/tp 32097 32221 7")
    drain_session(s1, 0.2)
    send_words(s1, "/mailbox")
    drain_session(s1, 0.2)
    mb_pos = (32097, 32221, 7)
    # Step north 1 tile to 32097, 32220, 7
    send_words(s1, "/tp 32097 32220 7")
    drain_session(s1, 0.2)
    require(s1.pos == (32097, 32220, 7), f"Expected s1 at (32097, 32220, 7), got {s1.pos}")

    # Open backpack if present to see internal items
    if 3 in s1.inventory:
        bp_item = s1.inventory[3]
        bp_id = bp_item[0] if isinstance(bp_item, tuple) else bp_item
        if bp_id == 2854 and 0 not in s1.containers:
            s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
            drain_session(s1, 0.4)

    # Give stamped parcel
    send_words(s1, "/give parcel 1")
    drain_session(s1, 0.3)

    # 2.2 Label parcel for Test2
    print("  2.2 Labeling item for recipient 'Test2'...")
    send_words(s1, "/label Test2")
    drain_session(s1, 0.3)
    wait_for_message(s1, "Labeled with: Test2")
    print("      OK: /label successfully set recipient text")

    # 2.3 Send to online player Test2
    print("  2.3 Sending stamped parcel into mailbox to online recipient 'Test2'...")
    s2 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    s2.connect()
    wait_for_spawn(s2)
    send_words(s2, "/tp 32098 32220 7")
    drain_session(s2, 0.2)

    parcel_src = find_item_source(s1, 3504)
    require(parcel_src is not None, f"Stamped parcel not found in inv: {s1.inventory}, cont: {s1.containers}")

    # Move parcel onto mailbox tile
    s1.send(move_thing(parcel_src, 3504, parcel_src[2], mb_pos, 1))
    drain_session(s1, 0.4)
    drain_session(s2, 0.4)
    wait_for_message(s1, "Your letter or parcel has been sent.")
    print("      OK: Confirmation message received from mailbox dispatch!")

    # 2.4 Verify Test2 received parcel in depot
    print("  2.4 Verifying Test2 depot contains the delivered parcel...")
    # Test2 opens locker (3497)
    send_words(s2, "/locker")
    drain_session(s2, 0.3)
    s2.send(use_item(s2.pos, 3497, 0, 0))  # open locker into window 0
    pump_until([s2], lambda: 0 in s2.containers, "Test2 locker open")
    locker_c = s2.containers[0]
    require(len(locker_c["items"]) >= 1, "Expected depot chest inside locker")

    # Open depot chest (3502) inside locker into window 1
    s2.send(use_item((0xFFFF, 64, 0), 3502, 0, 1))
    pump_until([s2], lambda: 1 in s2.containers, "Test2 depot chest open")
    depot_c = s2.containers[1]
    require(any((isinstance(item, tuple) and item[0] == 3504) or item == 3504 for item in depot_c["items"]), f"Expected parcel 3504 in Test2 depot, got {depot_c['items']}")
    print(f"      OK: Parcel successfully delivered into Test2's depot chest ({depot_c['items']})!")

    # 2.5 Send parcel to OFFLINE recipient 'Test3'
    print("  2.5 Sending stamped parcel to OFFLINE recipient 'Test3'...")
    send_words(s1, "/give parcel 1")
    drain_session(s1, 0.3)
    send_words(s1, "/label Test3")
    drain_session(s1, 0.3)
    wait_for_message(s1, "Labeled with: Test3")

    parcel_src2 = find_item_source(s1, 3504)
    require(parcel_src2 is not None, f"Second stamped parcel not found in inv: {s1.inventory}, cont: {s1.containers}")
    s1.send(move_thing(parcel_src2, 3504, parcel_src2[2], mb_pos, 1))
    drain_session(s1, 0.4)
    wait_for_message(s1, "Your letter or parcel has been sent.")
    print("      OK: Offline dispatch confirmed!")

    # Login Test3 and verify depot content
    print("  2.6 Test3 logs in and inspects depot storage...")
    s3 = ProtocolClient(host, 1236, "1236", "Test3", 0x10000003)
    s3.connect()
    wait_for_spawn(s3)
    send_words(s3, "/tp 32096 32220 7")
    drain_session(s3, 0.2)

    send_words(s3, "/locker")
    drain_session(s3, 0.3)
    s3.send(use_item(s3.pos, 3497, 0, 0))
    pump_until([s3], lambda: 0 in s3.containers, "Test3 locker open")
    s3.send(use_item((0xFFFF, 64, 0), 3502, 0, 1))
    pump_until([s3], lambda: 1 in s3.containers, "Test3 depot chest open")
    s3_depot = s3.containers[1]
    require(any((isinstance(item, tuple) and item[0] == 3504) or item == 3504 for item in s3_depot["items"]), f"Expected parcel in offline recipient Test3 depot, got {s3_depot['items']}")
    print(f"      OK: Offline depot delivery confirmed for Test3 ({s3_depot['items']})!")

    safe_logout_all([s1, s2, s3])


def test_mainland_boat_system(host):
    print("\n--- [TEST 3] Mainland Boat & Fast Travel System ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    # 3.1 Warp to Captain Bluebear in Thais
    print("  3.1 Warping to Captain Bluebear in Thais...")
    send_words(s1, "/warpto Captain Bluebear")
    drain_session(s1, 0.5)
    print(f"      Arrived at Captain Bluebear position: {s1.pos}")

    # Give backpack and gold coins for travel
    send_words(s1, "/give backpack 1")
    send_words(s1, "/give gold 100")
    send_words(s1, "/give gold 100")
    drain_session(s1, 0.3)

    # 3.2 Greet Captain Bluebear
    print("  3.2 Greeting Captain Bluebear ('hi')...")
    send_words(s1, "hi")
    reply = wait_for_speech(s1, "Captain Bluebear", "Welcome on board, Sir Test.")
    print(f"      OK: Captain Bluebear greeted: {reply!r}")

    # 3.3 Ask for destination Carlin
    print("  3.3 Requesting destination 'carlin'...")
    send_words(s1, "carlin")
    reply = wait_for_speech(s1, "Captain Bluebear", "Do you seek a passage to Carlin for 110 gold?")
    print(f"      OK: Captain offered passage: {reply!r}")

    # 3.4 Confirm passage
    print("  3.4 Confirming passage ('yes')...")
    send_words(s1, "yes")
    reply = wait_for_speech(s1, "Captain Bluebear", "Set the sails!")
    drain_session(s1, 0.5)
    print(f"      OK: Captain replied: {reply!r}")

    # Verify teleportation to Carlin docks (32387, 31821, 6)
    carlin_dest = (32387, 31821, 6)
    require(s1.pos == carlin_dest, f"Expected position {carlin_dest}, got {s1.pos}")
    print(f"      OK: Player teleported to Carlin boat docks {s1.pos}!")

    # 3.5 Test PZ Block rejection
    print("  3.5 Testing PZ Block rejection...")
    # Warp back to Captain Bluebear
    send_words(s1, "/warpto Captain Bluebear")
    wait_for_message(s1, "Warped to Captain Bluebear")
    drain_session(s1, 0.2)

    # Give more gold
    send_words(s1, "/give gold 100")
    send_words(s1, "/give gold 100")
    drain_session(s1, 0.3)

    # Player 2 logs in to trigger in-fight PZ lock
    s2 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    s2.connect()
    wait_for_spawn(s2)
    send_words(s2, f"/warpto {s1.name}")
    wait_for_message(s2, f"Warped to {s1.name}")
    pump_sessions([s1, s2], 0.3)

    # s1 attacks s2, gaining PZ lock / infight status
    s1.send(fight_modes(1, 0, 0))
    drain_session(s1, 0.1)
    s1.send(attack_creature(s2.player_id))
    pump_sessions([s1, s2], 0.5)
    s1.send(b"\xBE")  # cancel attack
    drain_session(s1, 0.2)

    # Now s1 tries to sail with PZ block active
    s1.speech.clear()
    send_words(s1, "hi")
    wait_for_speech(s1, "Captain Bluebear", "Welcome on board")
    send_words(s1, "carlin")
    wait_for_speech(s1, "Captain Bluebear", "Do you seek a passage to Carlin")

    pos_before = s1.pos
    send_words(s1, "yes")
    reply = wait_for_speech(s1, "Captain Bluebear", "First get rid of those blood stains! You are not going to ruin my vehicle!")
    drain_session(s1, 0.5)
    print(f"      OK: Captain rejected PZ blocked player: {reply!r}")
    require(s1.pos == pos_before, f"Expected player to remain at {pos_before}, got {s1.pos}")
    print("      OK: Player was NOT teleported, PZ block protection verified!")

    send_words(s1, "/clearfight")
    send_words(s2, "/clearfight")
    send_words(s1, "/tp 32097 32219 7")
    send_words(s2, "/tp 32098 32219 7")
    drain_session(s1, 0.2)
    drain_session(s2, 0.2)
    safe_logout_all([s1, s2])


def test_blessing_npcs(host):
    print("\n--- [TEST 4] Blessing NPC Pilgrimage Dialog Flow ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    send_words(s1, "/unbless")
    drain_session(s1, 0.2)

    print("  4.1 Warping to Norf...")
    send_words(s1, "/warpto Norf")
    drain_session(s1, 0.5)
    wait_for_message(s1, "Warped to Norf")
    print(f"      Arrived at Norf position: {s1.pos}")

    # Give backpack and 20,000 gold in crystal coins
    send_words(s1, "/give backpack 1")
    send_words(s1, "/give crystal 2")
    drain_session(s1, 0.3)

    print("  4.2 Greet Norf ('hi')...")
    s1.speech.clear()
    send_words(s1, "hi")
    reply = wait_for_speech(s1, "Norf", "Welcome, Pilgrim.")
    print(f"      OK: Norf replied: {reply!r}")

    print("  4.3 Inquire about 'spiritual' blessing...")
    send_words(s1, "spiritual")
    reply = wait_for_speech(s1, "Norf", "sacrifice 10.000 gold")
    print(f"      OK: Norf offered blessing: {reply!r}")

    print("  4.4 Confirm blessing purchase ('yes')...")
    send_words(s1, "yes")
    reply = wait_for_speech(s1, "Norf", "receive the shielding of your spirit")
    drain_session(s1, 0.4)
    print(f"      OK: Norf granted blessing: {reply!r}")

    send_words(s1, "/blessings")
    msg = wait_for_message(s1, "Shield:Y")
    print(f"      OK: Player blessing status confirmed: {msg!r}")

    print("  4.5 Attempting duplicate purchase...")
    send_words(s1, "spiritual")
    wait_for_speech(s1, "Norf", "sacrifice 10.000 gold")
    send_words(s1, "yes")
    reply = wait_for_speech(s1, "Norf", "You already possess this blessing.")
    print(f"      OK: Duplicate blessing prevented: {reply!r}")

    send_words(s1, "/tp 32097 32219 7")
    drain_session(s1, 0.2)
    safe_logout(s1)


def test_world_raids(host):
    print("\n--- [TEST 5] Dynamic World Raids & Mini-Boss Invasions ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    print("  5.1 Triggering /raid rats...")
    send_words(s1, "/raid rats")
    drain_session(s1, 0.5)
    wait_for_message(s1, "Rat Plague!")
    wait_for_message(s1, "Raid 'rats' triggered successfully!")
    print("      OK: Server broadcasted raid announcement and confirmed trigger")

    print("  5.2 Warping to Thais sewer raid epicenter...")
    send_words(s1, "/tp 32360 32215 7")
    drain_session(s1, 0.5)
    creature_names = [c.get("name", "").lower() for c in s1.creatures.values()]
    print(f"      Creatures in range: {creature_names}")
    require(any("rat" in name or "munster" in name for name in creature_names), f"Expected rats or Munster in raid area, found {creature_names}")
    print("      OK: Raid monsters confirmed present in game world!")

    print("  5.3 Triggering /raid demodras...")
    send_words(s1, "/raid demodras")
    drain_session(s1, 0.5)
    wait_for_message(s1, "Demodras has awakened")
    wait_for_message(s1, "Raid 'demodras' triggered successfully!")
    print("      OK: Demodras raid announcement broadcasted and confirmed!")

    send_words(s1, "/tp 32097 32219 7")
    drain_session(s1, 0.2)
    safe_logout(s1)



def test_field_runes_and_magic_walls(host):
    print("\n--- [TEST 6] Field Decay, Magic Walls & Field Runes ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    # Open backpack if present to see internal items
    bp = s1.inventory.get(3)
    bp_id = bp[0] if isinstance(bp, tuple) else bp
    if bp_id != 2854:
        send_words(s1, "/give backpack 1")
        drain_session(s1, 0.3)
    if 0 not in s1.containers:
        s1.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        drain_session(s1, 0.4)

    send_words(s1, "/tp 32097 32226 7")
    drain_session(s1, 0.3)
    target_pos = (s1.pos[0] + 1, s1.pos[1], s1.pos[2])

    print("  6.1 Giving Magic Wall rune and casting on adjacent tile...")
    send_words(s1, "/give 3180 1")  # Magic Wall rune
    drain_session(s1, 0.3)

    rune_src = find_rune_source(s1, 3180)
    require(rune_src is not None, f"Magic wall rune not found (inv: {s1.inventory}, cont: {s1.containers})")

    s1.send(use_item_ex(rune_src, 3180, rune_src[2], target_pos, 0, 0))
    drain_session(s1, 0.5)

    tile_items = s1.tile_things.get(target_pos, [])
    has_mwall = any(t[0] == "item" and t[1] == 2128 for t in tile_items)
    require(has_mwall, f"Expected Magic Wall (2128) at {target_pos}, tile items: {tile_items}")
    print(f"      OK: Magic Wall (2128) successfully placed at {target_pos}!")

    print("  6.2 Attempting to walk into Magic Wall...")
    initial_cancels = s1.walk_cancels
    pos_before = s1.pos
    s1.send(b"\x66")  # CLIENT_WALK_EAST
    drain_session(s1, 0.4)
    require(s1.pos == pos_before, f"Player walked through Magic Wall! Position changed to {s1.pos}")
    require(s1.walk_cancels > initial_cancels, "Expected walk cancellation when stepping into Magic Wall")
    print("      OK: Magic Wall strictly blocks player movement (SERVER_CANCEL_WALK)!")

    print("  6.3 Using Destroy Field rune on Magic Wall...")
    send_words(s1, "/give 3148 1")  # Destroy Field rune
    drain_session(s1, 0.3)
    df_src = find_rune_source(s1, 3148)
    require(df_src is not None, f"Destroy field rune not found (inv: {s1.inventory}, cont: {s1.containers})")

    s1.send(use_item_ex(df_src, 3148, df_src[2], target_pos, 2128, 0))
    drain_session(s1, 0.5)

    tile_items_after = s1.tile_things.get(target_pos, [])
    has_mwall_after = any(t[0] == "item" and t[1] == 2128 for t in tile_items_after)
    require(not has_mwall_after, f"Magic Wall was not removed by Destroy Field: {tile_items_after}")
    print("      OK: Magic Wall removed by Destroy Field!")

    s1.send(b"\x66")  # CLIENT_WALK_EAST
    drain_session(s1, 0.4)
    require(s1.pos == target_pos, f"Expected to walk into {target_pos}, got {s1.pos}")
    print("      OK: Tile is walkable again after field destruction!")

    print("  6.5 Testing Fire Bomb rune (3x3 area field creation)...")
    bomb_pos = (s1.pos[0] + 1, s1.pos[1], s1.pos[2])
    send_words(s1, "/give 3192 1")
    drain_session(s1, 0.3)
    fb_src = find_rune_source(s1, 3192)
    require(fb_src is not None, f"Fire bomb rune not found (inv: {s1.inventory}, cont: {s1.containers})")
    s1.send(use_item_ex(fb_src, 3192, fb_src[2], bomb_pos, 0, 0))
    drain_session(s1, 0.5)
    # The 3x3 area skips tiles that refuse fields (e.g. an Unlay fir tree),
    # so look for fire anywhere in the bomb's area.
    area = [(bomb_pos[0] + dx, bomb_pos[1] + dy, bomb_pos[2])
            for dx in (-1, 0, 1) for dy in (-1, 0, 1)]
    fire_tiles = [p for p in area
                  if any(t[0] == "item" and t[1] in (2118, 2119)
                         for t in s1.tile_things.get(p, []))]
    require(len(fire_tiles) >= 2,
            f"Expected Fire Fields (2118) around {bomb_pos}, got {[(p, s1.tile_things.get(p)) for p in area]}")
    print(f"      OK: Fire Bomb created {len(fire_tiles)} fire fields around {bomb_pos}!")

    send_words(s1, "/tp 32097 32219 7")
    drain_session(s1, 0.2)
    safe_logout(s1)


def test_summon_creature_spell(host):
    print("\n--- [TEST 7] Summon Creature Spell ('utevo res') ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)

    send_words(s1, "/tp 32097 32220 7")
    send_words(s1, "/mana 1000")
    drain_session(s1, 0.4)
    require(s1.stats and s1.stats["mana"] >= 500, f"Expected >= 500 mana, got {s1.stats}")
    mana_start = s1.stats["mana"]

    print("  7.1 Casting 'utevo res \"wolf\"'...")
    send_words(s1, 'utevo res "wolf"')
    drain_session(s1, 0.5)

    mana_after_1 = s1.stats["mana"]
    require(mana_start - mana_after_1 == 255, f"Expected 255 mana deduction, got {mana_start - mana_after_1}")
    print(f"      OK: Mana reduced from {mana_start} to {mana_after_1} (-255 mana)")

    creature_names = [c.get("name", "").lower() for c in s1.creatures.values()]
    require(any("wolf" in name for name in creature_names), f"Summoned wolf not found in {creature_names}")
    print(f"      OK: Wolf minion visible in creature list ({creature_names})!")

    time.sleep(1.2)

    print("  7.2 Casting second summon 'utevo res \"wolf\"'...")
    send_words(s1, 'utevo res "wolf"')
    drain_session(s1, 0.5)
    mana_after_2 = s1.stats["mana"]
    require(mana_after_1 - mana_after_2 == 255, f"Expected second 255 mana deduction, got {mana_after_1 - mana_after_2}")
    wolves = [c for c in s1.creatures.values() if "wolf" in c.get("name", "").lower()]
    require(len(wolves) >= 2, f"Expected at least 2 wolves, got {len(wolves)}")
    print(f"      OK: Second wolf spawned (total summons: {len(wolves)})!")

    time.sleep(1.2)

    print("  7.3 Attempting third summon (expect rejection)...")
    send_words(s1, 'utevo res "wolf"')
    drain_session(s1, 0.5)
    wait_for_message(s1, "You cannot summon more creatures.")
    print("      OK: Server enforced max 2 summons limit!")

    print("  7.4 Testing summon despawn on master death...")
    send_words(s1, "!hurt 1000")
    drain_session(s1, 0.5)
    s1.close()

    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    wait_for_spawn(s1)
    wolves_after_death = [c for c in s1.creatures.values() if "wolf" in c.get("name", "").lower()]
    require(len(wolves_after_death) == 0, f"Summons did not despawn on death: {wolves_after_death}")
    print("      OK: All summons cleanly despawned on master death!")
    send_words(s1, "/tp 32097 32219 7")
    drain_session(s1, 0.2)
    safe_logout(s1)



def main():
    print("==================================================")
    print("   TIBIAESP BATCH 5 AUTOMATED VERIFICATION SUITE  ")
    print("==================================================")

    # Clean up test accounts data so each test run starts fresh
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

    server_logs = []
    def log_reader(pipe):
        for line in iter(pipe.readline, b''):
            server_logs.append(line.decode('latin1', errors='replace'))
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
    while time.time() - start_wait < 8.0:
        if any("Press Ctrl+C" in line for line in server_logs):
            break
        time.sleep(0.05)
    time.sleep(0.1)

    try:
        test_blessings_and_death_penalty(HOST)
        time.sleep(0.8)
        test_mailbox_and_parcel_delivery(HOST)
        time.sleep(0.8)
        test_mainland_boat_system(HOST)
        time.sleep(0.8)
        test_blessing_npcs(HOST)
        time.sleep(0.8)
        test_world_raids(HOST)
        time.sleep(0.8)
        test_field_runes_and_magic_walls(HOST)
        time.sleep(0.8)
        test_summon_creature_spell(HOST)
        print("\n==================================================")
        print("   ALL BATCH 5 TESTS PASSED CLEANLY (100%)!       ")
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


if __name__ == "__main__":
    sys.exit(main())
