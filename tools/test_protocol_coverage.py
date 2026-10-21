#!/usr/bin/env python3
"""Coverage of every Tibia 7.7 client command the CipSoft server dispatches.

The opcode list comes from the jump table in CipSoft's own 7.7 game server
(ReceiveData(TConnection*), wire opcode = table index + 0x14). Commands that
older suites never sent are exercised here end to end:

  0x97 CGetChannels      -> 0xAB with "Private Chat Channel" (0xFFFF) first
  0x98 CJoinChannel      -> 0xAC, CipSoft ids (4 Game-Chat ... 7 Help)
  0x99 CLeaveChannel     -> no further channel speech
  0x9A CPrivateChannel   -> 0xAD
  0xAA COpenChannel      -> 0xB2 "<name>'s Channel" (id 8 + slot)
  0xAB CInviteToChannel  -> invitation text, channel listed for the guest
  0xAC CExcludeFromChannel -> 0xB3 for the excluded member
  0x84 CUseOnCreature    -> rune used from the battle list hits the creature
  0x85 CTurnObject       -> rotatable furniture turns
  0xC9 CRefreshField     -> 0x69 tile refresh
  0x9B/0x9C/0x9D, 0xE6/0xE7/0xE8 and unknown/truncated commands are accepted
  without dropping the connection.

    python tools/test_protocol_coverage.py [host]
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import pack_string, use_item
from test_multiplayer import ProtocolClient, TestFailure, pump_until, pump_for, require, send_words

CHANNEL_GAME_CHAT = 4
CHANNEL_PRIVATE_CREATE = 0xFFFF


def say(client, clients, text, pause=0.3):
    send_words(client, text)
    pump_for(clients, pause)


def connect(host, account, name, creature_id):
    client = ProtocolClient(host, account, str(account), name, creature_id)
    client.connect()
    return client


def text_seen(client, needle):
    return any(needle in text for _, text in client.text_messages)


def find_inventory_item(client, item_id):
    for slot, item in client.inventory.items():
        if (item[0] if isinstance(item, tuple) else item) == item_id:
            return (0xFFFF, slot, 0)
    for cid, container in client.containers.items():
        for index, item in enumerate(container["items"]):
            if (item[0] if isinstance(item, tuple) else item) == item_id:
                return (0xFFFF, 0x40 | cid, index)
    return None


def test_channels(c1, c2, clients):
    c1.channels_list = []
    c1.send(b"\x97")
    pump_until(clients, lambda: c1.channels_list, "0x97 channel list")
    ids = dict(c1.channels_list)
    require(c1.channels_list[0] == (CHANNEL_PRIVATE_CREATE, "Private Chat Channel"),
            "first row must be the private channel entry: %r" % c1.channels_list)
    for cid, name in ((4, "Game-Chat"), (5, "Trade"), (6, "RL-Chat"), (7, "Help")):
        require(ids.get(cid) == name, "channel %d should be %s: %r" % (cid, name, ids))
    for hidden in (0, 1, 2, 3):
        require(hidden not in ids, "channel %d must not be offered: %r" % (hidden, ids))
    print("  [PASS] 0x97 -> 0xAB lists CipSoft public channels")

    for client in (c1, c2):
        client.send(struct.pack("<BH", 0x98, CHANNEL_GAME_CHAT))
    pump_until(clients, lambda: CHANNEL_GAME_CHAT in c1.open_channels and
               CHANNEL_GAME_CHAT in c2.open_channels, "0x98 join Game-Chat")
    c2.speech = []
    c1.send(struct.pack("<BBH", 0x96, 0x05, CHANNEL_GAME_CHAT) + pack_string("coverage hello"))
    pump_until(clients, lambda: any(s[3] == "coverage hello" for s in c2.speech),
               "Game-Chat speech delivered")
    c2.send(struct.pack("<BH", 0x99, CHANNEL_GAME_CHAT))
    pump_for(clients, 0.2)
    c2.speech = []
    c1.send(struct.pack("<BBH", 0x96, 0x05, CHANNEL_GAME_CHAT) + pack_string("after leave"))
    pump_for(clients, 0.4)
    require(not any(s[3] == "after leave" for s in c2.speech), "0x99 did not leave the channel")
    c2.speech = []
    c2.send(struct.pack("<BBH", 0x96, 0x05, CHANNEL_GAME_CHAT) + pack_string("not a member"))
    pump_for(clients, 0.4)
    require(not any(s[3] == "not a member" for s in c1.speech),
            "a non-member must not speak in a channel")
    c1.send(struct.pack("<BBH", 0x96, 0x05, 200) + pack_string("bogus channel"))
    pump_for(clients, 0.2)
    print("  [PASS] 0x98 join / 0x99 leave / membership-checked channel speech")

    c1.private_logs = []
    c1.send(b"\x9A" + pack_string(c2.name))
    pump_until(clients, lambda: c2.name in c1.private_logs, "0x9A private log")
    print("  [PASS] 0x9A -> 0xAD private message tab")

    c1.own_channels = []
    c1.send(b"\xAA")
    pump_until(clients, lambda: c1.own_channels, "0xAA -> 0xB2 own channel")
    own_id, own_name = c1.own_channels[-1]
    require(own_id >= 8 and own_name == "%s's Channel" % c1.name,
            "unexpected own channel %r" % (c1.own_channels[-1],))
    c1.channels_list = []
    c1.send(b"\x97")
    pump_until(clients, lambda: c1.channels_list, "channel list after creating")
    require(CHANNEL_PRIVATE_CREATE not in dict(c1.channels_list),
            "owner must not be offered a second private channel")
    print("  [PASS] 0xAA -> 0xB2 %r (id %d)" % (own_name, own_id))

    c2.channels_list = []
    c2.send(b"\x97")
    pump_until(clients, lambda: c2.channels_list, "guest list before invite")
    require(own_id not in dict(c2.channels_list), "uninvited player sees private channel")
    c2.text_messages = []
    c1.send(b"\xAB" + pack_string(c2.name))
    pump_until(clients, lambda: text_seen(c2, "invites you to"), "invitation message")
    c2.channels_list = []
    c2.send(b"\x97")
    pump_until(clients, lambda: c2.channels_list, "guest list after invite")
    require(dict(c2.channels_list).get(own_id) == own_name, "invited guest misses channel")
    c2.send(struct.pack("<BH", 0x98, own_id))
    pump_until(clients, lambda: own_id in c2.open_channels, "guest joins private channel")
    c2.speech = []
    c1.send(struct.pack("<BBH", 0x96, 0x05, own_id) + pack_string("private hello"))
    pump_until(clients, lambda: any(s[3] == "private hello" for s in c2.speech),
               "private channel speech")
    print("  [PASS] 0xAB invite, guest joins and hears private channel")

    c2.closed_channels = []
    c1.send(b"\xAC" + pack_string(c2.name))
    pump_until(clients, lambda: own_id in c2.closed_channels, "0xAC -> 0xB3 for excluded guest")
    c2.open_channels.clear()
    c2.send(struct.pack("<BH", 0x98, own_id))
    pump_for(clients, 0.3)
    require(own_id not in c2.open_channels, "excluded guest could rejoin")
    print("  [PASS] 0xAC exclude closes the channel for the guest (0xB3)")

    c1.send(b"\xAB" + pack_string(c2.name))
    pump_for(clients, 0.2)
    c2.send(struct.pack("<BH", 0x98, own_id))
    pump_until(clients, lambda: own_id in c2.open_channels, "guest rejoins after new invite")
    c2.closed_channels = []
    c1.send(struct.pack("<BH", 0x99, own_id))
    pump_until(clients, lambda: own_id in c2.closed_channels, "owner leaving closes channel")
    print("  [PASS] owner leaving (0x99) closes the private channel for members")


def test_refresh_tile(c1, clients):
    target = (c1.pos[0] + 1, c1.pos[1], c1.pos[2])
    c1.tile_things.pop(target, None)
    c1.send(struct.pack("<BHHB", 0xC9, target[0], target[1], target[2]))
    pump_until(clients, lambda: target in c1.tile_things, "0xC9 -> 0x69 tile refresh",
               timeout=2.0)
    far = (c1.pos[0] + 40, c1.pos[1], c1.pos[2])
    c1.send(struct.pack("<BHHB", 0xC9, far[0], far[1], far[2]))
    pump_for(clients, 0.3)
    require(far not in c1.tile_things, "0xC9 must not reveal tiles outside the view")
    print("  [PASS] 0xC9 refresh field answered")


def test_rotate(c1, clients):
    say(c1, clients, "!clearinv")
    say(c1, clients, "/give 2358 1")
    pump_for(clients, 0.3)
    location = find_inventory_item(c1, 2358)
    if location:
        c1.send(struct.pack("<BHHBHB", 0x85, location[0], location[1], location[2], 2358, location[2]))
        pump_until(clients, lambda: find_inventory_item(c1, 2359) is not None,
                   "0x85 rotates carried chair")
    else:
        tile = c1.pos
        things = c1.tile_things.get(tile, [])
        stack = next(i for i, t in enumerate(things) if t[0] == "item" and t[1] == 2358)
        c1.send(struct.pack("<BHHBHB", 0x85, tile[0], tile[1], tile[2], 2358, stack))
        pump_until(clients, lambda: c1.item_count(tile, 2359) == 1, "0x85 rotates chair on floor")
    print("  [PASS] 0x85 rotates furniture (2358 -> 2359)")


def test_use_on_creature(c1, c2, clients):
    say(c1, clients, "/tp 32097 32219 7")
    say(c2, clients, "/tp 32098 32219 7")
    say(c1, clients, "!fullheal")
    say(c2, clients, "!fullheal")
    say(c1, clients, "!clearinv")
    say(c1, clients, "/give 3152 1")         # intense healing rune
    pump_for(clients, 0.3)
    location = find_inventory_item(c1, 3152)
    require(location is not None, "rune was not created")
    say(c2, clients, "!hurt 60")
    pump_until(clients, lambda: c2.stats and c2.stats["health"] < c2.stats["max_health"],
               "target hurt")
    hurt = c2.stats["health"]
    time.sleep(1.1)
    c1.send(struct.pack("<BHHBHBI", 0x84, location[0], location[1], location[2], 3152,
                        location[2], c2.player_id))
    pump_until(clients, lambda: c2.stats["health"] > hurt,
               "0x84 battle-list rune heals the chosen creature")
    print("  [PASS] 0x84 rune used on creature id %#x (%d -> %d hp)" %
          (c2.player_id, hurt, c2.stats["health"]))


def test_reports_and_robustness(c1, clients):
    packets = [
        b"\x9B" + pack_string("Nobody"),
        b"\x9C" + pack_string("Nobody"),
        b"\x9D",
        b"\xE6" + pack_string("coverage bug report"),
        b"\xE7" + pack_string("Test2") + b"\x01\x02" + pack_string("coverage") + struct.pack("<IB", 0, 0),
        b"\xE8" + pack_string("line") + pack_string("date") + pack_string("desc") + pack_string("comment"),
        b"\xF0\x01\x02",                     # unknown command
        b"\x98",                             # truncated join
        b"\x84\x01",                         # truncated use-on-creature
        b"\xAB",                             # truncated invite
        b"\x8A\x00",                         # truncated edit list
        b"\x8A\x00" + struct.pack("<I", 12345) + pack_string("stale window"),
    ]
    for packet in packets:
        c1.send(packet)
    pump_for(clients, 0.4)
    require(not c1.closed, "server dropped the connection on report/garbage commands")
    c1.channels_list = []
    c1.send(b"\x97")
    pump_until(clients, lambda: c1.channels_list, "server still answers after garbage")
    print("  [PASS] GM/report commands and malformed packets keep the session alive")


def run(host):
    c1 = connect(host, 1234, "Test", 0x10000001)
    c2 = connect(host, 1235, "Test2", 0x10000002)
    clients = [c1, c2]
    try:
        pump_until(clients, lambda: c1.pos and c2.pos, "both players spawned")
        test_channels(c1, c2, clients)
        test_refresh_tile(c1, clients)
        test_rotate(c1, clients)
        test_use_on_creature(c1, c2, clients)
        test_reports_and_robustness(c1, clients)
        print("PASS: protocol coverage")
        return 0
    finally:
        for client in clients:
            if not client.closed:
                try:
                    client.send(b"\x14")
                except (OSError, TestFailure):
                    pass
            client.close()


def main(argv):
    host = argv[1] if len(argv) > 1 else "127.0.0.1"
    try:
        return run(host)
    except (TestFailure, OSError, StopIteration) as exc:
        print("FAIL: %r" % (exc,))
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
