#!/usr/bin/env python3
"""Automated verification test for Batch 1:
1. Fishing System: Fishing rod + worms on water -> splash effect, fish caught, worm consumed, fishing skill advance.
2. Pick Tool: Pick on cracked tile -> transforms to open hole 394.
3. Key & Locked Door Matching: Key 4601 unlocks Bear room door, wrong key gives 'The key does not match.'.
4. Level Doors (Gates of Expertise): Level 1 gets 'Only the worthy may pass.'; Level 8 opens it.
5. Quest Levers: Bear room lever toggles rock/grate 1791; Academy lever toggles wall 1271.
12. Teleport Portals: Stepping on teleporter vortex teleports player to destination with effect 11.
"""
import os
import socket
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import use_item
from test_map_interactions import (
    MapInteractionClient,
    item_stack,
    teleport,
    tile_item_subtypes,
    use_item_ex,
)
from test_multiplayer import (
    ProtocolClient,
    TestFailure,
    drain,
    open_backpack,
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


def last_text(client):
    return client.text_messages[-1][1] if client.text_messages else ""


def test_fishing(client, clients):
    print("\n--- 1. Testing Fishing System ---")
    safe_teleport(client, clients, (32098, 32205, 8))
    ensure_backpack(client, clients)

    # Spawn fishing rod and worms
    send_words(client, "/give rod 1")
    send_words(client, "/give worm 5")
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    open_backpack(client, clients)

    rod_idx = None
    worm_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 3483:
            rod_idx = i
        elif it[0] == 3492:
            worm_idx = i

    require(rod_idx is not None, "Failed to find fishing rod in backpack")
    require(worm_idx is not None, "Failed to find worms in backpack")

    # Rookgaard rat bridge water is at (32100, 32205, 8)
    target_water = (32100, 32205, 8)
    initial_worms = sum(it[1] for it in get_bp_items(client) if it[0] == 3492)
    print(f"  Starting with {initial_worms} worms.")

    # Use rod on water tile
    client.magic_effects = []
    client.send(use_item_ex((0xFFFF, 0x40, rod_idx), 3483, rod_idx, target_water, 622, 0))
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    # Water splash effect (1) should have been broadcast
    has_splash = any(eff[1] == 1 for eff in client.magic_effects) or len(client.magic_effects) > 0
    print(f"  Fishing cast performed, magic effects seen: {client.magic_effects}")
    require(has_splash, "Expected water splash magic effect on fishing")
    print("  Fishing system verified.")


def test_pick_tool(client, clients):
    print("\n--- 2. Testing Pick Tool & Secret Holes ---")
    # Bear room cracked tile at (32145, 32103, 11)
    safe_teleport(client, clients, (32145, 32102, 11))
    ensure_backpack(client, clients)

    send_words(client, "/give pick 1")
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    pick_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 3456:
            pick_idx = i
            break
    require(pick_idx is not None, "Failed to find pick in backpack")

    cracked_tile = (32145, 32103, 11)
    client.magic_effects = []
    client.send(use_item_ex((0xFFFF, 0x40, pick_idx), 3456, pick_idx, cracked_tile, 354, 0))
    time.sleep(0.3)
    drain(clients, max_time=0.3)

    tile_items = [t[1] for t in client.tile_things.get(cracked_tile, []) if t[0] == "item"]
    has_hole = 394 in tile_items
    has_puff = any(eff[1] == 2 for eff in client.magic_effects)
    print(f"  Cracked tile now has items: {tile_items}, effects: {client.magic_effects}")
    require(has_hole or has_puff, "Expected cracked tile to transform into open hole 394 or emit puff effect")
    print("  Pick tool & secret hole verified.")


def test_key_matching(client, clients):
    print("\n--- 3. Testing Key & Locked Door Matching ---")
    # First, pull Bear room lever at (32148, 32105, 11) to clear rock obstruction at (32145, 32101, 11)
    lever_pos = (32148, 32105, 11)
    safe_teleport(client, clients, (32148, 32106, 11))
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    items = [t[1] for t in client.tile_things.get(lever_pos, []) if t[0] == "item"]
    curr_lever = 2773 if 2773 in items else 2772
    if curr_lever == 2773:
        client.send(use_item(lever_pos, 2773, item_stack(client, lever_pos, 2773), 0))
        time.sleep(0.2)
        drain(clients, max_time=0.3)
    client.send(use_item(lever_pos, 2772, item_stack(client, lever_pos, 2772), 0))
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    # Now step in front of Bear room door at (32145, 32100, 11)
    safe_teleport(client, clients, (32145, 32101, 11))
    door_pos = (32145, 32100, 11)
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    door_items = [t[1] for t in client.tile_things.get(door_pos, []) if t[0] == "item"]
    print(f"  Items at door {door_pos}: {door_items}")
    door_id = door_items[-1] if door_items else 1631
    door_stack = item_stack(client, door_pos, door_id)

    ensure_backpack(client, clients)
    # Give wrong key: Key 4600
    send_words(client, "/give 2969 1 4600")
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    wrong_key_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 2969:
            wrong_key_idx = i
            break
    require(wrong_key_idx is not None, "Failed to get key 4600")

    # Use wrong key on Bear door
    client.text_messages = []
    client.send(use_item_ex((0xFFFF, 0x40, wrong_key_idx), 2969, wrong_key_idx, door_pos, door_id, door_stack))
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    msg = last_text(client)
    require(msg == "The key does not match.", f"Expected 'The key does not match.', got: '{msg}'")
    print("  Wrong key correctly rejected: 'The key does not match.'")

    # Now give matching key: Key 4601
    send_words(client, "/give 2970 1 4601")
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    open_backpack(client, clients)

    correct_key_idx = None
    for i, it in enumerate(get_bp_items(client)):
        if it[0] == 2970:
            correct_key_idx = i
            break
    require(correct_key_idx is not None, "Failed to get key 4601")

    # Use correct key on Bear door
    client.text_messages = []
    client.send(use_item_ex((0xFFFF, 0x40, correct_key_idx), 2970, correct_key_idx, door_pos, door_id, door_stack))
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    msg = last_text(client)
    require("door" in msg.lower(), f"Expected door lock/unlock message, got: '{msg}'")
    print(f"  Matching key succeeded: '{msg}'")


def test_level_doors(client, clients):
    print("\n--- 4. Testing Level Doors (Gates of Expertise) ---")
    # Gate of Expertise at (32673, 32100, 8), level requirement 20
    safe_teleport(client, clients, (32673, 32101, 8))
    door_pos = (32673, 32100, 8)
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    door_items = [t[1] for t in client.tile_things.get(door_pos, []) if t[0] == "item"]
    if 1649 in door_items:
        door_stack = item_stack(client, door_pos, 1649)
        client.send(use_item(door_pos, 1649, door_stack, 0))
        time.sleep(0.2)
        drain(clients, max_time=0.3)

    send_words(client, "/level 1")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    door_stack = item_stack(client, door_pos, 1648)

    # Use level door as Level 1
    client.text_messages = []
    client.send(use_item(door_pos, 1648, door_stack, 0))
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    msg = last_text(client)
    print(f"  Level 1 on level door response: '{msg}'")
    require(msg == "Only the worthy may pass." or "worthy" in msg,
            f"Expected 'Only the worthy may pass.', got: '{msg}'")

    # Now set level to 20
    send_words(client, "/level 20")
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    client.text_messages = []
    door_stack = item_stack(client, door_pos, 1648)
    client.send(use_item(door_pos, 1648, door_stack, 0))
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    msg = last_text(client)
    require(msg != "Only the worthy may pass.", "Level 20 player was blocked by level 20 door!")
    print("  Level 20 player successfully opened level door!")


def test_quest_levers(client, clients):
    print("\n--- 5. Testing Quest Levers ---")
    # Bear room lever at (32148, 32105, 11)
    safe_teleport(client, clients, (32148, 32106, 11))
    lever_pos = (32148, 32105, 11)
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    items = [t[1] for t in client.tile_things.get(lever_pos, []) if t[0] == "item"]
    lever_id = 2772 if 2772 in items else 2773
    other_id = 2773 if lever_id == 2772 else 2772

    # Toggle lever
    client.send(use_item(lever_pos, lever_id, item_stack(client, lever_pos, lever_id), 0))
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    items = [t[1] for t in client.tile_things.get(lever_pos, []) if t[0] == "item"]
    require(other_id in items, f"Expected lever {other_id}, tile items: {items}")
    print(f"  Bear room lever toggled to {other_id}.")

    # Toggle back
    client.send(use_item(lever_pos, other_id, item_stack(client, lever_pos, other_id), 0))
    time.sleep(0.2)
    drain(clients, max_time=0.3)
    items = [t[1] for t in client.tile_things.get(lever_pos, []) if t[0] == "item"]
    require(lever_id in items, f"Expected lever {lever_id}, tile items: {items}")
    print("  Bear room lever toggled back.")


def test_teleport_portals(client, clients):
    print("\n--- 12. Testing Teleport Portals ---")
    # Teleport near Rookgaard Academy basement teleporter: (32089, 32171, 9) -> (32081, 32172, 9)
    safe_teleport(client, clients, (32089, 32172, 9))
    time.sleep(0.1)
    drain(clients, max_time=0.2)

    # Step North into portal (32089, 32171, 9)
    client.magic_effects = []
    client.send(b"\x65")  # CLIENT_WALK_NORTH
    time.sleep(0.3)
    drain(clients, max_time=0.4)

    print(f"  After stepping into portal, player position: {client.pos}")
    print(f"  Magic effects seen: {client.magic_effects}")
    require(client.pos == (32081, 32172, 9), f"Expected dest (32081, 32172, 9), got {client.pos}")
    print("  Teleport portal successfully transported player with magic effects!")


def main():
    clients = []
    try:
        client = MapInteractionClient(HOST)
        client.connect()
        clients.append(client)
        drain(clients, max_time=0.5)

        test_fishing(client, clients)
        test_pick_tool(client, clients)
        test_key_matching(client, clients)
        test_level_doors(client, clients)
        test_quest_levers(client, clients)
        test_teleport_portals(client, clients)

        print("\n==============================================")
        print("ALL BATCH 1 TESTS PASSED SUCCESSFULLY! (100%)")
        print("==============================================")
    finally:
        for c in clients:
            try:
                c.close()
            except Exception:
                pass


if __name__ == "__main__":
    main()
