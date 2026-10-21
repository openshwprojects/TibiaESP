#!/usr/bin/env python3
"""Automated verification test suite for Step 2: Status Conditions Engine.

Verifies:
1. Invisibility Spell (utana vid):
   - Outfits broadcast looktype=0 to viewers when invisible.
   - Invisible timer expiration or !cure restores normal looktype.
2. Paralyze Rune (3165):
   - Casting paralyze rune on player slows speed from 220 to 40.
   - Sets ICON_PARALYZE (0x20) in status icons (0xA2).
3. Paralyze Cure via Healing:
   - exura and Intense Healing (IH 3152) / UH instantly cure paralyze and restore speed.
   - Clears ICON_PARALYZE bit.
4. Haste & Paralyze Interaction:
   - utani hur grants speed boost and sets ICON_HASTE (0x40).
   - Paralyze strips haste and drops speed to 40.
   - Casting haste while paralyzed breaks paralyze and restores boosted speed.
5. Drunkenness & Dwarven Ring:
   - Drinking beer/wine sets ICON_DRUNK (0x08) and appends "...hic!" to speech.
   - Equipping Dwarven Ring (3097 -> 3099 active) instantly cures drunkenness.
   - Drinking beer while wearing Dwarven Ring prevents drunkenness.
6. Magic Shield Spell (utamo vita):
   - Sets ICON_MANASHIELD (0x10).
   - Absorbs damage into mana pool instead of health.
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
    place_client_adjacent,
    pump_for,
    pump_until,
    require,
    send_words,
    ACCOUNTS,
)
from test_map_interactions import use_item_ex

HOST = "127.0.0.1"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(REPO_ROOT, "server", "tibiaesp.exe")

# Status Icons (Opcode 0xA2)
ICON_POISON     = 0x0001
ICON_BURN       = 0x0002
ICON_ENERGY     = 0x0004
ICON_DRUNK      = 0x0008
ICON_MANASHIELD = 0x0010
ICON_PARALYZE   = 0x0020
ICON_HASTE      = 0x0040
ICON_SWORDS     = 0x0080
ICON_PZ         = 0x2000
ICON_PZBLOCK    = 0x4000

# Item IDs
ITEM_MUG                = 2880
ITEM_DWARVEN_RING       = 3097
ITEM_DWARVEN_RING_ACTIVE = 3099
ITEM_IH_RUNE            = 3152
ITEM_PARALYZE_RUNE      = 3165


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
        try:
            client.close()
        except Exception:
            pass
        time.sleep(0.5)
    require(False, f"Failed to login and spawn character {name} after {max_retries} attempts")


def get_slot_item(client, slot):
    val = client.inventory.get(slot)
    if val is None:
        return 0
    if isinstance(val, tuple):
        return val[0]
    return val


def find_item_slot(client, item_id):
    for slot, item_data in client.inventory.items():
        if isinstance(item_data, tuple) and item_data[0] == item_id:
            return slot
        elif item_data == item_id:
            return slot
    return None


def clear_test_slots(client, slots=(2, 3, 5, 6, 9)):
    drop_pos = (client.pos[0] + 1, client.pos[1], client.pos[2])
    for slot in slots:
        item_id = get_slot_item(client, slot)
        if item_id != 0:
            client.send(move_thing((0xFFFF, slot, 0), item_id, 0, drop_pos, 1))
            drain_session(client, 0.1)


def test_invisibility_spell(host):
    print("\n--- [TEST 1] Invisibility Spell (utana vid: looktype=0 & Restoration) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)
    s2 = connect_client(host, 1235, "1235", "Test2", 0x10000002)
    pump_sessions([s1, s2], 0.4)
    require(s1.player_id in s2.creatures, "s2 cannot see s1 in viewport")

    initial_looktype = s2.creatures.get(s1.player_id, {}).get("looktype", 128)
    print(f"  1.1 Initial S1 looktype seen by S2: {initial_looktype}")
    require(initial_looktype == 128, f"Expected initial looktype 128, got {initial_looktype}")

    print("  1.2 Leveling up S1 to 35 and restoring mana for utana vid (440 mana)...")
    send_words(s1, "/level 35")
    send_words(s1, "/mana 500")
    drain_session(s1, 0.3)

    print("  1.3 S1 casts 'utana vid'...")
    send_words(s1, "utana vid")
    pump_sessions([s1, s2], 0.5)

    s2_saw_outfit = s2.creature_outfits.get(s1.player_id)
    print(f"      S2 received S1 outfit update: {s2_saw_outfit}")
    require(s2_saw_outfit is not None and s2_saw_outfit[0] == 0,
            f"Expected S2 to see S1 looktype 0 (invisible), got {s2_saw_outfit}")
    print("      OK: Invisibility spell successfully broadcast looktype=0!")

    print("  1.4 Curing invisibility with '!cure'...")
    send_words(s1, "!cure")
    pump_sessions([s1, s2], 0.5)

    s2_saw_outfit_restored = s2.creature_outfits.get(s1.player_id)
    print(f"      S2 received S1 outfit restore: {s2_saw_outfit_restored}")
    require(s2_saw_outfit_restored is not None and s2_saw_outfit_restored[0] == 128,
            f"Expected restored looktype 128, got {s2_saw_outfit_restored}")
    print("      OK: Invisibility cured and original looktype restored!")

    s1.send(b"\x14")
    s1.close()
    s2.close()
    time.sleep(0.5)
    print("  OK: Invisibility spell mechanics verified cleanly!")


def test_paralyze_rune_and_cure(host):
    print("\n--- [TEST 2] Paralyze Rune (3165: Speed 40, ICON_PARALYZE) & Cure via Healing ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)
    s2 = connect_client(host, 1235, "1235", "Test2", 0x10000002)

    # Teleport both outside PZ (e.g. 32109 32205 7)
    print("  2.1 Teleporting players outside Protection Zone and clearing starter slots...")
    send_words(s2, "/tp 32109 32205 7")
    pump_sessions([s1, s2], 0.5)
    place_client_adjacent(s1, s2, [s1, s2], "positioning S1 adjacent to S2 outside PZ")
    pump_sessions([s1, s2], 0.5)
    clear_test_slots(s1)
    clear_test_slots(s2)
    pump_sessions([s1, s2], 0.3)

    s2_base_speed = s2.creatures.get(s2.player_id, {}).get("speed", 220)
    print(f"      S2 initial speed: {s2_base_speed}")
    require(s2_base_speed == 220, f"Expected base speed 220, got {s2_base_speed}")

    print("  2.2 S1 acquires Paralyze Rune (/give paralyze 1)...")
    send_words(s1, "/give paralyze 1")
    drain_session(s1, 0.3)
    rune_slot = find_item_slot(s1, ITEM_PARALYZE_RUNE)
    require(rune_slot is not None, "Paralyze rune not found in S1 inventory")

    print(f"  2.3 S1 uses Paralyze Rune on S2 at {s2.pos}...")
    s1.send(use_item_ex((0xFFFF, rune_slot, 0), ITEM_PARALYZE_RUNE, 0,
                        (s2.pos[0], s2.pos[1], s2.pos[2]), 0, 0))
    pump_sessions([s1, s2], 0.6)

    s2_paralyzed_speed = s2.creature_speeds.get(s2.player_id)
    print(f"      S2 speed after paralyze: {s2_paralyzed_speed} (expected 40)")
    require(s2_paralyzed_speed == 40, f"Expected speed 40, got {s2_paralyzed_speed}")

    print(f"      S2 status icons: 0x{s2.icons:04X} (expected ICON_PARALYZE 0x{ICON_PARALYZE:04X})")
    require((s2.icons & ICON_PARALYZE) != 0, f"Expected ICON_PARALYZE bit in icons 0x{s2.icons:04X}")
    print("      OK: Paralyze rune reduced speed to 40 and set ICON_PARALYZE!")

    # Test Cure via 'exura'
    print("  2.4 S2 casts 'exura' to cure paralyze...")
    send_words(s2, "/mana 50")
    send_words(s2, "exura")
    pump_sessions([s1, s2], 0.5)

    s2_cured_speed = s2.creature_speeds.get(s2.player_id)
    print(f"      S2 speed after exura: {s2_cured_speed} (expected 220)")
    require(s2_cured_speed == 220, f"Expected restored speed 220, got {s2_cured_speed}")
    require((s2.icons & ICON_PARALYZE) == 0, f"ICON_PARALYZE still active in icons 0x{s2.icons:04X}")
    print("      OK: 'exura' cured paralyze, restored speed to 220, and cleared ICON_PARALYZE!")

    # Test Paralyze again and cure via Intense Healing Rune (3152)
    print("  2.5 S2 is paralyzed again via debug command (!paralyze 20)...")
    send_words(s2, "!paralyze 20")
    drain_session(s2, 0.3)
    require(s2.creature_speeds.get(s2.player_id) == 40, "Paralyze failed to set speed 40")

    print("  2.6 S2 uses Intense Healing (IH 3152) rune on self...")
    send_words(s2, "/give ih 1")
    drain_session(s2, 0.3)
    ih_slot = find_item_slot(s2, ITEM_IH_RUNE)
    require(ih_slot is not None, "IH rune not found in S2 inventory")

    s2.send(use_item_ex((0xFFFF, ih_slot, 0), ITEM_IH_RUNE, 0, (0xFFFF, 0, 0), 0, 0))
    pump_sessions([s1, s2], 0.5)

    s2_ih_speed = s2.creature_speeds.get(s2.player_id)
    print(f"      S2 speed after IH rune: {s2_ih_speed} (expected 220)")
    require(s2_ih_speed == 220, f"Expected restored speed 220, got {s2_ih_speed}")
    require((s2.icons & ICON_PARALYZE) == 0, f"ICON_PARALYZE still active after IH")
    print("      OK: Intense Healing rune cured paralyze successfully!")

    s1.close()
    s2.close()
    time.sleep(0.5)


def test_haste_and_paralyze_interaction(host):
    print("\n--- [TEST 3] Haste & Paralyze Interaction (Speed Boost, Stripping & Break) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    print("  3.1 S1 levels up to 20 with 200 mana for 'utani hur'...")
    send_words(s1, "/level 20")
    send_words(s1, "/mana 200")
    drain_session(s1, 0.3)

    base_speed = s1.creatures.get(s1.player_id, {}).get("speed", 220)
    print(f"      Base speed: {base_speed}")

    print("  3.2 S1 casts 'utani hur'...")
    send_words(s1, "utani hur")
    drain_session(s1, 0.4)

    # utani hur power=30: bonus = floor(220 * 0.3) = 66 -> speed = 286 (or formula bonus)
    haste_speed = s1.creature_speeds.get(s1.player_id)
    print(f"      Speed after utani hur: {haste_speed}")
    require(haste_speed > base_speed, f"Expected speed > {base_speed}, got {haste_speed}")
    print(f"      Status icons: 0x{s1.icons:04X} (expected ICON_HASTE 0x{ICON_HASTE:04X})")
    require((s1.icons & ICON_HASTE) != 0, f"Expected ICON_HASTE bit set in 0x{s1.icons:04X}")
    print("      OK: Haste granted speed boost and ICON_HASTE!")

    print("  3.3 Paralyzing S1 (!paralyze 20)...")
    send_words(s1, "!paralyze 20")
    drain_session(s1, 0.4)

    paralyzed_speed = s1.creature_speeds.get(s1.player_id)
    print(f"      Speed after paralyze: {paralyzed_speed} (expected 40)")
    require(paralyzed_speed == 40, f"Expected speed 40, got {paralyzed_speed}")
    require((s1.icons & ICON_HASTE) == 0, "ICON_HASTE should be stripped by paralyze")
    require((s1.icons & ICON_PARALYZE) != 0, "ICON_PARALYZE should be active")
    print("      OK: Paralyze stripped haste and reduced speed to 40!")

    print("  3.4 Waiting for spell exhaustion, then S1 casts 'utani hur' while paralyzed to break paralyze...")
    time.sleep(1.0)
    send_words(s1, "/mana 200")
    send_words(s1, "utani hur")
    drain_session(s1, 0.4)

    restored_haste_speed = s1.creature_speeds.get(s1.player_id)
    print(f"      Speed after breaking paralyze with haste: {restored_haste_speed}")
    require(restored_haste_speed == haste_speed, f"Expected restored haste speed {haste_speed}, got {restored_haste_speed}")
    require((s1.icons & ICON_PARALYZE) == 0, "ICON_PARALYZE should be cleared by haste")
    require((s1.icons & ICON_HASTE) != 0, "ICON_HASTE should be set")
    print("      OK: Haste successfully broke paralyze!")

    s1.close()
    time.sleep(0.5)


def test_drunkenness_and_dwarven_ring(host):
    print("\n--- [TEST 4] Drunkenness & Dwarven Ring Cure / Immunity ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)
    s2 = connect_client(host, 1235, "1235", "Test2", 0x10000002)

    pump_sessions([s1, s2], 0.4)
    require(s1.player_id in s2.creatures, "s2 cannot see s1 in viewport")
    clear_test_slots(s1)
    drain_session(s1, 0.2)

    print("  4.1 S1 gets beer (/give beer 1)...")
    send_words(s1, "/give beer 1")
    drain_session(s1, 0.3)
    beer_slot = find_item_slot(s1, ITEM_MUG)
    require(beer_slot is not None, "Beer mug not found in S1 inventory")

    print(f"  4.2 S1 drinks beer from slot {beer_slot}...")
    s1.send(use_item((0xFFFF, beer_slot, 0), ITEM_MUG, 0, 0))
    pump_sessions([s1, s2], 0.5)

    print(f"      S1 status icons: 0x{s1.icons:04X} (expected ICON_DRUNK 0x{ICON_DRUNK:04X})")
    require((s1.icons & ICON_DRUNK) != 0, f"Expected ICON_DRUNK bit set in 0x{s1.icons:04X}")
    print("      OK: Drinking beer activated ICON_DRUNK!")

    print("  4.3 S1 speaks: 'Hello tavern'...")
    speech_count_before = len(s2.speech)
    send_words(s1, "Hello tavern")
    pump_sessions([s1, s2], 0.5)

    require(len(s2.speech) > speech_count_before, "S2 did not receive speech from S1")
    last_speech = [sp for sp in s2.speech if sp[1] == s1.name][-1][3]
    print(f"      S2 heard from S1: {last_speech!r}")
    require(last_speech.endswith(" ...hic!"), f"Expected speech to end with ' ...hic!', got {last_speech!r}")
    print("      OK: Drunk speech successfully appended ' ...hic!'")

    print("  4.4 S1 equips Dwarven Ring into slot 9...")
    send_words(s1, "/give dwarven 1")
    drain_session(s1, 0.3)
    ring_slot = find_item_slot(s1, ITEM_DWARVEN_RING)
    require(ring_slot is not None, "Dwarven ring not found in S1 inventory")

    s1.send(move_thing((0xFFFF, ring_slot, 0), ITEM_DWARVEN_RING, 0, (0xFFFF, 9, 0), 1))
    pump_sessions([s1, s2], 0.5)

    ring_in_slot9 = get_slot_item(s1, 9)
    print(f"      Slot 9 item: {ring_in_slot9} (expected active Dwarven Ring {ITEM_DWARVEN_RING_ACTIVE})")
    require(ring_in_slot9 == ITEM_DWARVEN_RING_ACTIVE, f"Expected active Dwarven Ring {ITEM_DWARVEN_RING_ACTIVE}, got {ring_in_slot9}")

    print(f"      S1 status icons after equipping ring: 0x{s1.icons:04X}")
    require((s1.icons & ICON_DRUNK) == 0, f"Dwarven ring failed to clear ICON_DRUNK (icons: 0x{s1.icons:04X})")
    print("      OK: Dwarven ring instantly cured drunkenness!")

    print("  4.5 S1 speaks while wearing Dwarven Ring: 'I am sober'...")
    speech_count_before = len(s2.speech)
    send_words(s1, "I am sober")
    pump_sessions([s1, s2], 0.5)

    require(len(s2.speech) > speech_count_before, "S2 did not receive speech")
    sober_speech = [sp for sp in s2.speech if sp[1] == s1.name][-1][3]
    print(f"      S2 heard from S1: {sober_speech!r}")
    require(not sober_speech.endswith("...hic!"), f"Dwarven ring equipped but speech still has hic: {sober_speech!r}")
    require(sober_speech == "I am sober", f"Expected exact speech 'I am sober', got {sober_speech!r}")
    print("      OK: Speech is completely sober with Dwarven Ring!")

    print("  4.6 S1 drinks beer again while Dwarven Ring is equipped...")
    send_words(s1, "/give beer 1")
    drain_session(s1, 0.3)
    beer_slot2 = find_item_slot(s1, ITEM_MUG)
    require(beer_slot2 is not None, "Second beer mug not found")

    s1.send(use_item((0xFFFF, beer_slot2, 0), ITEM_MUG, 0, 0))
    pump_sessions([s1, s2], 0.5)

    print(f"      S1 status icons: 0x{s1.icons:04X}")
    require((s1.icons & ICON_DRUNK) == 0, f"Dwarven Ring failed to prevent drunkenness (icons: 0x{s1.icons:04X})")
    print("      OK: Dwarven Ring provided complete immunity against drunkenness!")

    s1.close()
    s2.close()
    time.sleep(0.5)


def test_magic_shield_spell(host):
    print("\n--- [TEST 5] Magic Shield Spell (utamo vita: Damage absorbed into Mana) ---")
    s1 = connect_client(host, 1234, "1234", "Test", 0x10000001)

    clear_test_slots(s1)
    drain_session(s1, 0.2)

    print("  5.1 Setting level 15, HP 150, Mana 200...")
    send_words(s1, "/level 15")
    send_words(s1, "/hp 150")
    send_words(s1, "/mana 200")
    drain_session(s1, 0.3)

    initial_hp = s1.stats.get("health", 150)
    initial_mana = s1.stats.get("mana", 200)
    print(f"      Initial HP: {initial_hp}, Initial Mana: {initial_mana}")

    print("  5.2 S1 casts 'utamo vita' (50 mana)...")
    send_words(s1, "utamo vita")
    drain_session(s1, 0.4)

    print(f"      S1 status icons: 0x{s1.icons:04X} (expected ICON_MANASHIELD 0x{ICON_MANASHIELD:04X})")
    require((s1.icons & ICON_MANASHIELD) != 0, f"Expected ICON_MANASHIELD bit in 0x{s1.icons:04X}")
    print("      OK: 'utamo vita' activated ICON_MANASHIELD!")

    mana_after_cast = s1.stats.get("mana")
    print(f"      Mana after spell cast: {mana_after_cast} (expected {initial_mana - 50})")
    require(mana_after_cast == initial_mana - 50, f"Expected mana {initial_mana - 50}, got {mana_after_cast}")

    print("  5.3 S1 takes 40 damage (!hurt 40) under Magic Shield...")
    send_words(s1, "!hurt 40")
    drain_session(s1, 0.4)

    hp_after_hurt = s1.stats.get("health")
    mana_after_hurt = s1.stats.get("mana")
    print(f"      HP: {initial_hp} -> {hp_after_hurt} (expected unchanged {initial_hp})")
    print(f"      Mana: {mana_after_cast} -> {mana_after_hurt} (expected {mana_after_cast - 40})")

    require(hp_after_hurt == initial_hp, f"Expected HP untouched ({initial_hp}), got {hp_after_hurt}")
    require(mana_after_hurt == mana_after_cast - 40, f"Expected Mana reduced by 40, got {mana_after_hurt}")
    print("      OK: Magic Shield absorbed 100% of damage using Mana!")

    s1.close()
    time.sleep(0.5)


def main():
    print("==================================================")
    print("   STATUS CONDITIONS VERIFICATION TEST SUITE      ")
    print("==================================================")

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
        test_invisibility_spell(HOST)
        test_paralyze_rune_and_cure(HOST)
        test_haste_and_paralyze_interaction(HOST)
        test_drunkenness_and_dwarven_ring(HOST)
        test_magic_shield_spell(HOST)
        print("\n==================================================")
        print("   ALL STATUS CONDITION TESTS PASSED (100%)       ")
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
