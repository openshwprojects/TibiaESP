#!/usr/bin/env python3
"""Automated verification test for Batch 4:
11. Depots & Lockers:
    - Personal locker (3497) and depot chest (3502) opening.
    - Deposit/withdraw items into depot chest.
    - Protections: cannot move depot chest out, cannot place loose items directly into locker.
    - Walking away auto-closes depot windows.
    - Server save/load persists depot items across player reconnects.
13. Player-to-Player Trade:
    - Initiating trade (0x7D) opens trade windows (0x7D own, 0x7E counterpart).
    - Trade look (0x7E) inspects offered item description.
    - Dual accept (0x7F) atomically swaps items and closes trade (0x7F).
    - Trade cancel (0x80) cancels active trade.
    - Walking / distance auto-cancels active trade.
14. Chat Channels & Private Messages:
    - Channels request (0x97) returns channels list (0xAB: Game-Chat, Trade, RL-Chat, Help).
    - Channel join (0x98) & leave (0x99) with CipSoft channel ids (Game-Chat = 4).
    - Channel speak broadcasts message only to joined players.
    - Private log open (0x9A) & private message to online player.
    - Private message to offline player returns failure notification.
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import move_thing, use_item, pack_string
from test_map_interactions import (
    MapInteractionClient,
    item_stack,
    teleport,
)
from test_multiplayer import (
    ProtocolClient,
    TestFailure,
    drain,
    open_backpack,
    pump_for,
    pump_until,
    require,
    send_words,
    ACCOUNTS,
)

HOST = "127.0.0.1"


def safe_teleport(client, clients, dest):
    if client.pos != dest:
        teleport(client, clients, dest)


def ensure_backpack(client, clients, window_id=0):
    if client.inventory.get(3) is None:
        send_words(client, "/give backpack 1")
        time.sleep(0.1)
        drain(clients, max_time=0.2)
    client.containers.pop(window_id, None)
    client.send(use_item((0xFFFF, 3, 0), 2854, 0, window_id))
    pump_until(clients, lambda: window_id in client.containers,
               f"{client.name} backpack window {window_id}")
    return client.containers[window_id]


def test_depots(client, clients):
    print("\n--- 11. Testing Depots & Lockers ---")
    safe_teleport(client, clients, (32095, 32205, 7))
    drain(clients, max_time=0.2)

    def has_locker(c, pos):
        return any(t[0] == "item" and t[1] == 3497 for t in c.tile_things.get(pos, []))

    # 1. Place a test locker tile if needed
    if not has_locker(client, client.pos):
        print("  Placing test locker...")
        send_words(client, "/locker")
        pump_until(clients, lambda: has_locker(client, client.pos), "locker on tile")

    # 2. Open locker
    print("  Opening locker (window 0)...")
    client.containers.pop(0, None)
    client.send(use_item(client.pos, 3497, 0, 0))
    pump_until(clients, lambda: 0 in client.containers, "locker window 0")
    locker = client.containers[0]
    print(f"  Locker info: item={locker['item']}, name={locker['name']}, items={locker['items']}")
    require(locker["item"] == 3497, f"Expected locker item 3497, got {locker['item']}")
    require(locker["name"] == "Locker", f"Expected title 'Locker', got {locker['name']}")
    require(len(locker["items"]) >= 1 and locker["items"][0][0] == 3502,
            f"Expected slot 0 to contain depot chest (3502), got {locker['items']}")

    # 3. Open depot chest inside locker (window 1)
    print("  Opening depot chest (window 1)...")
    client.containers.pop(1, None)
    client.send(use_item((0xFFFF, 0x40, 0), 3502, 0, 1))
    pump_until(clients, lambda: 1 in client.containers, "depot chest window 1")
    chest = client.containers[1]
    print(f"  Chest info: item={chest['item']}, name={chest['name']}, cap={chest['capacity']}")
    require(chest["item"] == 3502, f"Expected chest item 3502, got {chest['item']}")
    require(chest["name"] == "Chest", f"Expected title 'Chest', got {chest['name']}")
    require(chest["capacity"] == 20, f"Expected chest capacity 20, got {chest['capacity']}")

    # 4. Open backpack (window 2) and put a blank rune (3147) into depot chest
    print("  Moving blank rune from backpack (window 2) into depot chest (window 1)...")
    ensure_backpack(client, clients, window_id=2)
    send_words(client, "/give 3147 1")
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    pump_until(clients, lambda: any(it[0] == 3147 for it in client.containers[2]["items"]),
               "blank rune in backpack")

    rune_slot = next(idx for idx, it in enumerate(client.containers[2]["items"]) if it[0] == 3147)
    # Move blank rune from (0xFFFF, 0x42, rune_slot) to depot chest (0xFFFF, 0x41, 0xFF)
    client.send(move_thing((0xFFFF, 0x42, rune_slot), 3147, 0, (0xFFFF, 0x41, 0xFF), 1))
    pump_until(clients, lambda: any(it[0] == 3147 for it in client.containers[1]["items"]),
               "blank rune moved into depot chest")
    print("  Blank rune stored in depot chest.")

    # 5. Test protections:
    # a) Cannot move depot chest (3502) out of locker
    print("  Testing protection: cannot take depot chest out of locker...")
    client.send(move_thing((0xFFFF, 0x40, 0), 3502, 0, (0xFFFF, 0x42, 0xFF), 1))
    time.sleep(0.2)
    drain(clients, max_time=0.2)
    require(len(client.containers[0]["items"]) >= 1 and client.containers[0]["items"][0][0] == 3502,
            "Depot chest was illegally moved out of locker!")
    print("  Depot chest move rejected properly.")

    # b) Cannot place loose items into locker slot directly
    print("  Testing protection: cannot place loose item into locker directly...")
    send_words(client, "/give 3264 1")  # sword
    time.sleep(0.1)
    drain(clients, max_time=0.2)
    sword_slot = next(idx for idx, it in enumerate(client.containers[2]["items"]) if it[0] == 3264)
    client.send(move_thing((0xFFFF, 0x42, sword_slot), 3264, 0, (0xFFFF, 0x40, 0xFF), 1))
    time.sleep(0.2)
    drain(clients, max_time=0.2)
    require(len(client.containers[0]["items"]) == 1 and client.containers[0]["items"][0][0] == 3502,
            "Loose item was illegally placed directly into locker!")
    print("  Locker loose item placement rejected properly.")

    # 6. Test walk away auto-close
    print("  Testing auto-close when walking away from locker...")
    safe_teleport(client, clients, (client.pos[0], client.pos[1] - 3, client.pos[2]))
    pump_until(clients, lambda: 0 not in client.containers and 1 not in client.containers,
               "depot windows auto-closed when walking away")
    require(2 in client.containers, "Backpack window should remain open")
    print("  Locker & chest windows closed automatically on distance.")

    # 7. Test persistence across player relog
    print("  Testing depot persistence across player reconnect...")
    client.close()
    time.sleep(0.5)

    reconnected = MapInteractionClient(HOST)
    reconnected.connect()
    clients[0] = reconnected
    pump_until(clients, lambda: reconnected.player_id and reconnected.pos, "reconnected client")
    drain(clients, max_time=0.3)

    safe_teleport(reconnected, clients, (32095, 32205, 7))
    if not has_locker(reconnected, reconnected.pos):
        send_words(reconnected, "/locker")
        pump_until(clients, lambda: has_locker(reconnected, reconnected.pos), "reconnected locker on tile")

    reconnected.containers.pop(0, None)
    reconnected.send(use_item(reconnected.pos, 3497, 0, 0))
    pump_until(clients, lambda: 0 in reconnected.containers, "reconnected locker")

    reconnected.containers.pop(1, None)
    reconnected.send(use_item((0xFFFF, 0x40, 0), 3502, 0, 1))
    pump_until(clients, lambda: 1 in reconnected.containers, "reconnected chest")

    print(f"  Depot items after reconnect: {reconnected.containers[1]['items']}")
    require(any(it[0] == 3147 for it in reconnected.containers[1]["items"]),
            "Depot items did NOT persist across player logout/reconnect!")
    print("  Depot contents successfully persisted across session reconnect.")
    return reconnected


def test_trade(client1, client2, clients):
    print("\n--- 13. Testing Player-to-Player Trade ---")
    safe_teleport(client1, clients, (32095, 32205, 7))
    safe_teleport(client2, clients, (32096, 32205, 7))
    drain(clients, max_time=0.3)

    ensure_backpack(client1, clients, window_id=0)
    ensure_backpack(client2, clients, window_id=0)

    send_words(client1, "/give 3264 1")  # sword
    send_words(client2, "/give 3147 1")  # blank rune
    time.sleep(0.2)
    drain(clients, max_time=0.3)

    sword_slot = next(idx for idx, it in enumerate(client1.containers[0]["items"]) if it[0] == 3264)
    rune_slot = next(idx for idx, it in enumerate(client2.containers[0]["items"]) if it[0] == 3147)

    # 1. Client 1 requests trade with Client 2 offering sword
    print("  Client 1 initiating trade offering sword...")
    client1.trade_own = None
    client2.trade_counterpart = None
    client1.send(b"\x7D" + struct.pack("<HHBHBI", 0xFFFF, 0x40, sword_slot, 3264, 0, client2.player_id))
    pump_until(clients, lambda: client1.trade_own and client2.trade_counterpart, "trade initiated")
    require(client1.trade_own["partner"] == client2.name, f"Expected partner {client2.name}")
    require(client2.trade_counterpart["partner"] == client1.name, f"Expected partner {client1.name}")
    require(client1.trade_own["items"][0][0] == 3264, "Expected sword offer")
    require(client2.trade_counterpart["items"][0][0] == 3264, "Counterpart expected sword")
    print("  Trade window opened on both clients with sword offer.")

    # 2. Client 2 inspects offered item (Trade Look 0x7E)
    print("  Client 2 inspecting sword offer with Trade Look...")
    client2.text_messages.clear()
    client2.send(b"\x7E" + struct.pack("<BB", 1, 0))  # counterpart 1, index 0
    pump_until(clients, lambda: any("sword" in m[1].lower() for m in client2.text_messages), "trade look description")
    print(f"  Client 2 received description: {client2.text_messages[-1][1]}")

    # 3. Client 2 offers blank rune in return
    print("  Client 2 offering blank rune...")
    client2.trade_own = None
    client1.trade_counterpart = None
    client2.send(b"\x7D" + struct.pack("<HHBHBI", 0xFFFF, 0x40, rune_slot, 3147, 0, client1.player_id))
    pump_until(clients, lambda: client2.trade_own and client1.trade_counterpart and
               any(it[0] == 3147 for it in client1.trade_counterpart["items"]),
               "blank rune offer on both clients")
    print("  Client 2 blank rune offer displayed in trade window.")

    # 4. Client 1 accepts trade
    print("  Client 1 accepts trade (single accept)...")
    client1.trade_closed = False
    client2.trade_closed = False
    client1.send(b"\x7F")
    pump_for(clients, 0.2)
    require(not client1.trade_closed and not client2.trade_closed,
            "Trade must not finish until BOTH players accept!")
    print("  Trade remains active after single accept.")

    # 5. Client 2 accepts trade -> complete swap
    print("  Client 2 accepts trade -> dual accept swap...")
    client2.send(b"\x7F")
    pump_until(clients, lambda: client1.trade_closed and client2.trade_closed, "trade closed")
    pump_for(clients, 0.3)

    # Verify items swapped
    c1_has_rune = any(it[0] == 3147 for it in client1.containers[0]["items"])
    c2_has_sword = any(it[0] == 3264 for it in client2.containers[0]["items"])
    print(f"  Client 1 items: {client1.containers[0]['items']}")
    print(f"  Client 2 items: {client2.containers[0]['items']}")
    require(c1_has_rune, "Client 1 did NOT receive the blank rune!")
    require(c2_has_sword, "Client 2 did NOT receive the sword!")
    print("  Dual accept successfully executed atomic swap of sword and blank rune!")

    # 6. Test Trade Cancel (0x80)
    print("  Testing trade cancel (0x80)...")
    client1.trade_closed = False
    client2.trade_closed = False
    new_rune_slot = next(idx for idx, it in enumerate(client1.containers[0]["items"]) if it[0] == 3147)
    client1.send(b"\x7D" + struct.pack("<HHBHBI", 0xFFFF, 0x40, new_rune_slot, 3147, 0, client2.player_id))
    pump_until(clients, lambda: client1.trade_own and client2.trade_counterpart, "trade re-opened")

    client2.send(b"\x80")  # cancel
    pump_until(clients, lambda: client1.trade_closed and client2.trade_closed, "trade cancelled")
    print("  Trade cancel closed trade on both clients.")

    # 7. Test Distance Auto-Cancel
    print("  Testing trade auto-cancel on walking away...")
    client1.trade_closed = False
    client2.trade_closed = False
    client1.send(b"\x7D" + struct.pack("<HHBHBI", 0xFFFF, 0x40, new_rune_slot, 3147, 0, client2.player_id))
    pump_until(clients, lambda: client1.trade_own and client2.trade_counterpart, "trade re-opened for distance test")

    safe_teleport(client1, clients, (client1.pos[0] + 5, client1.pos[1], client1.pos[2]))
    pump_until(clients, lambda: client1.trade_closed and client2.trade_closed, "trade distance auto-closed")
    print("  Trade auto-cancelled when players separated.")


def test_channels_and_private(client1, client2, clients):
    print("\n--- 14. Testing Chat Channels & Private Messages ---")
    drain(clients, max_time=0.2)

    # 1. Request Channels List (0x97)
    print("  Requesting channel list (0x97)...")
    client1.channels_list = []
    client1.send(b"\x97")
    pump_until(clients, lambda: len(client1.channels_list) >= 4, "channels list received")
    channel_names = [name for _, name in client1.channels_list]
    print(f"  Received channels: {client1.channels_list}")
    require("Game-Chat" in channel_names, "Missing Game-Chat channel")
    require("Help" in channel_names, "Missing Help channel")
    require("Trade" in channel_names, "Missing Trade channel")
    require("RL-Chat" in channel_names, "Missing RL-Chat channel")
    require(client1.channels_list[0] == (0xFFFF, "Private Chat Channel"),
            "Private Chat Channel entry must come first")

    # 2. Join Game-Chat channel (0x98)
    print("  Joining Game-Chat channel (id=4) on Client 1 and Client 2...")
    client1.send(b"\x98" + struct.pack("<H", 4))
    client2.send(b"\x98" + struct.pack("<H", 4))
    pump_until(clients, lambda: 4 in client1.open_channels and 4 in client2.open_channels, "channel 4 open")
    print("  Both clients joined Game-Chat.")

    # 3. Send message in Game-Chat (talktype 0x05)
    print("  Sending message to Game-Chat from Client 1...")
    chat_text = "Greetings RealOTS world from Client 1!"
    client2.speech.clear()
    client1.send(b"\x96\x05" + struct.pack("<H", 4) + pack_string(chat_text))
    pump_until(clients, lambda: any(chat_text in sp[3] and sp[1] == client1.name for sp in client2.speech),
               "client 2 receives channel chat")
    print(f"  Client 2 successfully received channel message: '{chat_text}'")

    # 4. Client 2 leaves channel (0x99) and verify no longer receives channel messages
    print("  Client 2 leaving Game-Chat (0x99)...")
    client2.send(b"\x99" + struct.pack("<H", 4))
    client2.open_channels.pop(4, None)
    time.sleep(0.1)

    chat_text_2 = "Is anyone there?"
    client2.speech.clear()
    client1.send(b"\x96\x05" + struct.pack("<H", 4) + pack_string(chat_text_2))
    pump_for(clients, 0.4)
    require(not any(chat_text_2 in sp[3] for sp in client2.speech),
            "Client 2 received channel message after closing channel!")
    print("  Client 2 correctly stopped receiving channel broadcasts.")

    # 5. Open Private Log (0x9A)
    print("  Opening private message tab for Client 2 (0x9A)...")
    client1.private_logs.clear()
    client1.send(b"\x9A" + pack_string(client2.name))
    pump_until(clients, lambda: client2.name in client1.private_logs, "private log open reply")
    print(f"  Private log opened for {client2.name}.")

    # 6. Send private message to online player (talktype 0x04)
    print("  Client 1 sending private message to Client 2...")
    pm_text = "This is a private whisper!"
    client2.speech.clear()
    client1.send(b"\x96\x04" + pack_string(client2.name) + pack_string(pm_text))
    pump_until(clients, lambda: any(pm_text in sp[3] and sp[1] == client1.name and sp[2] == 0x04 for sp in client2.speech),
               "client 2 receives private message")
    print(f"  Client 2 successfully received PM from {client1.name}: '{pm_text}'")

    # 7. Send private message to offline player -> expect failure message
    print("  Client 1 sending private message to offline player...")
    client1.text_messages.clear()
    client1.send(b"\x96\x04" + pack_string("NonExistentPlayerXYZ") + pack_string("Hello?"))
    pump_until(clients, lambda: any("A player with this name is not online." in m[1] for m in client1.text_messages),
               "offline player error message")
    print("  Received expected offline failure message: 'A player with this name is not online.'")


def main():
    clients = []
    try:
        print("Connecting Client 1 (Test)...")
        client1 = MapInteractionClient(HOST)
        client1.connect()
        clients.append(client1)

        print("Connecting Client 2 (Test2)...")
        client2 = ProtocolClient(HOST, *ACCOUNTS[1])
        client2.connect()
        clients.append(client2)

        pump_until(clients, lambda: client1.player_id and client2.player_id, "both clients connected")
        drain(clients, max_time=0.5)

        # Test Feature 11: Depots & Lockers
        client1 = test_depots(client1, clients)

        # Test Feature 13: Player-to-Player Trade
        test_trade(client1, client2, clients)

        # Test Feature 14: Chat Channels & Private Messages
        test_channels_and_private(client1, client2, clients)

        print("\n==============================================")
        print("ALL BATCH 4 TESTS PASSED SUCCESSFULLY! (100%)")
        print("==============================================")
    finally:
        for c in clients:
            try:
                c.close()
            except Exception:
                pass


if __name__ == "__main__":
    main()
