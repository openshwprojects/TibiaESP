#!/usr/bin/env python3
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_multiplayer import ProtocolClient, pump_until, send_words

HOST = "127.0.0.1"
client = ProtocolClient(HOST, 1234, "1234", "Test", 0x10000001)
client.connect()
pump_until([client], lambda: client.player_id == client.expected_id and client.pos is not None, "Test login")
print("Logged in as Test at pos", client.pos)

# Verify initial speed reported in creature announcement
player_creature = client.creatures.get(client.player_id)
assert player_creature is not None, "Player creature not found in client.creatures"
initial_speed = player_creature.get("speed")
print("Initial player speed:", initial_speed)
assert initial_speed == 220, "Expected initial speed 220, got %s" % initial_speed

# Test 1: /speed 10
send_words(client, "/speed 10")
pump_until(
    [client],
    lambda: any("Speed multiplier set to 10x (2200 speed)." in text for _, text in client.text_messages),
    "/speed 10 message",
)
print("Received /speed 10 message:", client.text_messages[-1][1])

# Verify 0x8E speed packet received
pump_until(
    [client],
    lambda: client.creature_speeds.get(client.player_id) == 2200,
    "speed packet 2200",
)
print("Player speed in client state is now:", client.creatures[client.player_id]["speed"])
assert client.creatures[client.player_id]["speed"] == 2200

# Test 2: /speed 1
send_words(client, "/speed 1")
pump_until(
    [client],
    lambda: any("Speed multiplier set to 1x (220 speed)." in text for _, text in client.text_messages),
    "/speed 1 message",
)
print("Received /speed 1 message:", client.text_messages[-1][1])

pump_until(
    [client],
    lambda: client.creature_speeds.get(client.player_id) == 220,
    "speed packet 220",
)
print("Player speed in client state restored to:", client.creatures[client.player_id]["speed"])
assert client.creatures[client.player_id]["speed"] == 220

client.close()
print("Speed command test passed successfully!")
