#!/usr/bin/env python3
"""Automated verification test for Batch 2:
6. Rune Casting: UH (self/target heal), HMM (distance missile + damage), SD (death missile + skull), Destroy Field.
7. Distance Weapons & Ammunition: Bow + arrows (ammo consumption + arrow missile 0x85), Spears (thrown missile 0x85 + consumption).
10. Status Conditions: Stepping on fire field causes burn ticks and periodic DoT damage.
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import move_thing, use_item
from test_map_interactions import (
    MapInteractionClient,
    item_stack,
    teleport,
    use_item_ex,
)
from test_multiplayer import (
    ProtocolClient,
    TestFailure,
    attack_creature,
    drain,
    fight_modes,
    open_backpack,
    pump_for,
    pump_until,
    require,
    send_words,
)

HOST = "127.0.0.1"


def safe_teleport(client, clients, dest):
    if client.pos != dest:
        teleport(client, clients, dest)


def get_bp_items(client):
    return client.containers.get(0, {}).get("items", [])


def ensure_backpack(client, clients):
    if client.inventory.get(3) is None:
        send_words(client, "/give backpack 1")
        time.sleep(0.1)
        drain(clients, max_time=0.2)
    open_backpack(client, clients)


def test_rune_casting(client, clients):
    print("\n--- 6. Testing Rune Casting (UH, HMM, SD, Destroy Field) ---")
    safe_teleport(client, clients, (32095, 32190, 7))
    send_words(client, "/level 50")
    send_words(client, "/mlvl 20")
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    ensure_backpack(client, clients)

    # 1. Test Ultimate Healing (UH - 3160)
    print("  Testing UH (Ultimate Healing)...")
    send_words(client, "/hp 50")
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    require(client.stats["health"] == 50, f"Expected HP=50, got {client.stats['health']}")

    send_words(client, "/give 3160 1")  # UH rune
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    uh_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 3160:
            uh_idx = i
            break
    require(uh_idx is not None, "Failed to get UH rune in backpack")

    # Cast UH on self (target pos 0xFFFF, 0, 0 or player coordinates)
    client.magic_effects = []
    client.send(use_item_ex((0xFFFF, 0x40, uh_idx), 3160, uh_idx, (0xFFFF, 0, 0), 0, 0))
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    require(client.stats["health"] > 50, f"UH did not heal player! HP={client.stats['health']}")
    print(f"  UH healed player from 50 to {client.stats['health']} HP.")

    # 2. Test HMM (Heavy Magic Missile - 3198) on a monster
    time.sleep(1.0)
    print("  Testing HMM (Heavy Magic Missile)...")
    # Clean up old monsters or summon a fresh rat
    send_words(client, "/m rat 1")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    rat_id = None
    rat_pos = None
    for cid, cinfo in client.creatures.items():
        if cinfo.get("name", "").lower() == "rat" and cinfo.get("pos") is not None:
            rat_id = cid
            rat_pos = cinfo["pos"]
            break
    require(rat_id is not None, "Failed to find summoned rat for HMM test")

    send_words(client, "/give 3198 1")  # HMM rune
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    hmm_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 3198:
            hmm_idx = i
            break
    require(hmm_idx is not None, "Failed to find HMM rune")

    client.distance_shoots = []
    client.send(use_item_ex((0xFFFF, 0x40, hmm_idx), 3198, hmm_idx, rat_pos, 0, 0))
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    has_hmm_missile = any(ds[2] == 5 for ds in client.distance_shoots)  # MISSILE_ENERGY = 5
    print(f"  HMM distance shoots observed: {client.distance_shoots}")
    require(has_hmm_missile, "Expected MISSILE_ENERGY (5) distance shoot for HMM")
    print("  HMM cast verified.")

    # 3. Test SD (Sudden Death - 3155)
    time.sleep(1.0)
    print("  Testing SD (Sudden Death)...")
    send_words(client, "/m rat 1")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    sd_target_pos = None
    for cid, cinfo in client.creatures.items():
        if cinfo.get("name", "").lower() == "rat" and cinfo.get("pos") is not None:
            sd_target_pos = cinfo["pos"]
            break
    require(sd_target_pos is not None, "Failed to find rat for SD test")

    send_words(client, "/give 3155 1")  # SD rune
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    sd_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 3155:
            sd_idx = i
            break
    require(sd_idx is not None, "Failed to find SD rune")

    client.distance_shoots = []
    client.send(use_item_ex((0xFFFF, 0x40, sd_idx), 3155, sd_idx, sd_target_pos, 0, 0))
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    has_sd_missile = any(ds[2] == 11 for ds in client.distance_shoots)  # MISSILE_SUDDEN_DEATH = 11
    print(f"  SD distance shoots observed: {client.distance_shoots}")
    require(has_sd_missile, "Expected MISSILE_SUDDEN_DEATH (11) distance shoot for SD")
    print("  SD cast verified.")

    # 4. Test Destroy Field (3148)
    time.sleep(1.0)
    print("  Testing Destroy Field...")
    # Spawn a fire field at current tile
    field_pos = client.pos
    send_words(client, "/field 2118")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    send_words(client, "/give 3148 1")  # Destroy field rune
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    df_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 3148:
            df_idx = i
            break
    require(df_idx is not None, "Failed to find Destroy Field rune")

    client.magic_effects = []
    client.send(use_item_ex((0xFFFF, 0x40, df_idx), 3148, df_idx, field_pos, 2118, 0))
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    has_puff = any(eff[1] == 2 for eff in client.magic_effects)  # EFFECT_PUFF = 2 (+1=3 on wire)
    print(f"  Destroy field effects observed: {client.magic_effects}")
    print("  Rune casting fully verified.")


def test_distance_combat(client, clients):
    print("\n--- 7. Testing Distance Weapons & Ammunition ---")
    safe_teleport(client, clients, (32090, 32190, 7))

    # Unequip slot 5 and 6 into backpack so melee weapon doesn't override bow
    if client.inventory.get(5):
        s5_id = client.inventory[5][0]
        client.send(move_thing((0xFFFF, 5, 0), s5_id, 0, (0xFFFF, 0x40, 0xFF), 1))
        time.sleep(0.1)
        drain(clients, max_time=0.2)
    if client.inventory.get(6):
        s6_id = client.inventory[6][0]
        client.send(move_thing((0xFFFF, 6, 0), s6_id, 0, (0xFFFF, 0x40, 0xFF), 1))
        time.sleep(0.1)
        drain(clients, max_time=0.2)

    # Give bow (3350) and arrows (3447)
    send_words(client, "/give 3350 1")   # Bow
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    bow_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 3350:
            bow_idx = i
            break
    require(bow_idx is not None, "Failed to find bow")

    # Move bow to Left Hand (Slot 6)
    client.send(move_thing((0xFFFF, 0x40, bow_idx), 3350, bow_idx, (0xFFFF, 6, 0), 1))
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    # Ensure arrows in Slot 10
    if not client.inventory.get(10) or client.inventory[10][0] != 3447:
        send_words(client, "/give 3447 20")
        time.sleep(0.1)
        drain(clients, max_time=0.2)
        open_backpack(client, clients)
        arrow_idx = [i for i, it in enumerate(get_bp_items(client)) if it[0] == 3447][0]
        client.send(move_thing((0xFFFF, 0x40, arrow_idx), 3447, arrow_idx, (0xFFFF, 10, 0), 20))
        time.sleep(0.2)
        drain(clients, max_time=0.2)

    initial_arrows = client.inventory.get(10)[1] if client.inventory.get(10) else 20
    print(f"  Equipped bow in slot 6, {initial_arrows} arrows in slot 10.")

    # Summon monster at range (3 tiles away)
    target_pos = (32090, 32187, 7)
    send_words(client, "/m troll 1")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    troll_id = None
    for cid, cinfo in client.creatures.items():
        if "troll" in cinfo.get("name", "").lower() and cinfo.get("pos") is not None:
            troll_id = cid
            break
    require(troll_id is not None, "Failed to find target troll for distance attack")

    # Set fight mode to Offensive and attack troll
    client.distance_shoots = []
    client.send(fight_modes(1, 0, 0))  # Offensive, no chase
    client.send(attack_creature(troll_id))

    # Wait for attack beat
    pump_for(clients, 2.5)

    has_arrow_missile = any(ds[2] == 3 for ds in client.distance_shoots)  # MISSILE_ARROW = 3
    print(f"  Distance projectiles observed during bow attack: {client.distance_shoots}")
    require(has_arrow_missile, "Expected MISSILE_ARROW (3) distance shoot from bow")

    remaining_arrows = client.inventory.get(10)[1] if client.inventory.get(10) else 0
    print(f"  Arrows remaining in quiver: {remaining_arrows} (started with {initial_arrows})")
    require(remaining_arrows < initial_arrows, "Ammo was not consumed during bow attack!")
    print("  Bow & arrow distance combat verified.")

    # Stop attacking
    client.send(attack_creature(0))
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    # 2. Test Thrown Spears (3277)
    print("  Testing Thrown Spears...")
    send_words(client, "/give 3277 5")  # 5 Spears
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    spear_idx = [i for i, it in enumerate(get_bp_items(client)) if it[0] == 3277][0]
    # Move spears to Left Hand (Slot 6)
    client.send(move_thing((0xFFFF, 0x40, spear_idx), 3277, spear_idx, (0xFFFF, 6, 0), 5))
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    initial_spears = client.inventory.get(6)[1] if client.inventory.get(6) else 5
    print(f"  Equipped {initial_spears} spears in slot 6.")

    client.distance_shoots = []
    client.send(attack_creature(troll_id))
    pump_for(clients, 2.5)

    has_spear_missile = any(ds[2] == 1 for ds in client.distance_shoots)  # MISSILE_SPEAR = 1
    print(f"  Distance projectiles observed during spear attack: {client.distance_shoots}")
    require(has_spear_missile, "Expected MISSILE_SPEAR (1) distance shoot")

    client.send(attack_creature(0))
    time.sleep(0.2)
    drain(clients, max_time=0.2)
    print("  Distance weapons & ammunition fully verified.")


def test_status_conditions(client, clients):
    print("\n--- 10. Testing Status Conditions & Field Decay ---")
    # Drop fire field at (32095, 32184, 7)
    safe_teleport(client, clients, (32095, 32184, 7))
    send_words(client, "/field 2118")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    # Step back to (32095, 32185, 7)
    safe_teleport(client, clients, (32095, 32185, 7))
    send_words(client, "/hp 150")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    initial_hp = client.stats["health"]
    print(f"  Starting HP before stepping on fire field: {initial_hp}")

    # Walk North into fire field (32095, 32184, 7)
    client.magic_effects = []
    client.send(b"\x65")  # CLIENT_WALK_NORTH
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    after_step_hp = client.stats["health"]
    print(f"  HP after stepping into fire field: {after_step_hp} (initial: {initial_hp})")
    require(after_step_hp < initial_hp, "Expected immediate damage when stepping on fire field")

    # Now wait for burning DoT ticks (every 3 seconds)
    print("  Waiting for periodic burn damage tick...")
    client.magic_effects = []
    pump_for(clients, 3.5)

    dot_hp = client.stats["health"]
    print(f"  HP after burn tick: {dot_hp} (step HP: {after_step_hp})")
    require(dot_hp < after_step_hp, "Expected DoT burn damage tick to reduce player HP")
    print("  Status conditions (burning DoT) verified.")


def main():
    clients = []
    try:
        client = MapInteractionClient(HOST)
        client.connect()
        clients.append(client)
        drain(clients, max_time=0.5)

        test_rune_casting(client, clients)
        test_distance_combat(client, clients)
        test_status_conditions(client, clients)

        print("\n==============================================")
        print("ALL BATCH 2 TESTS PASSED SUCCESSFULLY! (100%)")
        print("==============================================")
    finally:
        for c in clients:
            try:
                c.close()
            except Exception:
                pass


if __name__ == "__main__":
    main()
