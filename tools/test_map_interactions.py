#!/usr/bin/env python3
"""Integration coverage for original-map item interactions.

The server must already be running with the bundled ``realots-map`` selected.
This test intentionally uses a fresh server world: harvesting the blueberry
bush creates a one-hour runtime transformation.

Usage:
    test_map_interactions.py [host]

The default host and account match the other protocol integration tests.
"""
import os
import socket
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import move_thing, pack_string, read_item, use_item  # noqa: E402
from test_login import read_string  # noqa: E402
from test_multiplayer import (  # noqa: E402
    ProtocolClient,
    TestFailure,
    drain,
    look_at,
    open_backpack,
    pump_until,
    require,
    send_words,
)


ACCOUNT = 1234
PASSWORD = "1234"
CHARACTER = "Test"
CREATURE_ID = 0x10000001

SIGN_POS = (32099, 32200, 7)
SIGN_APPROACH = (32099, 32201, 7)
SIGN_TEXT = "Royal Tibian Adventurers Academy"

LAMP_POS = (32100, 32206, 7)
LAMP_APPROACH = (32100, 32205, 7)

BUSH_POS = (32100, 32210, 7)
BUSH_APPROACH = (32099, 32210, 7)

GRATE_POS = (32097, 32205, 7)
LADDER_POS = (32097, 32205, 8)
LADDER_EXIT = (32097, 32206, 7)

# Collision movements below come directly from the original moveuse.dat.
# Trapdoor 411 drops onto its ladder; stair 1958 moves north and one floor up.
TRAPDOOR_APPROACH = (32103, 32202, 5)
TRAPDOOR_POS = (32103, 32201, 5)
TRAPDOOR_EXIT = (32103, 32201, 6)

STAIR_APPROACH = (32091, 32169, 7)
STAIR_POS = (32091, 32168, 7)
STAIR_EXIT = (32091, 32167, 6)

# The sign beside this dirt tile explicitly describes it as a rope spot.
# Ground 386 lifts the player to (x, y + 1, z - 1), whose tile is ground 354.
ROPE_APPROACH = (32104, 32171, 9)
ROPE_SPOT = (32104, 32170, 9)
ROPE_EXIT = (32104, 32171, 8)

RAT_BRIDGE_EAST_LEVER = (32104, 32204, 8)
RAT_BRIDGE_EAST_APPROACH = (32103, 32204, 8)
RAT_BRIDGE_WEST_LEVER = (32098, 32204, 8)
RAT_BRIDGE_WEST_APPROACH = (32098, 32205, 8)
RAT_BRIDGE_TILES = ((32100, 32205, 8), (32101, 32205, 8))
RAT_BRIDGE_EVICTION = (32102, 32205, 8)
RAT_BRIDGE_OCCUPANT_EXIT = (32103, 32205, 8)


class MapInteractionClient(ProtocolClient):
    """ProtocolClient with strict decoding for server text window 0x96."""

    def __init__(self, host):
        ProtocolClient.__init__(
            self, host, ACCOUNT, PASSWORD, CHARACTER, CREATURE_ID
        )
        self.text_windows = []

    def parse(self, body):
        # send_map_text_window emits its own frame. Supporting a suffix keeps
        # this decoder correct if another server opcode is appended later.
        if body and body[0] == 0x96:
            pos = 1
            require(len(body) >= 7, "truncated text-window header")
            (window_id,) = struct.unpack_from("<I", body, pos)
            pos += 4
            item, pos = read_item(body, pos)
            require(pos + 2 <= len(body), "truncated text-window maximum")
            (maximum,) = struct.unpack_from("<H", body, pos)
            pos += 2
            text, pos = read_string(body, pos)
            writer, pos = read_string(body, pos)
            self.text_windows.append({
                "id": window_id,
                "item": item,
                "maximum": maximum,
                "text": text,
                "writer": writer,
            })
            if pos < len(body):
                self.parse(body[pos:])
            return
        ProtocolClient.parse(self, body)


def use_item_ex(from_pos, source_id, source_stack,
                to_pos, target_id, target_stack):
    """Build client opcode 0x83 using its complete 7.7 wire layout."""
    return b"\x83" + struct.pack(
        "<HHBHBHHBHB",
        from_pos[0], from_pos[1], from_pos[2], source_id, source_stack,
        to_pos[0], to_pos[1], to_pos[2], target_id, target_stack,
    )


def item_stack(client, tile_pos, item_id):
    """Return the real composed stack position received from the server."""
    things = client.tile_things.get(tile_pos)
    require(things is not None, "tile %r was not present in the map" % (tile_pos,))
    matches = [
        index for index, thing in enumerate(things)
        if thing[0] == "item" and thing[1] == item_id
    ]
    require(len(matches) == 1,
            "tile %r has %d instances of item %d: %r" %
            (tile_pos, len(matches), item_id, things))
    return matches[0]


def tile_item_subtypes(client, tile_pos, item_id):
    return [
        thing[2] for thing in client.tile_things.get(tile_pos, [])
        if thing[0] == "item" and thing[1] == item_id
    ]


def teleport(client, clients, destination):
    previous = client.pos
    require(previous != destination,
            "test route attempted a no-op teleport to %r" % (destination,))
    send_words(client, "/tp %d %d %d" % destination)
    pump_until(
        clients,
        lambda: client.pos == destination,
        "teleport from %r to %r" % (previous, destination),
        timeout=5.0,
    )
    drain(clients, max_time=0.5)


def test_sign(client, clients):
    print("map text: LOOK at the Rookgaard academy sign")
    teleport(client, clients, SIGN_APPROACH)
    require(item_stack(client, SIGN_POS, 2012) >= 0,
            "academy sign is missing")
    before = len(client.text_messages)
    client.send(look_at(SIGN_POS, item_stack(client, SIGN_POS, 2012), 2012))
    pump_until(
        clients,
        lambda: len(client.text_messages) > before,
        "academy sign look text",
        timeout=5.0,
    )
    expected = (0x16, "You see a sign.\nYou read: " + SIGN_TEXT)
    require(client.text_messages[-1] == expected,
            "academy sign look text is %r" %
            (client.text_messages[-1],))


def test_lamp(client, clients):
    print("map transform: switch street lamp 2109 to 2108")
    teleport(client, clients, LAMP_APPROACH)
    require(tile_item_subtypes(client, LAMP_POS, 2109) == [0],
            "fixture did not start with lit lamp 2109: %r" %
            (client.tile_things.get(LAMP_POS),))
    client.send(use_item(
        LAMP_POS, 2109, item_stack(client, LAMP_POS, 2109), 0
    ))
    pump_until(
        clients,
        lambda: (tile_item_subtypes(client, LAMP_POS, 2108) == [0] and
                 not tile_item_subtypes(client, LAMP_POS, 2109)),
        "street lamp toggle to 2108",
        timeout=5.0,
    )

    # Restore this fixture so the lamp portion can be rerun on the same server.
    client.send(use_item(
        LAMP_POS, 2108, item_stack(client, LAMP_POS, 2108), 0
    ))
    pump_until(
        clients,
        lambda: (tile_item_subtypes(client, LAMP_POS, 2109) == [0] and
                 not tile_item_subtypes(client, LAMP_POS, 2108)),
        "street lamp fixture restoration",
        timeout=5.0,
    )


def test_blueberries(client, clients):
    print("map transform: harvest and eat one of three floor blueberries")
    teleport(client, clients, BUSH_APPROACH)
    require(tile_item_subtypes(client, BUSH_POS, 3699) == [0],
            "fixture did not start with harvestable bush 3699: %r" %
            (client.tile_things.get(BUSH_POS),))
    require(not tile_item_subtypes(client, BUSH_POS, 3588),
            "fixture already contains blueberries")
    client.send(use_item(
        BUSH_POS, 3699, item_stack(client, BUSH_POS, 3699), 0
    ))
    pump_until(
        clients,
        lambda: (tile_item_subtypes(client, BUSH_POS, 3700) == [0] and
                 not tile_item_subtypes(client, BUSH_POS, 3699) and
                 tile_item_subtypes(client, BUSH_POS, 3588) == [3]),
        "blueberry bush transform and berry stack",
        timeout=5.0,
    )
    before_speech = len(client.speech)
    client.send(use_item(
        BUSH_POS, 3588, item_stack(client, BUSH_POS, 3588), 0
    ))
    pump_until(
        clients,
        lambda: (tile_item_subtypes(client, BUSH_POS, 3588) == [2] and
                 len(client.speech) > before_speech),
        "floor blueberry consumption",
        timeout=5.0,
    )
    require(client.speech[-1][1:] == (CHARACTER, 0x10, "Munch."),
            "floor blueberry used wrong eating speech: %r" %
            (client.speech[-1],))


def test_grate_and_ladder(client, clients):
    print("map movement: grate down and ladder back up")
    teleport(client, clients, GRATE_POS)
    client.send(use_item(
        GRATE_POS, 435, item_stack(client, GRATE_POS, 435), 0
    ))
    pump_until(
        clients,
        lambda: client.pos == LADDER_POS,
        "sewer grate descent",
        timeout=5.0,
    )
    drain(clients, max_time=0.5)

    client.send(use_item(
        LADDER_POS, 1948, item_stack(client, LADDER_POS, 1948), 0
    ))
    pump_until(
        clients,
        lambda: client.pos == LADDER_EXIT,
        "ladder ascent",
        timeout=5.0,
    )


def test_collision_floor_changes(client, clients):
    print("map collision movement: trapdoor down and wooden stairs up")
    teleport(client, clients, TRAPDOOR_APPROACH)
    require(item_stack(client, TRAPDOOR_POS, 411) >= 0,
            "classic ladder-down trapdoor 411 is missing")
    client.send(b"\x65")                 # north, onto trapdoor 411
    pump_until(
        clients,
        lambda: client.pos == TRAPDOOR_EXIT,
        "moveuse.dat trapdoor descent",
        timeout=5.0,
    )
    drain(clients, max_time=0.5)

    teleport(client, clients, STAIR_APPROACH)
    require(item_stack(client, STAIR_POS, 1958) >= 0,
            "classic wooden stair 1958 is missing")
    client.send(b"\x65")                 # north, onto stair 1958
    pump_until(
        clients,
        lambda: client.pos == STAIR_EXIT,
        "moveuse.dat wooden stair ascent",
        timeout=5.0,
    )


def rat_bridge_is_open(client):
    return (
        tile_item_subtypes(client, RAT_BRIDGE_EAST_LEVER, 2773) == [0] and
        tile_item_subtypes(client, RAT_BRIDGE_WEST_LEVER, 2773) == [0] and
        all(tile_item_subtypes(client, pos, 1771) == [0]
            for pos in RAT_BRIDGE_TILES) and
        not tile_item_subtypes(client, RAT_BRIDGE_TILES[0], 622) and
        not tile_item_subtypes(client, RAT_BRIDGE_TILES[1], 622) and
        not tile_item_subtypes(client, RAT_BRIDGE_TILES[0], 4788) and
        not tile_item_subtypes(client, RAT_BRIDGE_TILES[1], 4786)
    )


def rat_bridge_is_closed(client):
    return (
        tile_item_subtypes(client, RAT_BRIDGE_EAST_LEVER, 2772) == [0] and
        tile_item_subtypes(client, RAT_BRIDGE_WEST_LEVER, 2772) == [0] and
        tile_item_subtypes(client, RAT_BRIDGE_TILES[0], 622) == [0] and
        tile_item_subtypes(client, RAT_BRIDGE_TILES[1], 622) == [0] and
        tile_item_subtypes(client, RAT_BRIDGE_TILES[0], 4788) == [0] and
        tile_item_subtypes(client, RAT_BRIDGE_TILES[1], 4786) == [0] and
        not tile_item_subtypes(client, RAT_BRIDGE_TILES[0], 1771) and
        not tile_item_subtypes(client, RAT_BRIDGE_TILES[1], 1771)
    )


def test_rookgaard_rat_bridge(client, occupant, clients):
    print("map action: synchronized Rookgaard rat bridge and safe close")
    teleport(client, clients, RAT_BRIDGE_EAST_APPROACH)
    require(rat_bridge_is_closed(client),
            "rat bridge did not start in its source-map state")

    client.send(use_item(
        RAT_BRIDGE_EAST_LEVER, 2772,
        item_stack(client, RAT_BRIDGE_EAST_LEVER, 2772), 0
    ))
    pump_until(clients, lambda: rat_bridge_is_open(client),
               "opening the rat bridge from its east lever", timeout=5.0)

    # Put both a creature and a mutable floor item above the drawbridges.
    # moveuse.dat's close rule must move both to the common safe tile before
    # restoring the unpassable water.
    backpack = open_backpack(client, clients)
    require((3003, 0) in backpack["items"],
            "starter rope is missing for the bridge evacuation check")
    teleport(client, clients, RAT_BRIDGE_EVICTION)
    rope_index = client.containers[0]["items"].index((3003, 0))
    client.send(move_thing(
        (0xFFFF, 0x40, rope_index), 3003, 0,
        RAT_BRIDGE_TILES[1], 1
    ))
    pump_until(
        clients,
        lambda: (not tile_item_subtypes(client, RAT_BRIDGE_EVICTION, 3003) and
                 tile_item_subtypes(client, RAT_BRIDGE_TILES[1], 3003) == [0] and
                 (3003, 0) not in client.containers[0]["items"]),
        "placing a runtime item on the open bridge",
        timeout=5.0,
    )
    teleport(occupant, clients, RAT_BRIDGE_TILES[0])
    teleport(client, clients, RAT_BRIDGE_WEST_APPROACH)

    client.send(use_item(
        RAT_BRIDGE_WEST_LEVER, 2773,
        item_stack(client, RAT_BRIDGE_WEST_LEVER, 2773), 0
    ))
    pump_until(
        clients,
        lambda: (rat_bridge_is_closed(client) and
                 occupant.pos == RAT_BRIDGE_EVICTION and
                 tile_item_subtypes(client, RAT_BRIDGE_EVICTION, 3003) == [0] and
                 not tile_item_subtypes(client, RAT_BRIDGE_TILES[1], 3003)),
        "closing the rat bridge with creature/item evacuation",
        timeout=5.0,
    )

    # Restore the starter rope so the independent rope-spot test remains
    # order-independent.
    teleport(occupant, clients, RAT_BRIDGE_OCCUPANT_EXIT)
    teleport(client, clients, RAT_BRIDGE_EVICTION)
    client.send(move_thing(
        RAT_BRIDGE_EVICTION, 3003,
        item_stack(client, RAT_BRIDGE_EVICTION, 3003),
        (0xFFFF, 0x40, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: ((3003, 0) in client.containers[0]["items"] and
                 not tile_item_subtypes(client, RAT_BRIDGE_EVICTION, 3003)),
        "restoring the evacuated rope to the backpack",
        timeout=5.0,
    )

    # Exercise the opposite pair direction and return the global fixture to
    # its original closed state, making this test repeatable after a restart.
    teleport(client, clients, RAT_BRIDGE_WEST_APPROACH)
    client.send(use_item(
        RAT_BRIDGE_WEST_LEVER, 2772,
        item_stack(client, RAT_BRIDGE_WEST_LEVER, 2772), 0
    ))
    pump_until(clients, lambda: rat_bridge_is_open(client),
               "reopening the rat bridge from its west lever", timeout=5.0)
    teleport(client, clients, RAT_BRIDGE_EAST_APPROACH)
    client.send(use_item(
        RAT_BRIDGE_EAST_LEVER, 2773,
        item_stack(client, RAT_BRIDGE_EAST_LEVER, 2773), 0
    ))
    pump_until(clients, lambda: rat_bridge_is_closed(client),
               "restoring the closed rat bridge fixture", timeout=5.0)


def test_rope(client, clients):
    print("map movement: use inventory rope on ground 386")
    backpack = open_backpack(client, clients)
    require((3003, 0) in backpack["items"],
            "starter rope is missing from the backpack")
    teleport(client, clients, ROPE_APPROACH)

    rope_items = client.containers.get(0, {}).get("items", [])
    require((3003, 0) in rope_items,
            "open backpack lost the rope after teleport")
    rope_index = rope_items.index((3003, 0))
    target_stack = item_stack(client, ROPE_SPOT, 386)
    client.send(use_item_ex(
        (0xFFFF, 0x40, rope_index), 3003, 0,
        ROPE_SPOT, 386, target_stack,
    ))
    pump_until(
        clients,
        lambda: client.pos == ROPE_EXIT,
        "rope-spot ascent",
        timeout=5.0,
    )
    require((3003, 0) in client.containers.get(0, {}).get("items", []),
            "rope was consumed by rope-spot use")


def run(host):
    client = MapInteractionClient(host)
    occupant = ProtocolClient(host, 1235, "1235", "Test2", 0x10000002)
    clients = [client, occupant]
    try:
        print("game login: %s (%d)" % (CHARACTER, ACCOUNT))
        client.connect()
        occupant.connect()
        pump_until(
            clients,
            lambda: (client.player_id == CREATURE_ID and
                      client.pos is not None and client.stats is not None and
                      len(client.inventory) == 10 and
                      occupant.player_id == occupant.expected_id and
                      occupant.pos is not None),
            "initial game state",
            timeout=8.0,
        )
        drain(clients)

        test_sign(client, clients)
        test_lamp(client, clients)
        test_blueberries(client, clients)
        test_grate_and_ladder(client, clients)
        test_collision_floor_changes(client, clients)
        test_rookgaard_rat_bridge(client, occupant, clients)
        test_rope(client, clients)
        print("PASS: text, lamps, floor food, map-driven stairs/ladders, "
              "rat bridge and rope")
        return 0
    finally:
        for connected in clients:
            if not connected.closed:
                try:
                    connected.send(b"\x14")
                except (ConnectionError, OSError, TestFailure):
                    pass
            connected.close()


def main(argv):
    host = argv[1] if len(argv) > 1 else "192.168.0.213"
    try:
        return run(host)
    except (TestFailure, ConnectionError, OSError, socket.timeout) as exc:
        print("FAIL: %s" % exc)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
