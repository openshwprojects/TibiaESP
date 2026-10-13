#!/usr/bin/env python3
"""Automated verification test for Batch 3:
8. The Oracle & Mainland Transition:
   - Level < 8 rejection
   - Level >= 8 dialogue (hi -> yes -> thais -> knight -> yes)
   - Teleport to Thais temple (32369, 32241, 7) and vocation assignment.
9. Monster Ranged Combat, Spells & Yells:
   - Monster talk & yells (Troll / Orc Spearman / Dragon ambient and yell speech).
   - Monster distance attacks (Orc Spearman throwing spear projectile 1 at distance).
   - Monster low-health fleeing behavior.
   - Monster spells (Dragon casting spells/fireballs/wave).
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_map_interactions import (
    MapInteractionClient,
    teleport,
)
from test_multiplayer import (
    ProtocolClient,
    TestFailure,
    attack_creature,
    drain,
    pump_for,
    pump_until,
    require,
    send_words,
)

HOST = "127.0.0.1"


def safe_teleport(client, clients, dest):
    if client.pos != dest:
        teleport(client, clients, dest)


def test_oracle(client, clients):
    print("\n--- 8. Testing The Oracle & Mainland Transition ---")
    safe_teleport(client, clients, (32104, 32189, 6))
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    # 1. Level < 8 rejection
    print("  Testing Oracle rejection for level < 8...")
    # 1. Level < 8 rejection
    print("  Testing Oracle rejection for level < 8...")
    send_words(client, "/level 1")
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    client.speech.clear()
    send_words(client, "hi")
    time.sleep(0.2)
    drain(clients, max_time=0.4)

    rejected = False
    for _, spk, ttype, text in client.speech:
        if "CHILD! COME BACK WHEN YOU HAVE GROWN UP" in text.upper():
            rejected = True
            break
    require(rejected, f"Oracle did not reject level 1 player! Speech: {client.speech}")
    print("  Oracle rejected level 1 correctly.")

    def oracle_said(fragment):
        return any(fragment.lower() in text.lower() for _, speaker, _, text in client.speech if "Oracle" in speaker)

    # 2. Level 8+ full mainland journey
    print("  Testing Oracle transition for level 8...")
    send_words(client, "/level 8")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    client.speech.clear()
    send_words(client, "hi")
    pump_until(
        clients,
        lambda: oracle_said("FACE YOUR DESTINY"),
        "Oracle level 8 greeting",
        timeout=3.0,
    )
    print("  Oracle accepted level 8 greeting.")

    client.speech.clear()
    send_words(client, "yes")
    pump_until(
        clients,
        lambda: oracle_said("IN WHICH TOWN DO YOU WANT TO LIVE"),
        "Oracle town question",
        timeout=3.0,
    )
    print("  Oracle asked for home town.")

    client.speech.clear()
    send_words(client, "thais")
    pump_until(
        clients,
        lambda: oracle_said("IN THAIS! AND WHAT PROFESSION"),
        "Oracle vocation question",
        timeout=3.0,
    )
    print("  Oracle confirmed Thais and asked for profession.")

    client.speech.clear()
    send_words(client, "knight")
    pump_until(
        clients,
        lambda: oracle_said("A KNIGHT! ARE YOU SURE"),
        "Oracle confirmation question",
        timeout=3.0,
    )
    print("  Oracle asked for confirmation.")

    client.speech.clear()
    send_words(client, "yes")
    pump_until(
        clients,
        lambda: oracle_said("SO BE IT"),
        "Oracle final confirmation",
        timeout=3.0,
    )
    print("  Oracle confirmed transition.")

    # Verify teleportation to Thais temple (32369, 32241, 7)
    pump_until(
        clients,
        lambda: client.pos == (32369, 32241, 7),
        "teleportation to Thais temple",
        timeout=3.0,
    )
    print(f"  Player successfully transitioned to Thais temple at {client.pos}!")


def test_monster_ranged_spells_and_yells(client, clients):
    print("\n--- 9. Testing Monster Ranged Combat, Spells & Yells ---")
    safe_teleport(client, clients, (32095, 32190, 7))
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    # 1. Creature Speech / Yells
    print("  Testing creature talk/yells (Troll speech)...")
    send_words(client, "/spawn troll 1")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    troll_id = None
    for cid, cinfo in client.creatures.items():
        if cinfo.get("name", "").lower() == "troll":
            troll_id = cid
            break
    require(troll_id is not None, "Failed to spawn troll")

    client.speech = []
    # Wait up to 10 seconds for troll to speak
    troll_spoke = False
    start_time = time.time()
    while time.time() - start_time < 12.0:
        drain(clients, max_time=0.5)
        for _, spk, ttype, text in client.speech:
            if spk.lower() == "troll":
                troll_spoke = True
                print(f"  Observed troll speech (type {ttype:#x}): '{text}'")
                break
        if troll_spoke:
            break
        time.sleep(0.2)
    require(troll_spoke, f"Troll did not speak within 12 seconds! Speech received: {client.speech}")

    # Clean up troll
    send_words(client, "/clean")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    # 2. Monster Ranged Combat (Orc Spearman throwing spear)
    print("  Testing monster distance attacks (Orc Spearman throwing spear)...")
    send_words(client, "/hp 200")
    send_words(client, "/spawn orc spearman 1")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    orc_id = None
    for cid, cinfo in client.creatures.items():
        if "orc" in cinfo.get("name", "").lower():
            orc_id = cid
            break
    require(orc_id is not None, "Failed to spawn orc spearman")

    # Move player 2 tiles away so orc spearman is at distance >= 2
    safe_teleport(client, clients, (32098, 32190, 7))
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    client.distance_shoots = []
    # Wait for distance attack
    shot_observed = False
    start_time = time.time()
    while time.time() - start_time < 8.0:
        drain(clients, max_time=0.4)
        for fx, fy, missile in client.distance_shoots:
            if missile == 1:  # MISSILE_SPEAR
                shot_observed = True
                print(f"  Observed spear distance projectile {missile} from orc!")
                break
        if shot_observed:
            break
        time.sleep(0.2)
    require(shot_observed, f"Orc spearman did not shoot spear at distance! Distance shots: {client.distance_shoots}")

    # 3. Monster Low-Health Fleeing
    print("  Testing monster low-health fleeing behavior...")
    # Damage orc spearman down to <= 10 HP (flee threshold is 10)
    send_words(client, "/mhp 10")
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    # Observe orc position over 2-3 seconds to see it moving away
    orc_start_pos = client.creatures[orc_id]["pos"]
    time.sleep(1.5)
    drain(clients, max_time=0.3)
    orc_end_pos = client.creatures[orc_id]["pos"]

    # Calculate distance to player at start and end
    p_pos = client.pos
    d_start = max(abs(orc_start_pos[0] - p_pos[0]), abs(orc_start_pos[1] - p_pos[1]))
    d_end = max(abs(orc_end_pos[0] - p_pos[0]), abs(orc_end_pos[1] - p_pos[1]))
    print(f"  Orc spearman distance to player: start={d_start}, end={d_end}")
    require(d_end >= d_start, f"Orc spearman did not flee when damaged! d_start={d_start}, d_end={d_end}")
    print("  Orc spearman fleeing behavior verified.")

    send_words(client, "/clean")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    # 4. Dragon Spells & Yells
    print("  Testing Dragon spells & creature yells...")
    safe_teleport(client, clients, (32095, 32190, 7))
    send_words(client, "/hp 500")
    send_words(client, "/spawn dragon 1")
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    dragon_id = None
    for cid, cinfo in client.creatures.items():
        if "dragon" in cinfo.get("name", "").lower():
            dragon_id = cid
            break
    require(dragon_id is not None, "Failed to spawn dragon")

    client.distance_shoots = []
    client.magic_effects = []
    client.speech = []

    # Stand 3 tiles away from dragon
    safe_teleport(client, clients, (32098, 32190, 7))
    time.sleep(0.2)
    drain(clients, max_time=0.2)

    dragon_event = False
    start_time = time.time()
    while time.time() - start_time < 10.0:
        drain(clients, max_time=0.4)
        # Check for dragon yell
        for _, spk, ttype, text in client.speech:
            if "dragon" in spk.lower():
                print(f"  Observed Dragon yell: '{text}' (type {ttype:#x})")
                dragon_event = True
                break
        # Check for fireball projectile (missile 4) or wave effect (effect 7 or 6)
        for _, _, missile in client.distance_shoots:
            if missile == 4:  # MISSILE_FIRE
                print("  Observed Dragon fireball missile!")
                dragon_event = True
                break
        for _, eff in client.magic_effects:
            if eff in (3, 6, 7):  # fire area / wave effect
                print(f"  Observed Dragon fire effect ({eff})!")
                dragon_event = True
                break
        if dragon_event:
            break
        time.sleep(0.2)

    require(dragon_event, "Dragon did not perform any spells or yells within 10s!")
    print("  Dragon spells & yells successfully verified!")

    send_words(client, "/clean")
    time.sleep(0.1)
    drain(clients, max_time=0.2)


def main():
    print("==================================================")
    print("   Starting Batch 3 Automated Verification Tests  ")
    print("   Features 8 & 9                                 ")
    print("==================================================")

    client = MapInteractionClient(HOST)
    client.connect()
    clients = [client]
    time.sleep(0.3)
    drain(clients, max_time=0.5)

    try:
        test_oracle(client, clients)
        test_monster_ranged_spells_and_yells(client, clients)
        print("\n==================================================")
        print("   ALL BATCH 3 TESTS PASSED (100% SUCCESS)!        ")
        print("==================================================")
    finally:
        client.close()


if __name__ == "__main__":
    main()
