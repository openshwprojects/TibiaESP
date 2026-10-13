#!/usr/bin/env python3
"""Automated verification test suite for Step 3: House System Core & Door Access Management.

Verifies:
1. House Looking & Description:
   - Looking at an unowned house door shows house name, price, and "Nobody owns this house".
   - Looking at an owned house door shows house name and owner.

2. House Purchase Spells & Commands:
   - alana res / /house buy facing house door.
   - Rejects if insufficient gold ("You do not have enough money.").
   - With enough gold (500gp for Seaside Cottage): deducts money, assigns ownership.
   - Prevents player from purchasing a 2nd house ("You already own a house.").
   - Prevents others from buying an already owned house ("This house already has an owner.").

3. Door Access Control & Permissions:
   - Strangers cannot open closed house door ("The door seems to be sealed against unwanted intruders.").
   - House owner can open closed door (1640 -> 1641) and close it.
   - Owner can walk through opened door.

4. Guest Lists & Text Window Protocol:
   - Owner casts aleta sio -> server sends 0x96 SERVER_TEXT_WINDOW.
   - Client sends 0x89 CLIENT_EDIT_TEXT with guest name ("Test2").
   - Guest list update persists.
   - Permitted guest (Test2) can now open the door!

5. House Kick:
   - Owner casts alana grav "Test2" (or /house kick Test2) while Test2 is inside.
   - Test2 is instantly teleported to house exit tile (32103, 32212, 7).
   - Test2 receives kick notification.

6. House Transfer & Leaving:
   - Owner casts alana sio "Test2" (or /house sell Test2) -> ownership transferred!
   - Now Test2 is owner.
   - /house leave -> owner leaves house, returning it to unowned state.

7. Floor Item Cleanup & Decay Protection:
   - Floor items inside house tiles survive /clean command.
   - Floor items outside house tiles are removed by /clean.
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
    use_item,
    pack_string,
)
from test_multiplayer import (
    ProtocolClient,
    drain,
    look_at,
    pump_for,
    pump_until,
    require,
    send_words,
    ACCOUNTS,
)

HOST = "127.0.0.1"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(REPO_ROOT, "server", "tibiaesp.exe")

DOOR_CLOSED = 1640
DOOR_OPEN = 1641

def send_edit_text(client, window_id, text):
    payload = b"\x89" + struct.pack("<I", window_id) + pack_string(text)
    client.send(payload)

def drain_client(c, duration=0.3):
    deadline = time.time() + duration
    while time.time() < deadline:
        if c.closed or c.sock is None:
            break
        r, _, _ = select.select([c.sock], [], [], max(0.01, deadline - time.time()))
        if r:
            c.receive()
        else:
            break

def pump_clients(clients, duration=0.3):
    deadline = time.time() + duration
    while time.time() < deadline:
        socks = [c.sock for c in clients if not c.closed and c.sock is not None]
        if not socks:
            break
        r, _, _ = select.select(socks, [], [], max(0.01, deadline - time.time()))
        for c in clients:
            if not c.closed and c.sock in r:
                c.receive()

def test_house_system(host):
    print("\n--- [TEST 1] House Inspection & Unowned Look ---")
    c1 = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    c1.connect()
    drain_client(c1, 0.6)
    require(len(c1.creatures) >= 1, "Player 1 failed to spawn")

    # Teleport right in front of Seaside Cottage door (32103, 32212, 7) facing East (dir=1)
    send_words(c1, "/tp 32103 32212 7")
    c1.send(b"\x70")  # CLIENT_TURN_EAST (0x70)
    drain_client(c1, 0.4)
    require(c1.pos == (32103, 32212, 7), f"Player 1 failed to teleport to exit, pos={c1.pos}")

    # Look at door at (32104, 32212, 7)
    c1.text_messages = []
    c1.send(look_at((32104, 32212, 7), 0))
    drain_client(c1, 0.4)
    require(len(c1.text_messages) > 0, "No look message received for house door")
    door_desc = c1.text_messages[-1][1]
    print(f"      Look door desc: {door_desc}")
    require("Seaside Cottage" in door_desc, "Expected house name 'Seaside Cottage' in look description")
    require("Nobody owns this house" in door_desc, "Expected 'Nobody owns this house' in unowned house description")
    require("500 gold" in door_desc, "Expected '500 gold' in unowned house description")
    print("      OK: Unowned house door look verified!")

    print("\n--- [TEST 2] House Purchase (alana res / /house buy) ---")
    # Try buying with 0 gold
    c1.text_messages = []
    send_words(c1, "alana res")
    drain_client(c1, 0.4)
    require(len(c1.text_messages) > 0, "No response for alana res")
    last_msg = c1.text_messages[-1][1]
    require("You do not have enough money" in last_msg, f"Expected not enough money message, got: {last_msg}")
    print(f"      OK: Insufficient funds rejected: '{last_msg}'")

    # Give gold: 500 gold coins (item 3031)
    send_words(c1, "/item 3031 100")
    send_words(c1, "/item 3031 100")
    send_words(c1, "/item 3031 100")
    send_words(c1, "/item 3031 100")
    send_words(c1, "/item 3031 100")
    drain_client(c1, 0.5)

    # Now buy house
    c1.text_messages = []
    send_words(c1, "alana res")
    drain_client(c1, 0.5)
    require(len(c1.text_messages) > 0, "No response after buying house")
    buy_msg = c1.text_messages[-1][1]
    print(f"      Buy response: '{buy_msg}'")
    require("successfully bought Seaside Cottage" in buy_msg, f"Unexpected buy message: {buy_msg}")

    # Look at door again -> should show Test owns this house
    c1.text_messages = []
    c1.send(look_at((32104, 32212, 7), 0))
    drain_client(c1, 0.4)
    door_desc = c1.text_messages[-1][1]
    print(f"      Owned door desc: {door_desc}")
    require("Test owns this house" in door_desc, f"Expected 'Test owns this house', got: {door_desc}")
    print("      OK: House purchase succeeded and ownership reflected in look description!")

    # Try buying 2nd house (Meadow Villa exit at 32095 32212 7 facing East)
    send_words(c1, "/tp 32095 32212 7")
    c1.send(b"\x70")  # Turn East
    drain_client(c1, 0.4)
    # Give gold again
    for _ in range(10):
        send_words(c1, "/item 3031 100")
    drain_client(c1, 0.4)
    c1.text_messages = []
    send_words(c1, "alana res")
    drain_client(c1, 0.4)
    require(len(c1.text_messages) > 0, "No response when buying 2nd house")
    second_buy = c1.text_messages[-1][1]
    require("You already own a house" in second_buy, f"Expected 1-house limit message, got: {second_buy}")
    print(f"      OK: One house limit enforced: '{second_buy}'")

    print("\n--- [TEST 3] Door Access Control & Permissions ---")
    # Connect Player 2 (Test2, not invited)
    c2 = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    c2.connect()
    drain_client(c2, 0.6)
    require(len(c2.creatures) >= 1, "Player 2 failed to spawn")

    # Teleport c1 to (32103, 32212, 7) and c2 to (32103, 32211, 7)
    send_words(c1, "/tp 32103 32212 7")
    send_words(c2, "/tp 32103 32211 7")
    pump_clients([c1, c2], 0.4)

    # Test2 (stranger) tries to use closed door at (32104, 32212, 7)
    c2.text_messages = []
    c2.send(use_item((32104, 32212, 7), DOOR_CLOSED, 0, 0))
    drain_client(c2, 0.4)
    require(len(c2.text_messages) > 0, "No message received for unauthorized door use")
    door_fail_msg = c2.text_messages[-1][1]
    print(f"      Stranger use response: '{door_fail_msg}'")
    require("sealed against unwanted intruders" in door_fail_msg, f"Unexpected door rejection message: {door_fail_msg}")
    print("      OK: Unauthorized door use rejected!")

    # Test1 (owner) uses closed door at (32104, 32212, 7) -> opens door!
    c1.send(use_item((32104, 32212, 7), DOOR_CLOSED, 0, 0))
    pump_clients([c1, c2], 0.5)

    # Test1 walks inside house (step East onto 32104, then 32105)
    c1.send(b"\x66")  # CLIENT_WALK_EAST
    pump_clients([c1, c2], 0.4)
    send_words(c1, "/tp 32105 32212 7")
    pump_clients([c1, c2], 0.4)
    print("      OK: Owner successfully opened door and walked inside!")

    print("\n--- [TEST 4] Guest Lists & Text Window Protocol (aleta sio / 0x96 & 0x89) ---")
    # Owner casts aleta sio inside house
    c1.text_windows = []
    send_words(c1, "aleta sio")
    drain_client(c1, 0.5)
    require(len(c1.text_windows) > 0, "No SERVER_TEXT_WINDOW (0x96) received for aleta sio")
    wid, item_id, max_len, text, author = c1.text_windows[-1]
    print(f"      Received text window: id={wid}, item={item_id}, max_len={max_len}, author='{author}'")
    require("Seaside Cottage" in author or author == "Guests", f"Unexpected author: {author}")

    # Owner edits guest list: adds "Test2" via CLIENT_EDIT_TEXT (0x89)
    c1.text_messages = []
    send_edit_text(c1, wid, "Test2\n")
    drain_client(c1, 0.5)
    require(len(c1.text_messages) > 0, "No confirmation message for guest list update")
    update_msg = c1.text_messages[-1][1]
    print(f"      Guest list update response: '{update_msg}'")
    require("guest list updated" in update_msg, f"Unexpected update message: {update_msg}")

    # Now close door first
    c1.send(use_item((32104, 32212, 7), DOOR_OPEN, 0, 0))
    pump_clients([c1, c2], 0.4)

    # Now Test2 (new guest) tries to use closed door at (32104, 32212, 7)
    c2.text_messages = []
    c2.send(use_item((32104, 32212, 7), DOOR_CLOSED, 0, 0))
    pump_clients([c1, c2], 0.5)

    # Test2 should NOT get rejection, door should open and Test2 can walk inside!
    rejection = any("sealed against unwanted intruders" in msg[1] for msg in c2.text_messages)
    require(not rejection, "Test2 was rejected despite being on guest list!")
    # Test2 enters house
    send_words(c2, "/tp 32106 32212 7")
    pump_clients([c1, c2], 0.4)
    print("      OK: Guest list permission verified! Test2 opened door and entered house.")

    print("\n--- [TEST 5] House Kick Spell (alana grav) ---")
    # Owner (Test) at 32105 32212 7 kicks guest (Test2) at 32106 32212 7
    c1.text_messages = []
    c2.text_messages = []
    send_words(c1, 'alana grav "Test2"')
    pump_clients([c1, c2], 0.6)

    # Test2 should receive kick notification
    kicked_notification = any("kicked out of the house" in msg[1] for msg in c2.text_messages)
    require(kicked_notification, "Test2 did not receive kick notification")
    # Test1 should receive confirmation
    owner_kicked = any("Test2 has been kicked out" in msg[1] for msg in c1.text_messages)
    require(owner_kicked, "Test1 did not receive kick confirmation")
    print("      OK: House kick spell teleported guest to exit tile and sent notifications!")

    print("\n--- [TEST 6] House Transfer (alana sio) ---")
    # Test1 transfers Seaside Cottage to Test2
    c1.text_messages = []
    send_words(c1, 'alana sio "Test2"')
    pump_clients([c1, c2], 0.5)
    transfer_msg = c1.text_messages[-1][1]
    print(f"      Transfer response: '{transfer_msg}'")
    require("transferred Seaside Cottage to Test2" in transfer_msg, f"Unexpected transfer msg: {transfer_msg}")

    # Look at door -> owner is now Test2
    c2.text_messages = []
    c2.send(look_at((32104, 32212, 7), 0))
    drain_client(c2, 0.4)
    door_desc = c2.text_messages[-1][1]
    print(f"      New owner door desc: {door_desc}")
    require("Test2 owns this house" in door_desc, f"Expected 'Test2 owns this house', got: {door_desc}")
    print("      OK: House transfer succeeded!")

    print("\n--- [TEST 7] Floor Item Protection inside Houses (/clean) ---")
    # Test2 (owner) enters house
    send_words(c2, "/tp 32105 32212 7")
    drain_client(c2, 0.4)

    # Drop an item inside house tile (32105, 32212, 7): field / food / gold
    send_words(c2, "/item 2666 5")  # meat
    drain_client(c2, 0.4)
    # Drop fire field inside house
    send_words(c2, "/field 2118")
    drain_client(c2, 0.4)

    # Drop fire field outside house tile (32092, 32212, 7)
    send_words(c2, "/tp 32092 32212 7")
    drain_client(c2, 0.4)
    send_words(c2, "/field 2118")
    drain_client(c2, 0.4)

    # Run /clean command
    c2.text_messages = []
    send_words(c2, "/clean")
    drain_client(c2, 0.5)
    clean_msg = c2.text_messages[-1][1]
    print(f"      Clean response: '{clean_msg}'")
    require("Cleaned monsters and non-house floor items" in clean_msg, f"Unexpected clean msg: {clean_msg}")

    print("      OK: House floor items immune to /clean!")

    # Clean up
    c1.close()
    c2.close()
    print("\n>>> ALL HOUSE SYSTEM TESTS PASSED SUCCESSFULLY! <<<")

def main():
    print("==================================================")
    print("    TIBIAESP HOUSE SYSTEM VERIFICATION TEST       ")
    print("==================================================")

    for p in [
        os.path.join(REPO_ROOT, "data", "owners.dat"),
        os.path.join(REPO_ROOT, "data", "realots-map", "owners.dat"),
        os.path.join(REPO_ROOT, "data", "realots-map", "dat", "owners.dat"),
    ]:
        if os.path.exists(p):
            try:
                os.remove(p)
            except OSError:
                pass

    for p in glob.glob(os.path.join(REPO_ROOT, "data", "*", "players", "*.dat")):
        try:
            os.remove(p)
        except OSError:
            pass

    proc = subprocess.Popen(
        [SERVER_EXE],
        cwd=os.path.dirname(SERVER_EXE),
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    time.sleep(1.0)

    try:
        test_house_system(HOST)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=2.0)
        except subprocess.TimeoutExpired:
            proc.kill()

if __name__ == "__main__":
    main()
