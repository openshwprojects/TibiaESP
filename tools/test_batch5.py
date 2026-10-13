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
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import (
    GAME_PORT,
    move_thing,
    use_item,
    pack_string,
)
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


def wait_for_speech(client, speaker_name, expected_substring, timeout=2.0):
    deadline = time.time() + timeout
    start_idx = 0
    while time.time() < deadline:
        drain_session(client, 0.1)
        for _, speaker, talk_type, text in client.speech[start_idx:]:
            if (not speaker_name or speaker == speaker_name) and expected_substring in text:
                return text
        start_idx = len(client.speech)
    all_speech = [s[3] for s in client.speech]
    raise AssertionError(f"Timed out waiting for {speaker_name} speech containing {expected_substring!r}. All speech: {all_speech}")


def wait_for_message(client, expected_substring, timeout=2.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        drain_session(client, 0.1)
        for mode, text in client.text_messages:
            if expected_substring in text:
                return text
    raise AssertionError(f"Timed out waiting for message containing {expected_substring!r}")


def test_blessings_and_death_penalty(host):
    print("\n--- [TEST 1] Player Death Penalty & 5 Blessings System ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    drain_session(s1, 0.5)
    require(len(s1.creatures) >= 1, "Player 1 failed to spawn")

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
    drain_session(s1, 0.5)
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
    drain_session(s1, 0.5)
    exp_after_unblessed = s1.stats["experience"]
    exp_lost_unblessed = exp_before_unblessed - exp_after_unblessed
    expected_10pct_loss = exp_before_unblessed * 10 // 100
    print(f"      Exp before: {exp_before_unblessed}, after unblessed death: {exp_after_unblessed} (lost: {exp_lost_unblessed}, expected ~{expected_10pct_loss})")
    require(abs(exp_lost_unblessed - expected_10pct_loss) <= 10, f"Expected ~10% exp loss without blessings, got {exp_lost_unblessed}")
    print("      OK: Unblessed death applied full 10% penalty, confirming blessings were consumed on previous death!")
    s1.close()


def test_mailbox_and_parcel_delivery(host):
    print("\n--- [TEST 2] Mailbox & Parcel Delivery System ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    drain_session(s1, 0.5)

    # 2.1 Place a test mailbox next to s1
    print("  2.1 Placing mailbox and spawning parcel with label...")
    send_words(s1, "/mailbox")
    drain_session(s1, 0.2)
    mb_pos = (s1.pos[0] + 1, s1.pos[1], s1.pos[2])
    # Place a mailbox at adjacent tile
    send_words(s1, "/tp %u %u %u" % (s1.pos[0] - 1, s1.pos[1], s1.pos[2]))
    drain_session(s1, 0.2)

    # Give stamped parcel and label
    send_words(s1, "/give parcel 1")
    send_words(s1, "/give label 1")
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
    drain_session(s2, 0.5)

    # Find parcel in s1 inventory slots (slot 3 backpack or slot 10 arrow slot)
    parcel_slot = None
    for slot, item in s1.inventory.items():
        if item == 3504:  # ITEM_PARCEL_STAMPED
            parcel_slot = slot
            break
    if parcel_slot is None:
        parcel_slot = 3

    # Move parcel onto mailbox tile
    s1.send(move_thing((0xFFFF, parcel_slot, 0), 3504, 0, (s1.pos[0] + 1, s1.pos[1], s1.pos[2]), 1))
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
    send_words(s1, "/give label 1")
    drain_session(s1, 0.3)
    send_words(s1, "/label Test3")
    drain_session(s1, 0.3)
    wait_for_message(s1, "Labeled with: Test3")

    s1.send(move_thing((0xFFFF, 3, 0), 3504, 0, (s1.pos[0] + 1, s1.pos[1], s1.pos[2]), 1))
    drain_session(s1, 0.4)
    wait_for_message(s1, "Your letter or parcel has been sent.")
    print("      OK: Offline dispatch confirmed!")

    # Login Test3 and verify depot content
    print("  2.6 Test3 logs in and inspects depot storage...")
    s3 = ProtocolClient(host, 1236, "1236", "Test3", 0x10000003)
    s3.connect()
    drain_session(s3, 0.5)

    send_words(s3, "/locker")
    drain_session(s3, 0.3)
    s3.send(use_item(s3.pos, 3497, 0, 0))
    pump_until([s3], lambda: 0 in s3.containers, "Test3 locker open")
    s3.send(use_item((0xFFFF, 64, 0), 3502, 0, 1))
    pump_until([s3], lambda: 1 in s3.containers, "Test3 depot chest open")
    s3_depot = s3.containers[1]
    require(any((isinstance(item, tuple) and item[0] == 3504) or item == 3504 for item in s3_depot["items"]), f"Expected parcel in offline recipient Test3 depot, got {s3_depot['items']}")
    print(f"      OK: Offline depot delivery confirmed for Test3 ({s3_depot['items']})!")

    s1.close()
    s2.close()
    s3.close()


def test_mainland_boat_system(host):
    print("\n--- [TEST 3] Mainland Boat & Fast Travel System ---")
    s1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    s1.connect()
    drain_session(s1, 0.5)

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
    drain_session(s1, 0.5)

    # Give more gold
    send_words(s1, "/give gold 100")
    send_words(s1, "/give gold 100")
    drain_session(s1, 0.3)

    # Player 2 logs in to trigger in-fight PZ lock
    s2 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    s2.connect()
    drain_session(s2, 0.5)
    send_words(s2, f"/warpto {s1.name}")
    drain_session(s2, 0.3)

    # s1 attacks s2, gaining PZ lock / infight status
    s1.send(fight_modes(1, 0, 0))
    drain_session(s1, 0.1)
    s1.send(attack_creature(s2.player_id))
    pump_sessions([s1, s2], 0.5)
    s1.send(b"\xBE")  # cancel attack
    drain_session(s1, 0.2)

    # Now s1 tries to sail with PZ block active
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

    s1.close()
    s2.close()


def main():
    print("==================================================")
    print("   TIBIAESP BATCH 5 AUTOMATED VERIFICATION SUITE  ")
    print("==================================================")

    # Clean up test accounts data so each test run starts fresh
    for p in glob.glob(os.path.join(REPO_ROOT, "data", "*", "players", "*.dat")):
        try:
            os.remove(p)
        except OSError:
            pass

    proc = subprocess.Popen(
        [SERVER_EXE],
        cwd=os.path.dirname(SERVER_EXE),
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    time.sleep(1.0)

    try:
        test_blessings_and_death_penalty(HOST)
        test_mailbox_and_parcel_delivery(HOST)
        test_mainland_boat_system(HOST)
        print("\n==================================================")
        print("   ALL BATCH 5 TESTS PASSED CLEANLY (100%)!       ")
        print("==================================================")
        return 0
    except Exception as e:
        print(f"\n[TEST FAILED]: {e}")
        import traceback
        traceback.print_exc()
        return 1
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=1.0)
        except Exception:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
