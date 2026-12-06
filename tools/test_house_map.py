#!/usr/bin/env python3
"""Verify normal maps never receive the synthetic desktop-test house doors."""

import os
from pathlib import Path
import struct
import sys

from test_game import use_item
from test_map_interactions import item_stack
from test_multiplayer import (
    ACCOUNTS, ProtocolClient, drain, look_at, pump_until, require, send_words,
)


TEMPLE = (32097, 32219, 7)
SYNTHETIC_DOORS = (
    ((32096, 32216, 7), (32095, 32216, 7)),
    ((32104, 32212, 7), (32103, 32212, 7)),
    ((32096, 32212, 7), (32095, 32212, 7)),
)
SYNTHETIC_NAMES = ("Harbour Haven", "Seaside Cottage", "Meadow Villa")
LEGACY_BACKPACK = (32097, 32218, 7)


def saved_item(item_id, subtype=0, contents=None):
    item = struct.pack("<HBHB", item_id, subtype, 0, contents is not None)
    if contents is not None:
        item += struct.pack("<B", len(contents)) + b"".join(contents)
    return item


def seed_legacy_house_items(state_root):
    """Write an old-format save exclusively into a new isolated test state."""
    entries = []
    for position, _ in SYNTHETIC_DOORS:
        for door in (1640, 1641):
            entries.append(struct.pack("<HHB", *position) + saved_item(door))
    contents = [saved_item(3035, 17), saved_item(2853, contents=[saved_item(3725, 7)])]
    entries.append(struct.pack("<HHB", *LEGACY_BACKPACK) +
                   saved_item(2854, contents=contents))
    players = Path(state_root) / "players"
    players.mkdir(exist_ok=True)
    with (players / "house_items.dat").open("xb") as output:
        output.write(b"TIBHSE01" + struct.pack("<H", len(entries)) + b"".join(entries))


def teleport(client, destination):
    if client.pos != destination:
        send_words(client, "/tp %d %d %d" % destination)
        pump_until([client], lambda: client.pos == destination,
                   "house-map inspection teleport to %r" % (destination,))
    drain([client])


def inspect(client, position):
    require(position in client.tile_things,
            "Inspected tile %r was not received" % (position,))
    start = len(client.text_messages)
    client.send(look_at(position, 0))
    pump_until([client], lambda: len(client.text_messages) > start,
               "house-map look response at %r" % (position,))
    return " ".join(text for _, text in client.text_messages[start:])


def check_saved_backpack(client):
    teleport(client, TEMPLE)
    stack = item_stack(client, LEGACY_BACKPACK, 2854)
    client.containers.pop(0, None)
    client.send(use_item(LEGACY_BACKPACK, 2854, stack, 0))
    pump_until([client], lambda: 0 in client.containers,
               "preserved legacy floor backpack")
    require(client.containers[0]["items"] == [(3035, 17), (2853, 0)],
            "Legacy backpack contents changed: %r" % client.containers[0])
    client.containers.pop(1, None)
    client.send(use_item((0xFFFF, 0x40, 1), 2853, 0, 1))
    pump_until([client], lambda: 1 in client.containers,
               "preserved nested legacy floor bag")
    require(client.containers[1]["items"] == [(3725, 7)],
            "Nested legacy contents were not preserved")


def run(host="127.0.0.1", expect_legacy_fixture=False):
    client = ProtocolClient(host, *ACCOUNTS[1])
    client.connect()
    try:
        pump_until([client], lambda: client.pos is not None and client.stats is not None,
                   "house-map test login", timeout=8)
        for position, approach in SYNTHETIC_DOORS:
            teleport(client, approach)
            require(not any(thing[0] == "item" and thing[1] in (1640, 1641)
                            for thing in client.tile_things.get(position, [])),
                    "Synthetic door still present at %r: %r" %
                    (position, client.tile_things.get(position)))
            description = inspect(client, position)
            require(not any(name in description for name in SYNTHETIC_NAMES),
                    "Synthetic house still owns map tile %r: %s" % (position, description))
        if expect_legacy_fixture:
            check_saved_backpack(client)
        if Path(os.environ.get("TIBIAESP_MAP_ROOT", "")).name.lower() == "espgard":
            teleport(client, (32103, 32173, 7))
            description = inspect(client, (32104, 32173, 7))
            require("Kingsgate Cottage 1" in description,
                    "Espgard's real house 1001 disappeared: %s" % description)
        teleport(client, TEMPLE)
        print("PASS: no synthetic temple houses/doors; legitimate map and saved items preserved")
        return 0
    finally:
        if not client.closed:
            try:
                client.send(b"\x14")
                pump_until([client], lambda: client.closed, "house-map logout")
            finally:
                client.close()


if __name__ == "__main__":
    sys.exit(run(sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1",
                 "--legacy-fixture" in sys.argv))
