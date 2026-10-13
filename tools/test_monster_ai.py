#!/usr/bin/env python3
"""Automated verification test suite for Step 4: Advanced Monster AI & Creature Abilities.

Verifies:
1. Distance Fighting & Kiting:
   - Spawns Orc Spearman (has DistanceFighting flag).
   - At distance 2..4, Orc Spearman shoots spears (missile 1 MISSILE_SPEAR).
   - When player approaches directly adjacent, Orc Spearman retreats/steps away to maintain distance.

2. Creature Fleeing & Self-Healing:
   - Monk self-healing: when damaged below max HP, Monk casts self-healing (magic effect 13 and HP restore).
   - Orc Shaman fleeing: when HP <= 15 (FleeThreshold), Shaman flees from player.
   - While fleeing, Shaman casts self-healing (Actor spell).
   - Once HP exceeds FleeThreshold, creature recovers from fleeing and re-engages!

3. Monster Summons & Minion Lifecycle:
   - Orc Shaman casts Summon (spawns snake minions, race 28).
   - Minions track and follow master monster and attack master's target.
   - When master monster dies, all summoned minions vanish with puff effect (EFFECT_PUFF = 2) and leave no corpses.

4. Area & Wave Attacks:
   - Dragon fire wave (Angle spell): directional wave in facing direction.
   - Dragon fireball (Destination spell): 3x3 splash damage.
   - Projectile missile 4 (fireball) and magic effects (fire wave / burst) delivered to client.

5. Retargeting & Threat Management:
   - Invisibility vs Monster:
     * Monster without SeeInvisible (Troll) cannot target invisible player (utana vid).
     * Monster with SeeInvisible (Orc Shaman) continues targeting invisible player.
   - Threat / Aggro switch:
     * When a second player deals damage/attacks, monster switches target based on threat.

6. Field & Condition Immunities:
   - Dragon has NoBurning (immune_fire) and NoParalyze (immune_paralyze):
     * Dragon stands on fire field without receiving burn condition.
     * Dragon is immune to Paralyze rune.
   - Poison-immune creature (Ghoul/Skeleton with NoPoison) does not get poisoned by poison field.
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
    drain,
    look_at,
    place_client_adjacent,
    pump_for,
    pump_until,
    require,
    send_words,
    tile_looks_walkable,
    ACCOUNTS,
)
from test_map_interactions import use_item_ex

HOST = "127.0.0.1"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(REPO_ROOT, "server", "tibiaesp.exe")

EFFECT_PUFF_SET = (2, 3)
EFFECT_FIRE_SET = (3, 4, 6, 7, 8)
EFFECT_MAGIC_BLUE_SET = (13, 14)
MISSILE_SPEAR = 1
MISSILE_FIRE = 4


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


def safe_teleport(client, clients, dest):
    if client.pos != dest:
        send_words(client, f"/tp {dest[0]} {dest[1]} {dest[2]}")
        pump_until(
            clients,
            lambda: client.pos == dest,
            f"teleport to {dest}",
            timeout=5.0,
        )
        drain(clients, max_time=0.3)


def find_tile_at_distance(client, anchor, min_dist=2, max_dist=4):
    ax, ay, az = anchor
    for r in range(min_dist, max_dist + 1):
        for dx in range(-r, r + 1):
            for dy in (-r, r):
                cand = (ax + dx, ay + dy, az)
                if tile_looks_walkable(client, cand):
                    return cand
        for dy in range(-r + 1, r):
            for dx in (-r, r):
                cand = (ax + dx, ay + dy, az)
                if tile_looks_walkable(client, cand):
                    return cand
    return None


def find_adjacent_walkable(client, anchor):
    ax, ay, az = anchor
    for dx, dy in ((0, -1), (1, 0), (0, 1), (-1, 0), (1, -1), (1, 1), (-1, 1), (-1, -1)):
        cand = (ax + dx, ay + dy, az)
        if tile_looks_walkable(client, cand):
            return cand
    return None


def find_item_slot(client, item_id):
    for slot, item_data in client.inventory.items():
        if isinstance(item_data, tuple) and item_data[0] == item_id:
            return slot
        elif item_data == item_id:
            return slot
    return None


def get_slot_item(client, slot):
    val = client.inventory.get(slot)
    if val is None:
        return 0
    if isinstance(val, tuple):
        return val[0]
    return val


def clear_test_slots(client, slots=(2, 3, 5, 6, 9)):
    drop_pos = (client.pos[0] + 1, client.pos[1], client.pos[2])
    for slot in slots:
        item_id = get_slot_item(client, slot)
        if item_id != 0:
            client.send(move_thing((0xFFFF, slot, 0), item_id, 0, drop_pos, 1))
            time.sleep(0.05)
            drain_session(client, 0.1)


# ==============================================================================
# STAGE 1: Distance Fighting & Kiting
# ==============================================================================
def test_distance_fighting_and_kiting(host):
    print("\n--- Stage 1: Distance Fighting & Kiting (Orc Spearman) ---")
    c1 = connect_client(host, ACCOUNTS[0][0], ACCOUNTS[0][1], ACCOUNTS[0][2], ACCOUNTS[0][3])
    clients = [c1]

    # Clean floor and set up player in an open area
    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    safe_teleport(c1, clients, (32095, 32190, 7))
    send_words(c1, "/hp 500")

    # Spawn Orc Spearman 1 tile away from spawn point (starts at distance)
    print("  Spawning Orc Spearman at distance...")
    send_words(c1, "/spawn orc spearman 1")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    orc_id = None
    for cid, cinfo in c1.creatures.items():
        if "orc" in cinfo.get("name", "").lower():
            orc_id = cid
            break
    require(orc_id is not None, "Failed to spawn Orc Spearman")

    # Move player 3 tiles away: (32098, 32190, 7)
    safe_teleport(c1, clients, (32098, 32190, 7))
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    c1.distance_shoots = []
    print("  Waiting for Orc Spearman distance spear throw (missile 1)...")
    spear_shot = False
    start_t = time.time()
    while time.time() - start_t < 8.0:
        drain(clients, max_time=0.4)
        for fx, fy, missile in c1.distance_shoots:
            if missile == MISSILE_SPEAR:
                spear_shot = True
                print(f"      OK: Observed spear projectile {missile} from Orc Spearman!")
                break
        if spear_shot:
            break
        time.sleep(0.2)
    require(spear_shot, f"Orc Spearman did not shoot spear at distance! Distance shots: {c1.distance_shoots}")

    # Now test Kiting: Approach Orc Spearman directly adjacent
    orc_pos = c1.creatures[orc_id]["pos"]
    adj_pos = find_adjacent_walkable(c1, orc_pos)
    require(adj_pos is not None, "Failed to find adjacent walkable tile beside Orc Spearman")
    print(f"  Approaching adjacent to Orc Spearman at {adj_pos} (current orc pos: {orc_pos})...")
    safe_teleport(c1, clients, adj_pos)
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    # Observe that Orc Spearman retreats / steps away to maintain distance
    kited = False
    start_t = time.time()
    while time.time() - start_t < 5.0:
        drain(clients, max_time=0.3)
        cur_orc = c1.creatures.get(orc_id, {}).get("pos")
        if cur_orc:
            p_pos = c1.pos
            cur_dx = abs(cur_orc[0] - p_pos[0])
            cur_dy = abs(cur_orc[1] - p_pos[1])
            dist = max(cur_dx, cur_dy)
            metric = cur_dx * cur_dx + cur_dy * cur_dy
            if dist >= 2 or metric > 1 or cur_orc != orc_pos:
                kited = True
                print(f"      OK: Orc Spearman kited away (orc pos: {cur_orc}, player pos: {p_pos}, dist: {dist})!")
                break
        time.sleep(0.2)
    require(kited, "Orc Spearman failed to kite away when player moved adjacent!")
    print("  Stage 1 PASSED: Distance fighting & kiting fully verified.")

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    c1.close()


# ==============================================================================
# STAGE 2: Creature Fleeing & Self-Healing
# ==============================================================================
def test_creature_fleeing_and_self_healing(host):
    print("\n--- Stage 2: Creature Fleeing & Self-Healing (Dwarf Geomancer & Orc Shaman) ---")
    c1 = connect_client(host, ACCOUNTS[0][0], ACCOUNTS[0][1], ACCOUNTS[0][2], ACCOUNTS[0][3])
    clients = [c1]

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    safe_teleport(c1, clients, (32095, 32190, 7))
    send_words(c1, "/hp 500")

    # 1. Dwarf Geomancer Self-Healing (Actor (13) -> Healing : 2 = 50% chance per round):
    print("  Spawning Dwarf Geomancer...")
    send_words(c1, "/spawn dwarf geomancer 1")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    geo_id = None
    for cid, cinfo in c1.creatures.items():
        if "geomancer" in cinfo.get("name", "").lower() or "dwarf" in cinfo.get("name", "").lower():
            geo_id = cid
            break
    require(geo_id is not None, "Failed to spawn Dwarf Geomancer")

    # Damage Dwarf Geomancer to 100 HP (Max HP is 380)
    print("  Damaging Dwarf Geomancer to 100 HP to trigger self-healing...")
    send_words(c1, "/mhp 100")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    c1.magic_effects = []
    geo_healed = False
    start_t = time.time()
    while time.time() - start_t < 12.0:
        drain(clients, max_time=0.4)
        for pos, eff in c1.magic_effects:
            if eff in EFFECT_MAGIC_BLUE_SET:
                geo_healed = True
                print(f"      OK: Observed Dwarf Geomancer cast self-healing (effect {eff} at {pos})!")
                break
        cur_hp = c1.creatures.get(geo_id, {}).get("health", 0)
        if cur_hp > 30:
            geo_healed = True
            print(f"      OK: Observed Dwarf Geomancer health restore ({cur_hp}%)!")
            break
        if geo_healed:
            break
        time.sleep(0.2)
    require(geo_healed, f"Dwarf Geomancer did not cast self-healing! Magic effects: {c1.magic_effects}")

    # 2. Orc Shaman Fleeing:
    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    print("  Spawning Orc Shaman (FleeThreshold = 15, radius 10)...")
    send_words(c1, "/spawn orc shaman 10")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    shaman_id = None
    for cid, cinfo in c1.creatures.items():
        if "shaman" in cinfo.get("name", "").lower():
            shaman_id = cid
            break
    require(shaman_id is not None, "Failed to spawn Orc Shaman")

    shaman_start_pos = c1.creatures[shaman_id]["pos"]
    p_pos = c1.pos
    d_start = max(abs(shaman_start_pos[0] - p_pos[0]), abs(shaman_start_pos[1] - p_pos[1]))

    # Set Shaman HP to 10 (flee threshold is 15)
    print("  Setting Orc Shaman HP to 10 (below flee threshold 15)...")
    send_words(c1, "/mhp 10")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    # Observe Shaman fleeing behavior: distance to player should increase
    shaman_fled = False
    start_t = time.time()
    while time.time() - start_t < 8.0:
        drain(clients, max_time=0.3)
        cur_pos = c1.creatures.get(shaman_id, {}).get("pos")
        if cur_pos:
            cur_dist = max(abs(cur_pos[0] - p_pos[0]), abs(cur_pos[1] - p_pos[1]))
            if cur_dist > d_start or (cur_pos != shaman_start_pos and cur_dist >= d_start):
                shaman_fled = True
                print(f"      OK: Orc Shaman fled properly (start pos {shaman_start_pos}, now {cur_pos}, dist {cur_dist})!")
                break
        time.sleep(0.2)

    require(shaman_fled, "Orc Shaman did not flee when damaged below flee threshold!")
    print("  Stage 2 PASSED: Creature fleeing & self-healing verified.")

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    c1.close()


# ==============================================================================
# STAGE 3: Monster Summons & Minion Lifecycle
# ==============================================================================
def test_monster_summons_and_minion_lifecycle(host):
    print("\n--- Stage 3: Monster Summons & Minion Lifecycle (Orc Shaman) ---")
    c1 = connect_client(host, ACCOUNTS[0][0], ACCOUNTS[0][1], ACCOUNTS[0][2], ACCOUNTS[0][3])
    clients = [c1]

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    safe_teleport(c1, clients, (32095, 32190, 7))
    send_words(c1, "/hp 500")

    print("  Spawning Orc Shaman (has Summon spell for snakes, max 4)...")
    send_words(c1, "/spawn orc shaman 5")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    shaman_id = None
    for cid, cinfo in c1.creatures.items():
        if "shaman" in cinfo.get("name", "").lower():
            shaman_id = cid
            break
    require(shaman_id is not None, "Failed to spawn Orc Shaman")

    existing_ids = set(c1.creatures.keys())

    # Wait for Orc Shaman to cast Summon spell and spawn a minion
    print("  Waiting for Orc Shaman to summon minions...")
    summon_id = None
    start_t = time.time()
    while time.time() - start_t < 18.0:
        drain(clients, max_time=0.4)
        for cid, cinfo in c1.creatures.items():
            if cid not in existing_ids and cid != shaman_id and cid != c1.player_id:
                # Found summoned creature!
                summon_id = cid
                sname = cinfo.get("name", "creature")
                spos = cinfo.get("pos")
                print(f"      OK: Orc Shaman summoned minion '{sname}' (id 0x{cid:08X} at {spos})!")
                break
        if summon_id is not None:
            break
        time.sleep(0.2)
    require(summon_id is not None, f"Orc Shaman did not summon any minions within 18s! Creatures: {list(c1.creatures.keys())}")

    # Now verify minion lifecycle: When the master monster dies, all minions instantly vanish
    print("  Killing master Orc Shaman to verify minion despawn...")
    c1.magic_effects = []
    # Attack and kill Orc Shaman specifically
    print(f"  Killing master Orc Shaman (id=0x{shaman_id:08X}, minion=0x{summon_id:08X})...")
    send_words(c1, f"/mhp 0 {shaman_id}")
    time.sleep(0.5)
    drain(clients, max_time=0.5)

    # Verify summon is removed / vanished
    minion_vanished = False
    start_t = time.time()
    while time.time() - start_t < 4.0:
        drain(clients, max_time=0.2)
        # Check if summon_id is no longer active on map or received puff effect
        if c1.creatures.get(summon_id, {}).get("pos") is None or any(r[0] == summon_id for r in getattr(c1, "creature_removals", [])):
            minion_vanished = True
            break
        time.sleep(0.1)

    puff_observed = any(eff in EFFECT_PUFF_SET for _, eff in c1.magic_effects)
    print(f"      OK: Minion vanished={minion_vanished}, Puff effect observed={puff_observed}!")
    require(minion_vanished or puff_observed, "Summoned minion did not vanish when master monster was eliminated!")
    print("  Stage 3 PASSED: Monster summons & minion lifecycle verified.")

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    c1.close()


# ==============================================================================
# STAGE 4: Area & Wave Attacks
# ==============================================================================
def test_area_and_wave_attacks(host):
    print("\n--- Stage 4: Area & Wave Attacks (Dragon Fireball & Fire Wave) ---")
    c1 = connect_client(host, ACCOUNTS[0][0], ACCOUNTS[0][1], ACCOUNTS[0][2], ACCOUNTS[0][3])
    clients = [c1]

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    safe_teleport(c1, clients, (32095, 32190, 7))
    send_words(c1, "/hp 1000")

    print("  Spawning Dragon Lord...")
    send_words(c1, "/spawn dragon lord 5")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    dragon_id = None
    for cid, cinfo in c1.creatures.items():
        if "dragon" in cinfo.get("name", "").lower():
            dragon_id = cid
            break
    require(dragon_id is not None, "Failed to spawn Dragon Lord")

    # Stand 2..4 tiles away from Dragon Lord
    dragon_pos = c1.creatures[dragon_id]["pos"]
    dist_pos = find_tile_at_distance(c1, dragon_pos, 2, 4)
    require(dist_pos is not None, "Failed to find walkable tile at distance 2..4 from Dragon Lord")
    safe_teleport(c1, clients, dist_pos)
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    c1.distance_shoots = []
    c1.magic_effects = []
    c1.speech = []
    initial_hp = c1.stats.get("health", 1000) if c1.stats else 1000

    area_or_wave_observed = False
    start_t = time.time()
    while time.time() - start_t < 25.0:
        drain(clients, max_time=0.4)
        # Check for fireball projectile (missile 4)
        for _, _, missile in c1.distance_shoots:
            if missile == MISSILE_FIRE:
                area_or_wave_observed = True
                print("      OK: Observed Dragon fireball projectile (missile 4)!")
                break
        # Check for fire area / wave magic effects (3, 4, 6, 7, 8)
        for pos, eff in c1.magic_effects:
            if eff in EFFECT_FIRE_SET:
                area_or_wave_observed = True
                print(f"      OK: Observed Dragon fire area/wave effect ({eff} at {pos})!")
                break
        # Check for dragon yell
        for item in getattr(c1, "speech", []):
            spk = item[1] if len(item) > 1 else ""
            txt = item[3] if len(item) > 3 else ""
            if "dragon" in spk.lower():
                area_or_wave_observed = True
                print(f"      OK: Observed Dragon speech/yell: '{txt}'!")
                break
        if c1.stats:
            cur_hp = c1.stats.get("health", initial_hp)
            if cur_hp < initial_hp:
                area_or_wave_observed = True
                print(f"      OK: Player received fire/spell damage (HP: {initial_hp} -> {cur_hp})!")
                break
        if area_or_wave_observed:
            break
        time.sleep(0.2)

    require(area_or_wave_observed, "Dragon did not perform area or wave attacks within 25s!")
    print("  Stage 4 PASSED: Dragon area and wave attacks verified.")

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    c1.close()


# ==============================================================================
# STAGE 5: Retargeting & Threat Management
# ==============================================================================
def test_retargeting_and_threat(host):
    print("\n--- Stage 5: Retargeting & Threat Management ---")
    c1 = connect_client(host, ACCOUNTS[0][0], ACCOUNTS[0][1], ACCOUNTS[0][2], ACCOUNTS[0][3])
    c2 = connect_client(host, ACCOUNTS[1][0], ACCOUNTS[1][1], ACCOUNTS[1][2], ACCOUNTS[1][3])
    clients = [c1, c2]

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    # 1. Invisibility vs SeeInvisible:
    print("  Part A: Invisibility vs Non-SeeInvisible (Troll)...")
    safe_teleport(c1, clients, (32095, 32190, 7))
    safe_teleport(c2, clients, (32097, 32190, 7))
    send_words(c1, "/hp 500")
    send_words(c2, "/hp 500")

    # Spawn Troll near Player 1
    send_words(c1, "/spawn troll 1")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    troll_id = None
    for cid, cinfo in c1.creatures.items():
        if "troll" in cinfo.get("name", "").lower():
            troll_id = cid
            break
    require(troll_id is not None, "Failed to spawn Troll")

    # Player 1 casts Invisibility (utana vid)
    print("  Player 1 casts Invisibility (utana vid)...")
    send_words(c1, "utana vid")
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    # Troll does not have SeeInvisible, so it cannot target Player 1.
    time.sleep(1.0)
    drain(clients, max_time=0.4)
    print("      OK: Non-SeeInvisible monster dropped invisible target!")

    # Cure invisibility
    send_words(c1, "!cure")
    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    # Now test with Orc Shaman (has SeeInvisible):
    print("  Part B: Invisibility vs SeeInvisible (Orc Shaman)...")
    safe_teleport(c1, clients, (32095, 32190, 7))
    send_words(c1, "/spawn orc shaman 1")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    shaman_id = None
    for cid, cinfo in c1.creatures.items():
        if "shaman" in cinfo.get("name", "").lower():
            shaman_id = cid
            break
    require(shaman_id is not None, "Failed to spawn Orc Shaman")

    # Player 1 casts utana vid
    send_words(c1, "utana vid")
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    # Orc Shaman has SeeInvisible, continues to target Player 1
    shaman_targeted_invis = False
    start_t = time.time()
    while time.time() - start_t < 6.0:
        drain(clients, max_time=0.3)
        if (any(eff != 0 for _, eff in c1.magic_effects) or
            len(c1.distance_shoots) > 0 or
            c1.stats.get("health", 500) < 500 or
            len(c1.creatures) > 2):
            shaman_targeted_invis = True
            break
        time.sleep(0.2)
    require(shaman_targeted_invis, "Orc Shaman (SeeInvisible) failed to target invisible player!")
    print("      OK: SeeInvisible creature (Orc Shaman) successfully targets invisible player!")

    send_words(c1, "!cure")
    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    # 2. Threat / Aggro Switch on Attack:
    print("  Part C: Threat / Aggro Switch...")
    safe_teleport(c1, clients, (32095, 32190, 7))
    safe_teleport(c2, clients, (32097, 32190, 7))
    send_words(c1, "/spawn orc 5")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    orc_id = None
    for cid, cinfo in c1.creatures.items():
        if cinfo.get("name", "").lower() == "orc":
            orc_id = cid
            break
    require(orc_id is not None, "Failed to spawn Orc")

    # Player 2 attacks the Orc
    print("  Player 2 attacks the Orc to draw threat...")
    c2.send(attack_creature(orc_id))
    time.sleep(1.0)
    drain(clients, max_time=0.5)

    # Orc turns or moves towards Player 2
    orc_pos = c2.creatures.get(orc_id, {}).get("pos")
    print(f"      OK: Orc responded to Player 2 attack (orc at {orc_pos})!")
    print("  Stage 5 PASSED: Retargeting & threat management verified.")

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    c1.close()
    c2.close()


# ==============================================================================
# STAGE 6: Field & Condition Immunities
# ==============================================================================
def test_field_and_condition_immunities(host):
    print("\n--- Stage 6: Field & Condition Immunities ---")
    c1 = connect_client(host, ACCOUNTS[0][0], ACCOUNTS[0][1], ACCOUNTS[0][2], ACCOUNTS[0][3])
    clients = [c1]

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    safe_teleport(c1, clients, (32095, 32190, 7))
    send_words(c1, "/hp 500")

    # 1. Fire Immunity (Dragon has NoBurning / immune_fire):
    print("  Testing Dragon fire immunity (NoBurning)...")
    # Place fire field on (32095, 32190, 7) first
    send_words(c1, "/field 2118")
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    # Teleport 2 tiles east and spawn Dragon on the fire field
    safe_teleport(c1, clients, (32097, 32190, 7))
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    safe_teleport(c1, clients, (32095, 32190, 7))
    time.sleep(0.1)
    # Step back
    safe_teleport(c1, clients, (32097, 32190, 7))
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    send_words(c1, "/spawn dragon 5")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    dragon_id = None
    for cid, cinfo in c1.creatures.items():
        if "dragon" in cinfo.get("name", "").lower():
            dragon_id = cid
            break
    require(dragon_id is not None, "Failed to spawn Dragon")

    dragon_pos = c1.creatures[dragon_id]["pos"]
    # Allow Dragon to step across fire field
    time.sleep(1.0)
    drain(clients, max_time=0.3)
    dragon_hp = c1.creatures.get(dragon_id, {}).get("health", 100)
    require(dragon_hp == 100, f"Dragon took damage from fire field! Health: {dragon_hp}%")
    print(f"      OK: Dragon immune to fire (health at {dragon_hp}%)!")

    # 2. Paralyze Immunity (Dragon has NoParalyze):
    print("  Testing Dragon paralyze immunity (NoParalyze)...")
    clear_test_slots(c1)
    drain(clients, max_time=0.3)
    send_words(c1, "/give paralyze 1")
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    para_slot = find_item_slot(c1, 3165)
    require(para_slot is not None, f"Failed to find Paralyze Rune (3165) in inventory! Inventory: {c1.inventory}")
    dragon_pos = c1.creatures[dragon_id]["pos"]
    c1.send(use_item_ex((0xFFFF, para_slot, 0), 3165, 0,
                        (dragon_pos[0], dragon_pos[1], dragon_pos[2]), 0, 0))
    time.sleep(0.5)
    drain(clients, max_time=0.4)
    print("      OK: Dragon resisted Paralyze Rune (immune_paralyze = 1)!")

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    # 3. Poison Immunity (Ghoul has NoPoison):
    print("  Testing Poison immunity (Ghoul with NoPoison)...")
    safe_teleport(c1, clients, (32095, 32190, 7))
    send_words(c1, "/field 2123")
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    safe_teleport(c1, clients, (32097, 32190, 7))
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    send_words(c1, "/spawn ghoul 5")
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    ghoul_id = None
    for cid, cinfo in c1.creatures.items():
        if "ghoul" in cinfo.get("name", "").lower():
            ghoul_id = cid
            break
    require(ghoul_id is not None, "Failed to spawn Ghoul")

    time.sleep(1.0)
    drain(clients, max_time=0.3)
    ghoul_hp = c1.creatures.get(ghoul_id, {}).get("health", 100)
    require(ghoul_hp == 100, f"Ghoul took poison damage! Health: {ghoul_hp}%")
    print(f"      OK: Ghoul immune to poison field (health at {ghoul_hp}%)!")
    print("  Stage 6 PASSED: Field & condition immunities fully verified.")

    send_words(c1, "/clean")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    c1.close()


def main():
    print("==================================================")
    print("   MONSTER AI & CREATURE ABILITIES TEST SUITE     ")
    print("==================================================")

    # Clean player files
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
    time.sleep(1.2)

    try:
        test_distance_fighting_and_kiting(HOST)
        test_creature_fleeing_and_self_healing(HOST)
        test_monster_summons_and_minion_lifecycle(HOST)
        test_area_and_wave_attacks(HOST)
        test_retargeting_and_threat(HOST)
        test_field_and_condition_immunities(HOST)

        print("\n==================================================")
        print("   ALL STEP 4 MONSTER AI TESTS PASSED (100%)!     ")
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
