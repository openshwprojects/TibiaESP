#!/usr/bin/env python3
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_multiplayer import ProtocolClient, drain, pump_until, require, send_words, open_backpack
from test_game import move_thing, use_item

HOST = "127.0.0.1"
client = ProtocolClient(HOST, 1234, "1234", "Test", 0x10000001)
client.connect()
pump_until([client], lambda: client.player_id == client.expected_id and client.pos is not None, "Test login")
print("Logged in as Test at pos", client.pos)

# Test 1: /coord command
send_words(client, "/coord")
pump_until(
    [client],
    lambda: any("Position:" in text for _, text in client.text_messages),
    "/coord message",
)
print("Received /coord:", client.text_messages[-1][1])

# Test 2: /tele to Rookgaard wolf maze ham location (32130, 32070, 10)
send_words(client, "/tele 32130 32070 10")
pump_until([client], lambda: client.pos == (32130, 32070, 10), "teleport to (32130, 32070, 10)")
print("Teleported to:", client.pos)
send_words(client, "/level 50")
drain([client], max_time=0.2)

# Test 3: /pos command
send_words(client, "/pos")
pump_until(
    [client],
    lambda: any("Position: 32130, 32070, 10" in text for _, text in client.text_messages),
    "/pos message",
)
print("Inventory:", client.inventory)
# Open backpack (slot 3)
client.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
pump_until([client], lambda: 0 in client.containers, "open backpack")
print("Backpack opened:", client.containers[0])

# Pick up ham (3582) from ground (32130, 32070, 10) into backpack (container 0)
ham_stack = max(
    index for index, thing in enumerate(client.tile_things[(32130, 32070, 10)])
    if thing[0] == "item" and thing[1] == 3582
)
print("Found ham at tile stackpos:", ham_stack)
client.send(move_thing((32130, 32070, 10), 3582, ham_stack, (0xFFFF, 0x40, 0xFF), 1))
pump_until(
    [client],
    lambda: any(item[0] == 3582 for item in client.containers.get(0, {}).get("items", [])),
    "ham in backpack",
)
print("Ham successfully picked up from world map into backpack!")

# Use / eat the ham in container 0, slot 0
ham_slot = [i for i, item in enumerate(client.containers[0]["items"]) if item[0] == 3582][0]
client.send(use_item((0xFFFF, 0x40, ham_slot), 3582, ham_slot, 0))

pump_until(
    [client],
    lambda: any("Munch." in text for _, _, _, text in client.speech),
    "eat ham munch message",
)
print("Ham eaten! Received speech:", client.speech[-1][3])

print("PASS: /coord, /tele, /pos, Wolf Maze ham pickup, and eating ham")
client.close()
