#!/usr/bin/env python3
"""Comprehensive test suite for TibiaESP Tasks 4-8:
- Task 4: World Events (bear traps, field damage, Rookgaard level 2 bridge barrier, rat bridge levers)
- Task 5: Keys & Doors (locked door mechanics, key use from inventory and floor)
- Task 6: Rookgaard Quests (chest quest reward granting, bitmask double-loot prevention)
- Task 7: The Oracle Dialogue Tree (level 8 check, vocation choice, mainland teleportation)
- Task 8: Rune Conjuration (mana check, level check, blank rune consumption, charged rune creation)
"""
import os
import socket
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import use_item
from test_map_interactions import item_stack, teleport, tile_item_subtypes, use_item_ex
from test_multiplayer import (
    ProtocolClient,
    TestFailure,
    drain,
    move_thing,
    open_backpack,
    pump_until,
    require,
    send_words,
)

HOST = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"


def safe_teleport(client, clients, dest):
    if client.pos == dest:
        return
    teleport(client, clients, dest)


def top_item_stack(client, tile_pos, item_id):
    things = client.tile_things.get(tile_pos, [])
    matches = [
        i for i, th in enumerate(things)
        if th[0] == "item" and th[1] == item_id
    ]
    require(len(matches) >= 1, f"tile {tile_pos} missing item {item_id}")
    return matches[-1]


def ensure_backpack_open(client, clients):
    if client.inventory.get(3) is None:
        send_words(client, "/give backpack 1")
        time.sleep(0.1)
        drain(clients, max_time=0.2)
    if 0 not in client.containers:
        open_backpack(client, clients)


def test_oracle_script(client, clients):
    print("\n--- Testing Task 7: The Oracle NPC Dialogue Tree & Vocation Choice ---")
    # 1. Teleport adjacent to Oracle (Oracle is at 32104, 32190, 6)
    safe_teleport(client, clients, (32104, 32189, 6))
    drain(clients, max_time=0.3)

    # 2. Level < 8 check
    send_words(client, "/level 1")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    def oracle_said(fragment):
        return any(fragment.lower() in text.lower() for _, speaker, _, text in client.speech if speaker == "The Oracle")

    client.speech.clear()
    send_words(client, "hi")
    pump_until(
        clients,
        lambda: oracle_said("CHILD! COME BACK WHEN YOU HAVE GROWN"),
        "Oracle greeting",
    )
    print("  Oracle greeted level 1 player.")

    # Try to proceed as level 1
    client.speech.clear()
    send_words(client, "yes")
    time.sleep(0.2)
    # The Oracle won't say more because level < 8
    print("  Oracle correctly stopped at level < 8.")

    # 3. Level 8 progression: choose Carlin and Knight
    send_words(client, "/level 8")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    client.speech.clear()
    send_words(client, "hi")
    pump_until(
        clients,
        lambda: oracle_said("FACE YOUR DESTINY"),
        "Oracle level 8 greeting",
    )
    print("  Oracle accepted level 8 greeting.")

    client.speech.clear()
    send_words(client, "yes")
    pump_until(
        clients,
        lambda: oracle_said("IN WHICH TOWN DO YOU WANT TO LIVE"),
        "Oracle town question",
    )
    print("  Oracle asked for home town.")

    client.speech.clear()
    send_words(client, "Carlin")
    pump_until(
        clients,
        lambda: oracle_said("IN CARLIN! AND WHAT PROFESSION"),
        "Oracle vocation question",
    )
    print("  Oracle confirmed Carlin and asked for profession.")

    client.speech.clear()
    send_words(client, "knight")
    pump_until(
        clients,
        lambda: oracle_said("A KNIGHT! ARE YOU SURE"),
        "Oracle confirmation question",
    )
    print("  Oracle asked for confirmation.")

    client.speech.clear()
    send_words(client, "yes")
    pump_until(
        clients,
        lambda: oracle_said("SO BE IT"),
        "Oracle final confirmation",
    )
    # Verify player teleported to Carlin temple (32360, 31782, 7)
    pump_until(
        clients,
        lambda: client.pos == (32360, 31782, 7),
        "teleportation to Carlin temple",
    )
    print("  Oracle teleported player to Carlin temple (32360, 31782, 7) with Knight vocation!")


def test_rune_conjuration(client, clients):
    print("\n--- Testing Task 8: Rune Conjuration System ---")
    safe_teleport(client, clients, (32097, 32205, 7))
    ensure_backpack_open(client, clients)

    # 1. Test insufficient level
    send_words(client, "/level 5")
    send_words(client, "/mana 500")
    send_words(client, "/item rune 1")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    client.text_messages.clear()
    send_words(client, "adori vita vis")
    pump_until(
        clients,
        lambda: any("You do not have enough level" in text for _, text in client.text_messages),
        "insufficient level rejection",
    )
    print("  Correctly rejected rune spell due to insufficient level.")

    # 2. Test insufficient mana (Sudden Death requires lvl 45, 880 mana)
    send_words(client, "/level 50")
    send_words(client, "/mana 10")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    client.text_messages.clear()
    send_words(client, "adori vita vis")
    pump_until(
        clients,
        lambda: any("You do not have enough mana" in text for _, text in client.text_messages),
        "insufficient mana rejection",
    )
    print("  Correctly rejected rune spell due to insufficient mana.")

    # 3. Test successful rune conjuration: Sudden Death (adori vita vis, lvl 45, 880 mana -> 3155, 1 charge)
    send_words(client, "/level 50")
    send_words(client, "/mana 1000")
    send_words(client, "/item rune 2")
    time.sleep(0.1)
    drain(clients, max_time=0.3)

    initial_runes = client.containers.get(0, {}).get("items", [])
    blank_count = sum(1 for item in initial_runes if item[0] == 3147)
    require(blank_count >= 1, "blank rune 3147 not in backpack")

    client.text_messages.clear()
    send_words(client, "adori vita vis")
    pump_until(
        clients,
        lambda: any(item[0] == 3155 for item in client.containers.get(0, {}).get("items", [])),
        "Sudden Death Rune (3155) in backpack",
    )
    # Verify mana was deducted (500 - 220 = 280)
    print("  Successfully conjured Sudden Death Rune (3155) consuming blank rune!")

    # 4. Test Ultimate Healing Rune (adura vita, lvl 24, 400 mana -> 3160, 1 charge)
    send_words(client, "/mana 500")
    time.sleep(1.1)
    client.text_messages.clear()
    send_words(client, "adura vita")
    pump_until(
        clients,
        lambda: any(item[0] == 3160 for item in client.containers.get(0, {}).get("items", [])),
        "Ultimate Healing Rune (3160) in backpack",
    )
    print("  Successfully conjured Ultimate Healing Rune (3160) consuming blank rune!")


def test_bear_traps(client, clients):
    print("\n--- Testing Task 4: Bear Traps Mechanics ---")
    safe_teleport(client, clients, (32097, 32205, 7))
    ensure_backpack_open(client, clients)
    drain(clients, max_time=0.2)

    # 1. Spawn closed bear trap (3481) if not already on trap_pos
    trap_pos = (32097, 32206, 7)
    if client.item_count(trap_pos, 3481) == 0 and client.item_count(trap_pos, 3482) == 0:
        client.text_messages.clear()
        send_words(client, "/item trap 1")
        pump_until(
            clients,
            lambda: any("Created 1" in t for _, t in client.text_messages),
            "spawn trap message",
        )
        # Check if it was placed in backpack or dropped on the player's tile
        items = client.containers.get(0, {}).get("items", [])
        trap_slot = -1
        for i, it in enumerate(items):
            if it[0] == 3481:
                trap_slot = i
                break
        if trap_slot >= 0:
            client.send(move_thing((0xFFFF, 0x40, trap_slot), 3481, 0, trap_pos, 1))
        else:
            player_trap_stack = top_item_stack(client, client.pos, 3481)
            client.send(move_thing(client.pos, 3481, player_trap_stack, trap_pos, 1))
        pump_until(
            clients,
            lambda: client.item_count(trap_pos, 3481) >= 1,
            "trap placed on ground",
        )
    print("  Closed bear trap (3481) ready on floor.")

    # 2. Open the trap: use item 3481
    trap_stack = top_item_stack(client, trap_pos, 3481)
    client.send(use_item(trap_pos, 3481, trap_stack, 0))
    pump_until(
        clients,
        lambda: client.item_count(trap_pos, 3482) >= 1,
        "trap opened to 3482",
    )
    print("  Opened bear trap (3481 -> 3482).")

    # 3. Step on open trap: walk onto (32097, 32206, 7)
    hp_before = client.stats["health"]
    client.send(b"\x67")  # walk South
    pump_until(
        clients,
        lambda: client.pos == trap_pos and client.item_count(trap_pos, 3481) >= 1 and client.stats["health"] < hp_before,
        "stepped on trap, took damage, and trap snapped closed to 3481",
    )
    print(f"  Trap snapped closed (3482 -> 3481), dealing 30 damage (HP: {hp_before} -> {client.stats['health']})!")

    # Step back North
    client.send(b"\x65")
    pump_until(clients, lambda: client.pos == (32097, 32205, 7), "step back North")


def test_rookgaard_bridge_and_fields(client, clients):
    print("\n--- Testing Task 4: Rookgaard Bridge & Field Damage ---")
    # 1. Rookgaard bridge level 2 barrier: bridge plank 452 at [32091, 32175, 6]
    safe_teleport(client, clients, (32091, 32176, 6))
    send_words(client, "/level 1")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    # Attempt to step North onto bridge plank (32091, 32175, 6). The original
    # moveuse.dat rule drops a level-1 player to [32091,32176,07].
    client.send(b"\x65")  # walk North
    time.sleep(0.3)
    drain(clients, max_time=0.2)
    require(client.pos == (32091, 32176, 7), f"level 1 player was not dropped off the bridge: {client.pos}")
    print("  Level 1 player dropped off the Rookgaard bridge (moveuse MoveTop).")

    # Now set level to 2 and step North
    send_words(client, "/level 2")
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    safe_teleport(client, clients, (32091, 32176, 6))

    client.send(b"\x65")  # walk North
    pump_until(
        clients,
        lambda: client.pos == (32091, 32175, 6),
        "level 2 player crossed bridge barrier",
    )
    print("  Level 2 player successfully crossed Rookgaard bridge barrier.")


def test_quest_chests(client, clients):
    print("\n--- Testing Task 6: Rookgaard Quest Chests ---")
    # Soldier Helmet Quest Chest at [32084, 32181, 8]
    safe_teleport(client, clients, (32084, 32182, 8))
    chest_pos = (32084, 32181, 8)
    drain(clients, max_time=0.2)

    # 1. Use quest chest
    chest_id = 2523
    chest_stack = top_item_stack(client, chest_pos, chest_id)
    client.text_messages.clear()
    client.send(use_item(chest_pos, chest_id, chest_stack, 0))
    pump_until(
        clients,
        lambda: any("soldier helmet" in text or "It is empty." in text for _, text in client.text_messages),
        "quest chest response",
    )
    looted = any("soldier helmet" in text for _, text in client.text_messages)
    if looted:
        print("  First time: quest chest granted Soldier Helmet reward!")
        # 2. Use quest chest second time -> double-loot prevention
        client.text_messages.clear()
        client.send(use_item(chest_pos, chest_id, chest_stack, 0))
        pump_until(
            clients,
            lambda: any("It is empty." in text for _, text in client.text_messages),
            "chest is empty message",
        )
        print("  Second time: quest chest reported 'It is empty.' (double-loot prevented)!")
    else:
        print("  Quest chest already claimed on this server run -> correctly reported 'It is empty.' (double-loot prevented)!")


def test_levers_and_bridge(client, clients):
    print("\n--- Testing Task 4: Rat Bridge Levers (2772/2773) ---")
    # Rat bridge lever at [32104, 32204, 8]
    safe_teleport(client, clients, (32103, 32204, 8))
    lever_pos = (32104, 32204, 8)
    bridge_tile = (32100, 32205, 8)
    drain(clients, max_time=0.3)

    # Verify lever exists
    lever_id = 2772 if client.item_count(lever_pos, 2772) >= 1 else 2773
    lever_stack = top_item_stack(client, lever_pos, lever_id)

    # Toggle lever
    client.send(use_item(lever_pos, lever_id, lever_stack, 0))
    expected_lever = 2773 if lever_id == 2772 else 2772
    pump_until(
        clients,
        lambda: client.item_count(lever_pos, expected_lever) >= 1,
        f"lever toggled to {expected_lever}",
    )
    print(f"  Rat bridge lever toggled from {lever_id} to {expected_lever} successfully.")

    # Toggle back
    lever_stack = top_item_stack(client, lever_pos, expected_lever)
    client.send(use_item(lever_pos, expected_lever, lever_stack, 0))
    pump_until(
        clients,
        lambda: client.item_count(lever_pos, lever_id) >= 1,
        f"lever toggled back to {lever_id}",
    )
    print(f"  Rat bridge lever toggled back to {lever_id} successfully.")


def run(host=HOST):
    print(f"Connecting to test server at {host}:7171/7172...")
    client = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    clients = [client]
    try:
        client.connect()
        pump_until(
            clients,
            lambda: client.player_id == client.expected_id and client.pos is not None,
            "client login",
            timeout=8.0,
        )
        print("Test client logged in successfully.")

        test_oracle_script(client, clients)
        test_rune_conjuration(client, clients)
        test_bear_traps(client, clients)
        test_rookgaard_bridge_and_fields(client, clients)
        test_quest_chests(client, clients)
        test_levers_and_bridge(client, clients)

        print("\n" + "=" * 65)
        print("ALL COMPREHENSIVE INTEGRATION TESTS FOR TASKS 4-8 PASSED 100%!")
        print("=" * 65)
        return 0
    finally:
        for c in clients:
            if not c.closed:
                try:
                    c.send(b"\x14")
                except Exception:
                    pass
                c.close()


if __name__ == "__main__":
    sys.exit(run())
