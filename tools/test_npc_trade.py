#!/usr/bin/env python3
"""Integration regression test for NPC Buy/Sell trade system.

Tests native CipSoft .npc trade mechanics with Al Dee:
1. Greet Al Dee ("hi").
2. Inquire item to buy ("rapier") -> Topic=1 offer.
3. Confirm ("yes") -> Money deducted, item created in inventory.
4. Inquire item to sell ("sell rapier") -> Topic=2 offer.
5. Confirm ("yes") -> Item deleted from inventory, money created.
6. Buy multiple items ("2 torch") -> Topic=1 offer.
7. Confirm ("yes") -> Money deducted, 2 torches created.
8. Insufficient funds test ("100 rapier", "yes") -> Rejected with "Sorry, you do not have enough gold."
9. Insufficient items to sell test ("sell rapier", "yes") -> Rejected with "Sorry, you do not have one."
10. Say "bye" -> Farewell and NPC releases focus.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_multiplayer import ProtocolClient, pump_until, require, send_words, open_backpack, drain
from test_game import use_item

ALDEE_HOME = (32063, 32180, 7)
PLAYER_STAND = (32063, 32181, 7)


def wait_for_reply(client, start, expected_substring):
    pump_until(
        [client],
        lambda: any(
            speaker == "Al Dee" and talk_type == 0x01 and expected_substring in text
            for _, speaker, talk_type, text in client.speech[start:]
        ),
        "Al Dee reply containing %r" % expected_substring,
    )
    # Return the full matching line
    for _, speaker, talk_type, text in client.speech[start:]:
        if speaker == "Al Dee" and talk_type == 0x01 and expected_substring in text:
            return text
    return None


def count_container_item(client, item_id):
    total = 0
    for w_id, cont in client.containers.items():
        for item in cont.get("items", []):
            if item[0] == item_id:
                total += item[1] if item[1] > 0 else 1
    return total


def main():
    host = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
    client = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    try:
        client.connect()
        pump_until(
            [client],
            lambda: (client.player_id is not None and client.pos is not None and
                     client.stats is not None),
            "Test login",
        )
        print("Logged in at:", client.pos)

        if client.inventory.get(3) is None:
            send_words(client, "/give backpack 1")
            time.sleep(0.1)
            drain([client], max_time=0.2)
        send_words(client, "/give gold 100")
        time.sleep(0.1)
        drain([client], max_time=0.2)

        # Open backpack (slot 3) to view contents
        client.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
        pump_until([client], lambda: 0 in client.containers, "open backpack")
        initial_gold = count_container_item(client, 3031)
        print("Initial gold in backpack:", initial_gold)
        require(initial_gold >= 15, "Test requires at least 15 gold to test buying")

        # Teleport to Al Dee's shop
        send_words(client, "/tele %d %d %d" % PLAYER_STAND)
        pump_until([client], lambda: client.pos == PLAYER_STAND, "teleport to Al Dee")
        print("Teleported to Al Dee at:", client.pos)

        # 1. Greet Al Dee
        start = len(client.speech)
        send_words(client, "hi")
        reply = wait_for_reply(client, start, "Hello, hello, Test!")
        print("Al Dee greeted:", reply)

        # 2. Ask for rapier
        start = len(client.speech)
        send_words(client, "rapier")
        reply = wait_for_reply(client, start, "Do you want to buy a rapier for 15 gold?")
        print("Al Dee offered rapier:", reply)

        # 3. Confirm buy rapier
        gold_before = count_container_item(client, 3031)
        start = len(client.speech)
        send_words(client, "yes")
        reply = wait_for_reply(client, start, "Thank you. Here it is.")
        print("Al Dee completed purchase:", reply)

        pump_until(
            [client],
            lambda: count_container_item(client, 3272) >= 1 and
                    count_container_item(client, 3031) == gold_before - 15,
            "15 gold deducted and rapier received in backpack",
        )
        print("Inventory verified: Rapier received, 15 gold deducted! Current gold:", count_container_item(client, 3031))

        # 4. Sell rapier back to Al Dee
        start = len(client.speech)
        send_words(client, "sell rapier")
        reply = wait_for_reply(client, start, "Do you want to sell a rapier for 5 gold?")
        print("Al Dee offered to buy rapier:", reply)

        # 5. Confirm sell rapier
        gold_before = count_container_item(client, 3031)
        start = len(client.speech)
        send_words(client, "yes")
        reply = wait_for_reply(client, start, "Ok. Here is your money.")
        print("Al Dee completed sale:", reply)

        pump_until(
            [client],
            lambda: count_container_item(client, 3272) == 0 and
                    count_container_item(client, 3031) == gold_before + 5,
            "rapier removed and 5 gold received in backpack",
        )
        print("Inventory verified: Rapier sold, 5 gold added! Current gold:", count_container_item(client, 3031))

        # 6. Buy multiple items: 2 torches
        start = len(client.speech)
        send_words(client, "2 torch")
        reply = wait_for_reply(client, start, "Do you want to buy 2 torches for 4 gold?")
        print("Al Dee offered 2 torches:", reply)

        # 7. Confirm buy 2 torches
        gold_before = count_container_item(client, 3031)
        start = len(client.speech)
        send_words(client, "yes")
        reply = wait_for_reply(client, start, "Thank you. Here it is.")
        print("Al Dee completed multi-buy:", reply)

        pump_until(
            [client],
            lambda: count_container_item(client, 2920) >= 2 and
                    count_container_item(client, 3031) == gold_before - 4,
            "4 gold deducted and 2 torches received in backpack",
        )
        print("Inventory verified: 2 torches received, 4 gold deducted! Current gold:", count_container_item(client, 3031))

        # 8. Insufficient gold test: try to buy 100 rapiers for 1500 gold
        start = len(client.speech)
        send_words(client, "100 rapier")
        reply = wait_for_reply(client, start, "Do you want to buy 100 rapiers for 1500 gold?")
        print("Al Dee offered 100 rapiers:", reply)

        gold_before = count_container_item(client, 3031)
        start = len(client.speech)
        send_words(client, "yes")
        reply = wait_for_reply(client, start, "Sorry, you do not have enough gold.")
        print("Al Dee rejected due to insufficient gold:", reply)
        require(count_container_item(client, 3031) == gold_before, "Gold should not be deducted on failure")

        # 9. Insufficient items test: try to sell a rapier when player has 0 rapiers
        start = len(client.speech)
        send_words(client, "sell rapier")
        reply = wait_for_reply(client, start, "Do you want to sell a rapier for 5 gold?")
        print("Al Dee offered to buy rapier:", reply)

        gold_before = count_container_item(client, 3031)
        start = len(client.speech)
        send_words(client, "yes")
        reply = wait_for_reply(client, start, "Sorry, you do not have one.")
        print("Al Dee rejected due to not having the item:", reply)
        require(count_container_item(client, 3031) == gold_before, "Gold should not be added on failure")

        # 10. Say bye
        start = len(client.speech)
        send_words(client, "bye")
        reply = wait_for_reply(client, start, "Bye, bye.")
        print("Al Dee said farewell:", reply)

        print("\nALL NPC TRADE REGRESSION TESTS PASSED SUCCESSFULLY!")
        return 0
    finally:
        client.close()


if __name__ == "__main__":
    raise SystemExit(main())
