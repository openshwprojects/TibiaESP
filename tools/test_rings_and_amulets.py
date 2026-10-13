#!/usr/bin/env python3
"""Automated verification test suite for Step 1: Timed Rings & Amulets System.

Verifies:
1. Time Ring: +30 speed boost when equipped in slot 9, drops back when unequipped.
   Transformation: inactive 3053 <-> active 3090.
   Look text: displays minutes of energy remaining.
2. Stealth Ring: Invisibility (looktype = 0) broadcast to nearby clients when equipped,
   restores normal looktype when unequipped.
3. Energy Ring: Magic Shield absorbs damage into mana before HP when equipped.
   Damage without Energy Ring goes straight to HP.
4. Ring of Healing: Active Health regeneration pulses when damaged.
5. Amulet of Loss: 100% item drop protection on death, AOL consumed in slot 2.
   Subsequent death without AOL drops backpack as expected.
6. Offline Ring Timer Persistence: Active ring pauses on logout, resumes on login.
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
    drain,
    look_at,
    pump_for,
    pump_until,
    require,
    send_words,
    ACCOUNTS,
)

HOST = "127.0.0.1"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(REPO_ROOT, "server", "tibiaesp.exe")

# Item IDs
ITEM_STEALTH_RING = 3049
ITEM_STEALTH_RING_ACTIVE = 3086
ITEM_POWER_RING = 3050
ITEM_POWER_RING_ACTIVE = 3087
ITEM_ENERGY_RING = 3051
ITEM_ENERGY_RING_ACTIVE = 3088
ITEM_LIFE_RING = 3052
ITEM_LIFE_RING_ACTIVE = 3089
ITEM_TIME_RING = 3053
ITEM_TIME_RING_ACTIVE = 3090
ITEM_SWORD_RING = 3091
ITEM_SWORD_RING_ACTIVE = 3094
ITEM_AXE_RING = 3092
ITEM_AXE_RING_ACTIVE = 3095
ITEM_CLUB_RING = 3093
ITEM_CLUB_RING_ACTIVE = 3096
ITEM_DWARVEN_RING = 3097
ITEM_DWARVEN_RING_ACTIVE = 3099
ITEM_RING_OF_HEALING = 3098
ITEM_RING_OF_HEALING_ACTIVE = 3100
ITEM_AMULET_OF_LOSS = 3057


def drain_session(session, timeout=0.3):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if session.closed or session.sock is None:
            break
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


def connect_client(host, account, password, name, expected_id, max_retries=5):
    for attempt in range(max_retries):
        client = ProtocolClient(host, account, password, name, expected_id)
        try:
            client.connect()
            deadline = time.time() + 2.5
            while time.time() < deadline and not client.closed:
                r, _, _ = select.select([client.sock], [], [], 0.05)
                if r:
                    client.receive()
                    if client.pos is not None:
                        drain_session(client, 0.2)
                        return client
        except Exception as e:
            print(f"      [DEBUG connect_client] attempt {attempt} error: {e}")
            import traceback
            traceback.print_exc()
        try:
            client.close()
        except Exception:
            pass
        time.sleep(0.5)
    require(False, f"Failed to login and spawn character {name} after {max_retries} attempts")


def wait_for_message(client, expected_substring, start_idx=0, timeout=2.0):
    deadline = time.time() + timeout
    curr_idx = start_idx
    while time.time() < deadline:
        drain_session(client, 0.1)
        for mode, text in client.text_messages[curr_idx:]:
            if expected_substring in text:
                return text
        curr_idx = len(client.text_messages)
    all_msgs = [m[1] for m in client.text_messages[start_idx:]]
    raise AssertionError(f"Timed out waiting for message containing {expected_substring!r}. All messages: {all_msgs}")


def get_slot_item(client, slot):
    """Return item_id in specified slot, or 0 if empty."""
    val = client.inventory.get(slot)
    if val is None:
        return 0
    if isinstance(val, tuple):
        return val[0]
    return val


def find_item_slot(client, item_id):
    """Find inventory slot containing the specified item_id."""
    for slot, item_data in client.inventory.items():
        if isinstance(item_data, tuple) and item_data[0] == item_id:
            return slot
        elif item_data == item_id:
            return slot
    return None


def clear_test_slots(client, slots=(2, 3, 5, 6, 9)):
    """Drop specified slots onto the adjacent floor tile to start test in clean state."""
    drop_pos = (client.pos[0] + 1, client.pos[1], client.pos[2])
    for slot in slots:
        item_id = get_slot_item(client, slot)
        if item_id != 0:
            client.send(move_thing((0xFFFF, slot, 0), item_id, 0, drop_pos, 1))
            drain_session(client, 0.1)


def test_time_ring(host):
    print("\n--- [TEST 1] Time Ring (+30 Speed, Transformation & Look Energy) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    base_speed = s1.creatures[s1.player_id]["speed"]
    print(f"  1.1 Initial base speed: {base_speed}")
    require(base_speed == 220, f"Expected initial speed 220, got {base_speed}")

    print("  1.2 Clearing starter equipment in slots 2, 3, 5, 9...")
    clear_test_slots(s1)
    drain_session(s1, 0.2)

    print("  1.3 Giving time ring (/give time 1)...")
    send_words(s1, "/give time 1")
    drain_session(s1, 0.3)

    slot = find_item_slot(s1, ITEM_TIME_RING)
    require(slot is not None, "Time ring not found in inventory after /give")
    print(f"      Time ring arrived in slot {slot}")

    # Inspect inactive ring look text
    msg_idx = len(s1.text_messages)
    s1.send(look_at((0xFFFF, slot, 0), 0))
    msg = wait_for_message(s1, "You see a time ring", start_idx=msg_idx)
    print(f"      Look inactive ring: {msg!r}")
    require("that has energy" not in msg, "Fresh inactive ring should not show energy left text yet")

    print(f"  1.4 Equipping Time Ring into slot 9...")
    s1.send(move_thing((0xFFFF, slot, 0), ITEM_TIME_RING, 0, (0xFFFF, 9, 0), 1))
    drain_session(s1, 0.4)

    ring_in_slot9 = get_slot_item(s1, 9)
    print(f"      Slot 9 item: {ring_in_slot9} (expected active {ITEM_TIME_RING_ACTIVE})")
    require(ring_in_slot9 == ITEM_TIME_RING_ACTIVE, f"Expected active Time Ring {ITEM_TIME_RING_ACTIVE} in slot 9, got {ring_in_slot9}")

    speed_boosted = s1.creature_speeds.get(s1.player_id, s1.creatures[s1.player_id]["speed"])
    print(f"      Speed after equipping: {speed_boosted} (expected {base_speed + 30})")
    require(speed_boosted == base_speed + 30, f"Expected speed {base_speed + 30}, got {speed_boosted}")

    # Inspect active ring look text
    msg_idx = len(s1.text_messages)
    s1.send(look_at((0xFFFF, 9, 0), 0))
    msg = wait_for_message(s1, "energy for", start_idx=msg_idx)
    print(f"      Look active ring: {msg!r}")
    require("energy for 10 minute" in msg, f"Expected ~10 minutes energy, got: {msg}")

    print(f"  1.5 Unequipping Time Ring back to slot {slot}...")
    s1.send(move_thing((0xFFFF, 9, 0), ITEM_TIME_RING_ACTIVE, 0, (0xFFFF, slot, 0), 1))
    drain_session(s1, 0.4)

    ring_unequipped = get_slot_item(s1, slot)
    print(f"      Slot {slot} item: {ring_unequipped} (expected inactive {ITEM_TIME_RING})")
    require(ring_unequipped == ITEM_TIME_RING, f"Expected inactive Time Ring {ITEM_TIME_RING}, got {ring_unequipped}")

    speed_restored = s1.creature_speeds.get(s1.player_id, s1.creatures[s1.player_id]["speed"])
    print(f"      Speed after unequipping: {speed_restored} (expected {base_speed})")
    require(speed_restored == base_speed, f"Expected speed restored to {base_speed}, got {speed_restored}")

    # Inspect paused ring look text
    msg_idx = len(s1.text_messages)
    s1.send(look_at((0xFFFF, slot, 0), 0))
    msg = wait_for_message(s1, "energy for", start_idx=msg_idx)
    print(f"      Look paused ring in hand/bag: {msg!r}")
    require("energy for 10 minute" in msg, f"Expected paused energy text, got: {msg}")

    s1.close()
    time.sleep(0.5)
    print("  OK: Time Ring speed boost, transformations and look energy verified cleanly!")


def test_stealth_ring_and_invisibility(host):
    print("\n--- [TEST 2] Stealth Ring (Invisibility looktype=0 & Restoration) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)
    s2 = connect_client(host, 1235, "1235", "Test2", 0x10000002)

    clear_test_slots(s1)
    drain_session(s1, 0.2)

    require(s1.player_id in s2.creatures, "s2 cannot see s1 in viewport")
    initial_looktype = s2.creatures[s1.player_id]["looktype"]
    print(f"  2.1 s2 views s1 initial looktype: {initial_looktype} (expected 128)")
    require(initial_looktype == 128, f"Expected looktype 128, got {initial_looktype}")

    print("  2.2 Equipping Stealth Ring on s1...")
    send_words(s1, "/give stealth 1")
    drain_session(s1, 0.3)
    slot = find_item_slot(s1, ITEM_STEALTH_RING)
    require(slot is not None, "Stealth ring not found in s1 inventory")

    s1.send(move_thing((0xFFFF, slot, 0), ITEM_STEALTH_RING, 0, (0xFFFF, 9, 0), 1))
    pump_sessions([s1, s2], 0.5)

    ring_in_slot9 = get_slot_item(s1, 9)
    require(ring_in_slot9 == ITEM_STEALTH_RING_ACTIVE, f"Expected active Stealth Ring {ITEM_STEALTH_RING_ACTIVE}, got {ring_in_slot9}")

    outfit_s2_saw = s2.creature_outfits.get(s1.player_id)
    print(f"      s2 received s1 outfit update: {outfit_s2_saw}")
    require(outfit_s2_saw is not None and outfit_s2_saw[0] == 0, f"Expected looktype 0 (invisible), got {outfit_s2_saw}")
    print("      OK: Viewer received looktype=0 rendering player invisible!")

    print("  2.3 Unequipping Stealth Ring on s1...")
    s1.send(move_thing((0xFFFF, 9, 0), ITEM_STEALTH_RING_ACTIVE, 0, (0xFFFF, slot, 0), 1))
    pump_sessions([s1, s2], 0.5)

    ring_unequipped = get_slot_item(s1, slot)
    require(ring_unequipped == ITEM_STEALTH_RING, f"Expected inactive Stealth Ring {ITEM_STEALTH_RING}, got {ring_unequipped}")

    outfit_s2_saw_restored = s2.creature_outfits.get(s1.player_id)
    print(f"      s2 received s1 outfit restore: {outfit_s2_saw_restored}")
    require(outfit_s2_saw_restored is not None and outfit_s2_saw_restored[0] == 128, f"Expected looktype 128, got {outfit_s2_saw_restored}")
    print("      OK: Viewer received normal looktype=128 rendering player visible again!")

    s1.close()
    s2.close()
    time.sleep(0.5)


def test_energy_ring_magic_shield(host):
    print("\n--- [TEST 3] Energy Ring (Magic Shield Absorbs Damage with Mana) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    clear_test_slots(s1)
    drain_session(s1, 0.2)

    # Set level 10 so player has substantial HP and Mana
    send_words(s1, "/level 10")
    drain_session(s1, 0.3)
    require(s1.stats and s1.stats["level"] == 10, "Failed to set level 10")
    print(f"  3.1 Initial Stats: HP={s1.stats['health']}, Mana={s1.stats['mana']}")

    send_words(s1, "/give energy 1")
    drain_session(s1, 0.3)
    slot = find_item_slot(s1, ITEM_ENERGY_RING)
    require(slot is not None, "Energy ring not found in inventory")

    print("  3.2 Equipping Energy Ring in slot 9...")
    s1.send(move_thing((0xFFFF, slot, 0), ITEM_ENERGY_RING, 0, (0xFFFF, 9, 0), 1))
    drain_session(s1, 0.4)
    require(get_slot_item(s1, 9) == ITEM_ENERGY_RING_ACTIVE, "Failed to equip active Energy Ring")

    hp_before = s1.stats["health"]
    mana_before = s1.stats["mana"]
    require(mana_before >= 100, f"Expected at least 100 mana, got {mana_before}")

    print("  3.3 Dealing 40 damage (!hurt 40) with Energy Ring active...")
    send_words(s1, "!hurt 40")
    drain_session(s1, 0.4)

    hp_after = s1.stats["health"]
    mana_after = s1.stats["mana"]
    print(f"      HP: {hp_before} -> {hp_after}, Mana: {mana_before} -> {mana_after}")
    require(hp_after == hp_before, f"Expected HP unchanged ({hp_before}), but got {hp_after}")
    require(mana_after == mana_before - 40, f"Expected Mana reduced by 40 ({mana_before - 40}), but got {mana_after}")
    print("      OK: Magic Shield absorbed 100% of damage using mana!")

    print("  3.4 Unequipping Energy Ring...")
    s1.send(move_thing((0xFFFF, 9, 0), ITEM_ENERGY_RING_ACTIVE, 0, (0xFFFF, slot, 0), 1))
    drain_session(s1, 0.4)
    require(get_slot_item(s1, slot) == ITEM_ENERGY_RING, "Failed to unequip Energy Ring")

    hp_mid = s1.stats["health"]
    mana_mid = s1.stats["mana"]
    print("  3.5 Dealing 40 damage (!hurt 40) WITHOUT Energy Ring...")
    send_words(s1, "!hurt 40")
    drain_session(s1, 0.4)

    hp_final = s1.stats["health"]
    mana_final = s1.stats["mana"]
    print(f"      HP: {hp_mid} -> {hp_final}, Mana: {mana_mid} -> {mana_final}")
    require(hp_final == hp_mid - 40, f"Expected HP reduced by 40 ({hp_mid - 40}), but got {hp_final}")
    require(mana_final == mana_mid, f"Expected Mana unchanged ({mana_mid}), but got {mana_final}")
    print("      OK: Unprotected damage hit HP directly, confirming ring-only magic shield!")

    s1.close()
    time.sleep(0.5)


def test_ring_of_healing_regeneration(host):
    print("\n--- [TEST 4] Ring of Healing (Active Health Regeneration) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    clear_test_slots(s1)
    drain_session(s1, 0.2)

    send_words(s1, "/level 10")
    drain_session(s1, 0.3)
    send_words(s1, "!hurt 30")
    drain_session(s1, 0.3)

    damaged_hp = s1.stats["health"]
    print(f"  4.1 Damaged HP before RoH: {damaged_hp}")

    send_words(s1, "/give roh 1")
    drain_session(s1, 0.3)
    slot = find_item_slot(s1, ITEM_RING_OF_HEALING)
    require(slot is not None, "RoH not found in inventory")

    print("  4.2 Equipping Ring of Healing in slot 9...")
    s1.send(move_thing((0xFFFF, slot, 0), ITEM_RING_OF_HEALING, 0, (0xFFFF, 9, 0), 1))
    drain_session(s1, 0.4)
    require(get_slot_item(s1, 9) == ITEM_RING_OF_HEALING_ACTIVE, "Failed to equip active RoH")

    print("  4.3 Waiting 2.5 seconds for regeneration pulses...")
    pump_sessions([s1], 2.5)

    healed_hp = s1.stats["health"]
    print(f"      HP after 2.5s RoH: {healed_hp} (was {damaged_hp})")
    require(healed_hp > damaged_hp, f"Expected HP regeneration from RoH, but HP stayed at {healed_hp}")
    print(f"      OK: RoH regenerated {healed_hp - damaged_hp} HP!")

    # Unequip RoH
    s1.send(move_thing((0xFFFF, 9, 0), ITEM_RING_OF_HEALING_ACTIVE, 0, (0xFFFF, slot, 0), 1))
    drain_session(s1, 0.3)
    s1.close()
    time.sleep(0.5)


def test_amulet_of_loss(host):
    print("\n--- [TEST 5] Amulet of Loss (100% Item Drop Protection on Death & Consumption) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    print("  5.1 Clearing slots...")
    clear_test_slots(s1)
    drain_session(s1, 0.2)

    # 1. Give AOL first so it lands in empty hand slot 5
    print("  5.2 Equipping AOL in slot 2...")
    send_words(s1, "/give aol 1")
    drain_session(s1, 0.3)
    aol_hand_slot = find_item_slot(s1, ITEM_AMULET_OF_LOSS)
    require(aol_hand_slot is not None, "AOL not found in hand slot")
    s1.send(move_thing((0xFFFF, aol_hand_slot, 0), ITEM_AMULET_OF_LOSS, 0, (0xFFFF, 2, 0), 1))
    drain_session(s1, 0.3)
    require(get_slot_item(s1, 2) == ITEM_AMULET_OF_LOSS, "Failed to move AOL to slot 2")

    # 2. Give sword (lands in empty slot 5) then backpack (lands in slot 3)
    print("  5.3 Equipping sword in slot 5 and backpack in slot 3...")
    send_words(s1, "/give sword 1")
    drain_session(s1, 0.3)
    send_words(s1, "/give backpack 1")
    drain_session(s1, 0.3)

    require(get_slot_item(s1, 2) == ITEM_AMULET_OF_LOSS, "Slot 2 missing AOL")
    require(get_slot_item(s1, 3) != 0, "Slot 3 missing backpack")
    require(get_slot_item(s1, 5) != 0, "Slot 5 missing sword")
    print("      OK: AOL equipped in slot 2, weapon in slot 5, backpack in slot 3")

    print("  5.4 Dying with AOL equipped (!hurt 1000)...")
    send_words(s1, "!hurt 1000")
    drain_session(s1, 0.5)
    s1.close()
    time.sleep(0.5)

    print("  5.5 Reconnecting to verify AOL protection...")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    slot2_item = get_slot_item(s1, 2)
    slot3_item = get_slot_item(s1, 3)
    slot5_item = get_slot_item(s1, 5)

    print(f"      After death: Slot 2 (AOL): {slot2_item} (expected 0 / consumed)")
    print(f"      After death: Slot 3 (Backpack): {slot3_item} (expected preserved)")
    print(f"      After death: Slot 5 (Sword): {slot5_item} (expected preserved)")

    require(slot2_item == 0, f"Expected AOL in slot 2 to be consumed on death, but found {slot2_item}")
    require(slot3_item != 0, "Backpack in slot 3 was lost despite having AOL!")
    require(slot5_item != 0, "Sword was lost despite having AOL!")
    print("      OK: AOL was consumed on death and protected 100% of equipment!")

    print("  5.6 Dying AGAIN without AOL (expected normal equipment drop)...")
    send_words(s1, "!hurt 1000")
    drain_session(s1, 0.5)
    s1.close()
    time.sleep(0.5)

    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    slot3_item_after_unprotected = get_slot_item(s1, 3)
    print(f"      After unprotected death: Slot 3 (Backpack): {slot3_item_after_unprotected} (expected 0 / dropped)")
    require(slot3_item_after_unprotected == 0, f"Expected backpack to drop on unprotected death, but slot 3 still has {slot3_item_after_unprotected}")
    print("      OK: Unprotected death dropped backpack as expected!")

    s1.close()
    time.sleep(0.5)


def test_offline_ring_persistence(host):
    print("\n--- [TEST 6] Offline Ring Timer Persistence (Pause on Logout, Resume on Login) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    clear_test_slots(s1)
    drain_session(s1, 0.2)

    send_words(s1, "/give time 1")
    drain_session(s1, 0.3)
    slot = find_item_slot(s1, ITEM_TIME_RING)
    require(slot is not None, "Time ring not found")

    # Equip in slot 9
    s1.send(move_thing((0xFFFF, slot, 0), ITEM_TIME_RING, 0, (0xFFFF, 9, 0), 1))
    drain_session(s1, 0.4)
    require(get_slot_item(s1, 9) == ITEM_TIME_RING_ACTIVE, "Failed to equip active Time Ring")
    speed_active = s1.creatures[s1.player_id]["speed"]
    print(f"  6.1 Equiped Time Ring in slot 9 (speed: {speed_active})")

    # Clean logout
    print("  6.2 Logging out with active ring...")
    s1.close()
    time.sleep(0.5)

    print("  6.3 Reconnecting to verify active ring and speed boost resumed...")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    slot9_after_login = get_slot_item(s1, 9)
    speed_after_login = s1.creatures[s1.player_id]["speed"]
    print(f"      Slot 9 after login: {slot9_after_login} (expected {ITEM_TIME_RING_ACTIVE})")
    print(f"      Speed after login: {speed_after_login} (expected {speed_active})")

    require(slot9_after_login == ITEM_TIME_RING_ACTIVE, f"Expected active Time Ring {ITEM_TIME_RING_ACTIVE}, got {slot9_after_login}")
    require(speed_after_login == speed_active, f"Expected resumed speed {speed_active}, got {speed_after_login}")

    # Verify look text shows remaining energy
    msg_idx = len(s1.text_messages)
    s1.send(look_at((0xFFFF, 9, 0), 0))
    msg = wait_for_message(s1, "energy for", start_idx=msg_idx)
    print(f"      Look after login: {msg!r}")
    require("energy for" in msg, "Look text missing energy timer after login")

    # Unequip and cleanup
    s1.send(move_thing((0xFFFF, 9, 0), ITEM_TIME_RING_ACTIVE, 0, (0xFFFF, slot, 0), 1))
    drain_session(s1, 0.4)
    s1.close()
    time.sleep(0.5)
    print("  OK: Offline ring timer preservation verified cleanly!")


def main():
    print("==================================================")
    print("   TIMED RINGS & AMULETS VERIFICATION SUITE       ")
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
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    time.sleep(1.0)

    try:
        test_time_ring(HOST)
        test_stealth_ring_and_invisibility(HOST)
        test_energy_ring_magic_shield(HOST)
        test_ring_of_healing_regeneration(HOST)
        test_amulet_of_loss(HOST)
        test_offline_ring_persistence(HOST)
        print("\n==================================================")
        print("   ALL RINGS & AMULETS TESTS PASSED CLEANLY (100%)")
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
