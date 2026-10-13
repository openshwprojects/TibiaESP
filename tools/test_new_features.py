#!/usr/bin/env python3
"""Integration tests for newly implemented TibiaESP features:
1. Interactive Doors & Keys (open/close, obstacle detection, locking/unlocking)
2. Outfit Changing Dialog (0xD2 request, 0xC8 dialog response, 0xD3 set, 0x8E broadcast)
3. Dungeon Tools (Shovel digging holes, Scythe harvesting wheat)
4. Item Spawning Slash Command (/item and /i with ID or aliases and counts)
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
    open_backpack,
    pump_until,
    require,
    send_words,
)

HOST = sys.argv[1] if len(sys.argv) > 1 else "192.168.0.213"


def test_feature4_item_spawning(client, clients):
    print("--- Testing Feature 4: Item Spawning (/item & /i) ---")
    open_backpack(client, clients)

    # 1. Spawn gold with alias
    initial_speech_count = len(client.text_messages)
    send_words(client, "/item gold 100")
    pump_until(
        clients,
        lambda: any("Created 100" in text for _, text in client.text_messages),
        "/item gold 100 message",
    )
    print("  Received spawn gold confirmation.")

    # 2. Spawn shovel with alias
    send_words(client, "/item shovel")
    pump_until(
        clients,
        lambda: any("Created 1 a shovel" in text for _, text in client.text_messages),
        "/item shovel message",
    )
    print("  Received spawn shovel confirmation.")

    # 3. Spawn scythe with alias
    send_words(client, "/item scythe")
    pump_until(
        clients,
        lambda: any("Created 1 a scythe" in text for _, text in client.text_messages),
        "/item scythe message",
    )
    print("  Received spawn scythe confirmation.")

    # 4. Spawn key with alias
    send_words(client, "/item key")
    pump_until(
        clients,
        lambda: any("Created 1 a silver key" in text for _, text in client.text_messages),
        "/item key message",
    )
    print("  Received spawn key confirmation.")

    # 5. Spawn rope using /i alias
    send_words(client, "/i rope")
    pump_until(
        clients,
        lambda: any("Created 1 a rope" in text for _, text in client.text_messages),
        "/i rope message",
    )
    print("  Received /i rope confirmation.")

    # Verify items are present in open backpack (window 0)
    items = [item[0] for item in client.containers.get(0, {}).get("items", [])]
    require(3031 in items, "gold coins (3031) missing from backpack")
    require(3457 in items, "shovel (3457) missing from backpack")
    require(3453 in items, "scythe (3453) missing from backpack")
    require(2969 in items, "key (2969) missing from backpack")
    require(3003 in items, "rope (3003) missing from backpack")
    print("  All spawned items verified in container.")


def test_feature2_outfit_dialog(client, observer, clients):
    print("--- Testing Feature 2: Outfit Dialog & Changes (0xD2, 0xC8, 0xD3, 0x8E) ---")
    teleport(client, clients, (32097, 32205, 7))
    teleport(observer, clients, (32098, 32205, 7))
    drain(clients, max_time=0.2)

    # 1. Request outfit dialog (opcode 0xD2)
    client.outfit_dialog = None
    client.send(b"\xD2")
    pump_until(
        clients,
        lambda: client.outfit_dialog is not None,
        "outfit dialog response (0xC8)",
    )
    dlg = client.outfit_dialog
    print("  Received outfit dialog (0xC8):", dlg)
    require(dlg["start_looktype"] == 128, "expected male start looktype 128")
    require(dlg["end_looktype"] == 131, "expected male end looktype 131")

    # 2. Change outfit to Hunter (129) with custom colors (opcode 0xD3)
    # Packet layout: 0xD3 + U16 looktype + U8 head + U8 body + U8 legs + U8 feet
    target_looktype = 129
    head, body_col, legs, feet = 15, 25, 35, 45
    client.outfit_updates = []
    observer.outfit_updates = []
    set_packet = b"\xD3" + struct.pack("<HBBBB", target_looktype, head, body_col, legs, feet)
    client.send(set_packet)

    # 3. Verify server broadcasts 0x8E to the client itself
    pump_until(
        clients,
        lambda: any(u[0] == client.player_id and u[1] == target_looktype for u in client.outfit_updates),
        "client outfit broadcast (0x8E)",
    )
    print("  Client self-received outfit update (0x8E): looktype", target_looktype)

    # 4. Verify server broadcasts 0x8E to observing player (Test2)
    pump_until(
        clients,
        lambda: any(u[0] == client.player_id and u[1] == target_looktype for u in observer.outfit_updates),
        "observer outfit broadcast (0x8E)",
    )
    print("  Observer received outfit update (0x8E) for client.")

    # 5. Restore back to Citizen (128)
    restore_packet = b"\xD3" + struct.pack("<HBBBB", 128, 0, 0, 0, 0)
    client.send(restore_packet)
    pump_until(
        clients,
        lambda: client.creatures.get(client.player_id, {}).get("looktype") == 128,
        "restore citizen outfit",
    )
    print("  Restored outfit back to Citizen.")


def test_feature3_dungeon_tools(client, clients):
    print("--- Testing Feature 3: Dungeon Tools (Shovel & Scythe) ---")
    open_backpack(client, clients)
    bp_items = [item[0] for item in client.containers.get(0, {}).get("items", [])]

    # --- Shovel Test ---
    require(3457 in bp_items, "shovel missing from backpack")
    shovel_slot = bp_items.index(3457)

    hole_pos = (32077, 32151, 7)
    approach_pos = (32077, 32150, 7)
    teleport(client, clients, approach_pos)

    require(tile_item_subtypes(client, hole_pos, 593) == [0],
            "tile does not have closed stone pile 593: %r" % (client.tile_things.get(hole_pos),))
    target_stack = item_stack(client, hole_pos, 593)

    # Use shovel from backpack on hole
    client.send(use_item_ex(
        (0xFFFF, 0x40, shovel_slot), 3457, 0,
        hole_pos, 593, target_stack,
    ))
    pump_until(
        clients,
        lambda: (tile_item_subtypes(client, hole_pos, 594) == [0] and
                 any("You dig open the hole." in text for _, text in client.text_messages)),
        "hole opened to 594 via shovel",
    )
    print("  Successfully dug open hole 593 -> 594.")

    # --- Scythe Test ---
    require(3453 in bp_items, "scythe missing from backpack")
    scythe_slot = bp_items.index(3453)

    wheat_pos = (32032, 32207, 7)
    wheat_approach = (32032, 32206, 7)
    teleport(client, clients, wheat_approach)

    require(tile_item_subtypes(client, wheat_pos, 3653) == [0],
            "tile does not have standing wheat 3653: %r" % (client.tile_things.get(wheat_pos),))
    target_stack = item_stack(client, wheat_pos, 3653)

    # Use scythe from backpack on standing wheat
    client.send(use_item_ex(
        (0xFFFF, 0x40, scythe_slot), 3453, 0,
        wheat_pos, 3653, target_stack,
    ))
    pump_until(
        clients,
        lambda: (tile_item_subtypes(client, wheat_pos, 3651) == [0] and
                 tile_item_subtypes(client, wheat_pos, 3605) == [1] and
                 any("You harvest some wheat." in text for _, text in client.text_messages)),
        "wheat harvested via scythe",
    )
    print("  Successfully harvested wheat 3653 -> 3651 + bunch of wheat 3605.")


def test_feature1_interactive_doors_and_keys(client, observer, clients):
    print("--- Testing Feature 1: Interactive Doors & Keys ---")
    open_backpack(client, clients)
    bp_items = [item[0] for item in client.containers.get(0, {}).get("items", [])]
    require(2969 in bp_items, "key missing from backpack")
    key_slot = bp_items.index(2969)

    door_pos = (32065, 32225, 7)
    door_approach = (32064, 32225, 7)
    observer_approach = (32064, 32224, 7)
    teleport(client, clients, door_approach)
    teleport(observer, clients, observer_approach)

    # Verify door starts as locked door 1628
    require(tile_item_subtypes(client, door_pos, 1628) == [0],
            "door does not start as locked door 1628: %r" % (client.tile_things.get(door_pos),))
    print("  Door verified starting as locked (1628).")

    # 1. Try using locked door directly (should report 'It is locked.')
    door_stack = item_stack(client, door_pos, 1628)
    client.send(use_item(door_pos, 1628, door_stack, 0))
    pump_until(
        clients,
        lambda: any("It is locked." in text for _, text in client.text_messages),
        "locked door text",
    )
    require(tile_item_subtypes(client, door_pos, 1628) == [0], "door should still be 1628")
    print("  Using locked door directly reports 'It is locked.'")

    # 2. Unlock door using key
    door_stack = item_stack(client, door_pos, 1628)
    client.send(use_item_ex(
        (0xFFFF, 0x40, key_slot), 2969, 0,
        door_pos, 1628, door_stack,
    ))
    pump_until(
        clients,
        lambda: (tile_item_subtypes(client, door_pos, 1629) == [0] and
                 any("The door unlocks." in text for _, text in client.text_messages)),
        "door unlocks to 1629",
    )
    print("  Key unlocked door: transformed 1628 -> 1629 ('The door unlocks.').")

    # 3. Open unlocked door
    door_stack = item_stack(client, door_pos, 1629)
    client.send(use_item(door_pos, 1629, door_stack, 0))
    pump_until(
        clients,
        lambda: tile_item_subtypes(client, door_pos, 1630) == [0],
        "door opened to 1630",
    )
    print("  Opened unlocked door: transformed 1629 -> 1630.")

    # 4. Obstacle check: move observer onto door tile and attempt to close door
    teleport(observer, clients, door_pos)
    pump_until(
        clients,
        lambda: observer.pos == door_pos,
        "observer on door tile",
    )
    door_stack = item_stack(client, door_pos, 1630)
    client.send(use_item(door_pos, 1630, door_stack, 0))
    pump_until(
        clients,
        lambda: any("An obstacle is in the way." in text for _, text in client.text_messages),
        "obstacle text when closing door",
    )
    require(tile_item_subtypes(client, door_pos, 1630) == [0], "door should remain open 1630")
    print("  Door blocked by creature occupant: reports 'An obstacle is in the way.'")

    # 5. Move observer off door tile and close door
    teleport(observer, clients, observer_approach)
    pump_until(
        clients,
        lambda: observer.pos == observer_approach,
        "observer off door tile",
    )
    door_stack = item_stack(client, door_pos, 1630)
    client.send(use_item(door_pos, 1630, door_stack, 0))
    pump_until(
        clients,
        lambda: tile_item_subtypes(client, door_pos, 1629) == [0],
        "door closed to 1629",
    )
    print("  Closed open door: transformed 1630 -> 1629.")

    # 6. Relock door using key
    door_stack = item_stack(client, door_pos, 1629)
    client.send(use_item_ex(
        (0xFFFF, 0x40, key_slot), 2969, 0,
        door_pos, 1629, door_stack,
    ))
    pump_until(
        clients,
        lambda: (tile_item_subtypes(client, door_pos, 1628) == [0] and
                 any("The door locks." in text for _, text in client.text_messages)),
        "door locks to 1628",
    )
    print("  Key relocked door: transformed 1629 -> 1628 ('The door locks.').")


def run(host=HOST):
    print("Connecting clients to test server...")
    client = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    observer = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    clients = [client, observer]
    try:
        client.connect()
        observer.connect()
        pump_until(
            clients,
            lambda: (client.player_id == client.expected_id and client.pos is not None and
                     observer.player_id == observer.expected_id and observer.pos is not None),
            "clients login",
            timeout=8.0,
        )
        print("Both clients logged in successfully.")

        test_feature4_item_spawning(client, clients)
        test_feature2_outfit_dialog(client, observer, clients)
        test_feature3_dungeon_tools(client, clients)
        test_feature1_interactive_doors_and_keys(client, observer, clients)

        print("\n=======================================================")
        print("ALL 4 NEW FEATURES TESTED AND PASSED SUCCESSFULLY!")
        print("=======================================================")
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
