#!/usr/bin/env python3
"""End-to-end regression client for TibiaESP multiplayer and spells.

The test opens four real protocol 7.70 game connections at the same time.  It
checks account routing, mutual creature visibility, broadcast movement and
speech, the shared floor-item overlay, health/mana spells, creature light,
fluid-container subtype serialization, and monster corpse/loot handling.
It also covers secure/chase combat controls plus lethal PvP and monster
damage, classic player corpses, progression loss, and temple respawning.

Usage:
    test_multiplayer.py [host]

The server must already be running.  The defaults match config.h.
"""
import os
import random
import select
import socket
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import (  # noqa: E402
    BEFORE_CREATURE_ITEMS,
    CLIENT_ITEM_FLAGS,
    GAME_PORT,
    build_game_login,
    frame,
    move_thing,
    pack_string,
    read_frame,
    read_item,
    use_item,
)
from test_login import (  # noqa: E402
    N_CIPSOFT,
    build_login_packet,
    read_string,
    recv_exact,
    xtea_decrypt,
)


ACCOUNTS = (
    (1234, "1234", "Test", 0x10000001),
    (1235, "1235", "Test2", 0x10000002),
    (1236, "1236", "Test3", 0x10000003),
    (1237, "1237", "Test4", 0x10000004),
)

MAX_HEALTH = 185
MAX_MANA = 100
RAT_CORPSE_ID = 3994
RAT_LOOT_LIMITS = {
    3607: (0, 0),                  # one cheese (plain items have subtype zero)
    3031: (1, 4),                  # one to four gold coins
    3492: (1, 3),                  # one to three worms
}
DIR_DELTAS = {
    0: (0, -1),
    1: (1, 0),
    2: (0, 1),
    3: (-1, 0),
}
TURN_OPCODES = {
    0: b"\x6F",
    1: b"\x70",
    2: b"\x71",
    3: b"\x72",
}


class TestFailure(Exception):
    pass


def require(condition, message):
    if not condition:
        raise TestFailure(message)


def health_percent(health):
    """The 7.7 server rounds creature health percentages upward."""
    return (health * 100 + MAX_HEALTH - 1) // MAX_HEALTH


def read_login_character_list(host, account, password):
    """Log into port 7171 and return the character names in its reply."""
    key = [random.getrandbits(32) for _ in range(4)]
    packet = build_login_packet(account, password, key, N_CIPSOFT, 770)
    with socket.create_connection((host, 7171), timeout=5) as sock:
        sock.sendall(packet)
        (total,) = struct.unpack("<H", recv_exact(sock, 2))
        encrypted = recv_exact(sock, total)

    plain = xtea_decrypt(encrypted, key)
    (size,) = struct.unpack_from("<H", plain, 0)
    body = plain[2:2 + size]
    names = []
    pos = 0
    while pos < len(body):
        opcode = body[pos]
        pos += 1
        if opcode == 0x0A:
            error, pos = read_string(body, pos)
            raise TestFailure("login account %d was rejected: %s" % (account, error))
        if opcode == 0x14:
            _, pos = read_string(body, pos)
            continue
        if opcode == 0x64:
            count = body[pos]
            pos += 1
            for _ in range(count):
                name, pos = read_string(body, pos)
                _, pos = read_string(body, pos)  # world name
                pos += 6                         # IPv4 and game port
                names.append(name)
            pos += 2                             # premium days
            continue
        raise TestFailure("unknown login opcode 0x%02X" % opcode)
    return names


class ProtocolClient(object):
    """Small strict decoder for the packets exercised by this test."""

    def __init__(self, host, account, password, name, expected_id):
        self.host = host
        self.account = account
        self.password = password
        self.name = name
        self.expected_id = expected_id
        self.key = [random.getrandbits(32) for _ in range(4)]
        self.sock = None
        self.closed = False

        self.player_id = None
        self.pos = None
        self.inventory = {}
        self.containers = {}
        self.tile_things = {}
        self.creatures = {}
        self.creature_announcements = []
        self.stats = None
        self.stats_events = []
        self.skills = None
        self.skill_events = []
        self.health_updates = []
        self.creature_health = {}
        self.light_updates = []
        self.creature_lights = {}
        self.speed_updates = []
        self.creature_speeds = {}
        self.skull_updates = []
        self.creature_skulls = {}
        self.shield_updates = []
        self.creature_shields = {}
        self.vip_entries = []
        self.vip_logins = []
        self.vip_logouts = []
        self.outfit_updates = []
        self.creature_outfits = {}
        self.outfit_dialog = None
        self.outfit_dialogs = []
        self.magic_effects = []
        self.distance_shoots = []
        self.speech = []
        self.text_messages = []
        self.death_dialog = None
        self.moves = []
        self.map_updates = []
        self.creature_removals = []
        self.target_cancels = 0
        self.walk_cancels = 0
        self.events = []
        self.protocol_events = []
        self.trade_own = None
        self.trade_counterpart = None
        self.trade_closed = False
        self.channels_list = []
        self.open_channels = {}
        self.private_logs = []
        self.icons = 0
        self.icon_events = []
        self.text_windows = []
        self.edit_lists = []
        self.own_channels = []
        self.closed_channels = []

    def connect(self):
        self.sock = socket.create_connection((self.host, GAME_PORT), timeout=8)
        self.sock.sendall(build_game_login(
            self.account, self.password, self.name, self.key, v770=True
        ))

    def close(self):
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
        self.closed = True

    def send(self, payload):
        require(not self.closed, "%s connection is closed" % self.name)
        self.sock.sendall(frame(payload, self.key))

    def receive(self):
        try:
            body = read_frame(self.sock, self.key)
        except (ConnectionError, OSError):
            self.closed = True
            return
        self.parse(body)

    def parse_creature(self, body, pos, tile_pos):
        (marker,) = struct.unpack_from("<H", body, pos)
        pos += 2
        require(marker in (0x61, 0x62), "bad creature marker 0x%04X" % marker)
        if marker == 0x61:
            removed_id, creature_id = struct.unpack_from("<II", body, pos)
            pos += 8
            name, pos = read_string(body, pos)
            self.creature_announcements.append(
                (removed_id, creature_id, name, tile_pos)
            )
            if removed_id:
                self.creatures.pop(removed_id, None)
        else:
            (creature_id,) = struct.unpack_from("<I", body, pos)
            pos += 4
            name = self.creatures.get(creature_id, {}).get("name", "(known)")

        health, direction = struct.unpack_from("<BB", body, pos)
        pos += 2
        (looktype,) = struct.unpack_from("<H", body, pos)
        pos += 2
        pos += 4 if looktype else 2
        light_level, light_color, speed = struct.unpack_from("<BBH", body, pos)
        pos += 4
        skull, shield = struct.unpack_from("<BB", body, pos)
        pos += 2
        self.creatures[creature_id] = {
            "id": creature_id,
            "name": name,
            "pos": tile_pos,
            "health": health,
            "direction": direction,
            "looktype": looktype,
            "light": (light_level, light_color),
            "speed": speed,
            "skull": skull,
            "shield": shield,
        }
        self.creature_health[creature_id] = health
        self.creature_lights[creature_id] = (light_level, light_color)
        return ("creature", creature_id), pos

    def note_creature_removal(self, creature_id, tile_pos):
        creature = self.creatures.get(creature_id)
        if creature is not None and creature.get("pos") == tile_pos:
            creature["pos"] = None
        self.creature_removals.append((creature_id, tile_pos))

    def replace_tile(self, tile_pos, things):
        previous = self.tile_things.get(tile_pos)
        if previous:
            old_creatures = set(
                thing[1] for thing in previous if thing[0] == "creature"
            )
            if old_creatures:
                new_creatures = set(
                    thing[1] for thing in things if thing[0] == "creature"
                )
                for creature_id in old_creatures - new_creatures:
                    self.note_creature_removal(creature_id, tile_pos)
        self.tile_things[tile_pos] = things

    def parse_tile_description(self, body, pos, tile_pos):
        things = []
        while True:
            (thing_id,) = struct.unpack_from("<H", body, pos)
            if (thing_id & 0xFF00) == 0xFF00:
                return pos + 2, thing_id & 0xFF, things
            if thing_id in (0x61, 0x62):
                thing, pos = self.parse_creature(body, pos, tile_pos)
            else:
                item, pos = read_item(body, pos)
                thing = ("item", item[0], item[1])
            things.append(thing)

    def parse_map(self, body, pos, x, y, z, width, height):
        floors = range(7, -1, -1) if z <= 7 else range(z - 2, min(15, z + 2) + 1)
        skip = 0
        for nz in floors:
            offset = z - nz
            for nx in range(width):
                for ny in range(height):
                    if skip:
                        skip -= 1
                        continue
                    tile_pos = (x + nx + offset, y + ny + offset, nz)
                    pos, skip, things = self.parse_tile_description(body, pos, tile_pos)
                    self.replace_tile(tile_pos, things)
        return pos

    def visible_creature_ids(self):
        return set(
            thing[1]
            for things in self.tile_things.values()
            for thing in things
            if thing[0] == "creature"
        )

    def creature_positions(self, creature_id):
        return set(
            tile_pos
            for tile_pos, things in self.tile_things.items()
            if ("creature", creature_id) in things
        )

    def item_count(self, tile_pos, item_id):
        return sum(
            thing[0] == "item" and thing[1] == item_id
            for thing in self.tile_things.get(tile_pos, [])
        )

    def item_subtypes(self, tile_pos, item_id):
        return [
            thing[2]
            for thing in self.tile_things.get(tile_pos, [])
            if thing[0] == "item" and thing[1] == item_id
        ]

    def insert_tile_thing(self, tile_pos, thing):
        things = self.tile_things.setdefault(tile_pos, [])
        if thing[0] == "creature":
            index = 0
            while index < len(things):
                entry = things[index]
                if entry[0] == "creature" or entry[1] in BEFORE_CREATURE_ITEMS:
                    index += 1
                else:
                    break
            things.insert(index, thing)
        else:
            things.append(thing)

    def parse(self, body):
        pos = 0
        while pos < len(body):
            opcode = body[pos]
            pos += 1
            if opcode == 0x0A:
                self.player_id, beat, _ = struct.unpack_from("<IHB", body, pos)
                pos += 7
                self.events.append("init %08X beat %d" % (self.player_id, beat))
            elif opcode == 0x14:
                message, pos = read_string(body, pos)
                if "Alas! Brave adventurer" in message:
                    self.death_dialog = message
                    self.text_messages.append((0x14, message))
                else:
                    raise TestFailure("%s game login error: %s" % (self.name, message))
            elif opcode == 0x1E:
                self.send(b"\x1E")
            elif opcode == 0x64:
                x, y, z = struct.unpack_from("<HHB", body, pos)
                pos += 5
                for creature in self.creatures.values():
                    creature["pos"] = None
                self.tile_things.clear()
                self.pos = (x, y, z)
                pos = self.parse_map(body, pos, x - 8, y - 6, z, 18, 14)
                self.map_updates.append(self.pos)
            elif opcode in (0x65, 0x67):
                require(self.pos is not None, "map row arrived before position")
                x, y, z = self.pos
                row_y = y - 6 if opcode == 0x65 else y + 7
                pos = self.parse_map(body, pos, x - 8, row_y, z, 18, 1)
            elif opcode in (0x66, 0x68):
                require(self.pos is not None, "map column arrived before position")
                x, y, z = self.pos
                column_x = x + 9 if opcode == 0x66 else x - 8
                pos = self.parse_map(body, pos, column_x, y - 6, z, 1, 14)
            elif opcode == 0x69:
                x, y, z = struct.unpack_from("<HHB", body, pos)
                pos += 5
                tile_pos = (x, y, z)
                pos, _, things = self.parse_tile_description(body, pos, tile_pos)
                self.replace_tile(tile_pos, things)
            elif opcode == 0x6A:
                x, y, z = struct.unpack_from("<HHB", body, pos)
                pos += 5
                tile_pos = (x, y, z)
                (thing_id,) = struct.unpack_from("<H", body, pos)
                if thing_id in (0x61, 0x62):
                    thing, pos = self.parse_creature(body, pos, tile_pos)
                else:
                    item, pos = read_item(body, pos)
                    thing = ("item", item[0], item[1])
                self.insert_tile_thing(tile_pos, thing)
            elif opcode == 0x6B:
                x, y, z, stack = struct.unpack_from("<HHBB", body, pos)
                pos += 6
                tile_pos = (x, y, z)
                (marker,) = struct.unpack_from("<H", body, pos)
                if marker == 0x63:
                    creature_id, direction = struct.unpack_from("<xIB", body, pos + 1)
                    pos += 7
                    if creature_id in self.creatures:
                        self.creatures[creature_id]["direction"] = direction
                    self.protocol_events.append(
                        ("turn", creature_id, tile_pos, direction)
                    )
                else:
                    item, pos = read_item(body, pos)
                    things = self.tile_things.setdefault(tile_pos, [])
                    if stack < len(things):
                        things[stack] = ("item", item[0], item[1])
            elif opcode == 0x6C:
                x, y, z, stack = struct.unpack_from("<HHBB", body, pos)
                pos += 6
                tile_pos = (x, y, z)
                things = self.tile_things.get(tile_pos, [])
                if stack < len(things):
                    removed = things.pop(stack)
                    if removed[0] == "creature":
                        self.note_creature_removal(removed[1], tile_pos)
            elif opcode == 0x6D:
                ox, oy, oz, stack, nx, ny, nz = struct.unpack_from(
                    "<HHBBHHB", body, pos
                )
                pos += 11
                old_pos = (ox, oy, oz)
                new_pos = (nx, ny, nz)
                things = self.tile_things.get(old_pos, [])
                thing = things.pop(stack) if stack < len(things) else None
                if thing is None and old_pos == self.pos:
                    thing = ("creature", self.player_id)
                if thing is not None:
                    self.insert_tile_thing(new_pos, thing)
                creature_id = thing[1] if thing and thing[0] == "creature" else None
                if creature_id in self.creatures:
                    self.creatures[creature_id]["pos"] = new_pos
                    dx, dy = nx - ox, ny - oy
                    for direction, delta in DIR_DELTAS.items():
                        if delta == (dx, dy):
                            self.creatures[creature_id]["direction"] = direction
                            break
                if creature_id == self.player_id or old_pos == self.pos:
                    self.pos = new_pos
                self.moves.append((creature_id, old_pos, new_pos, stack))
                self.protocol_events.append(
                    ("move", creature_id, old_pos, new_pos)
                )
            elif opcode == 0x6E:
                window_id = body[pos]
                (container_item,) = struct.unpack_from("<H", body, pos + 1)
                pos += 3
                name, pos = read_string(body, pos)
                capacity, has_parent, count = struct.unpack_from("<BBB", body, pos)
                pos += 3
                items = []
                for _ in range(count):
                    item, pos = read_item(body, pos)
                    items.append(item)
                self.containers[window_id] = {
                    "item": container_item,
                    "name": name,
                    "capacity": capacity,
                    "has_parent": bool(has_parent),
                    "items": items,
                }
            elif opcode == 0x6F:
                window_id = body[pos]
                pos += 1
                self.containers.pop(window_id, None)
            elif opcode == 0x78:
                slot = body[pos]
                pos += 1
                item, pos = read_item(body, pos)
                self.inventory[slot] = item
            elif opcode == 0x79:
                self.inventory.pop(body[pos], None)
                pos += 1
            elif opcode == 0x7D:
                partner_name, pos = read_string(body, pos)
                count = body[pos]
                pos += 1
                items = []
                for _ in range(count):
                    item, pos = read_item(body, pos)
                    items.append(item)
                self.trade_own = {"partner": partner_name, "items": items}
            elif opcode == 0x7E:
                partner_name, pos = read_string(body, pos)
                count = body[pos]
                pos += 1
                items = []
                for _ in range(count):
                    item, pos = read_item(body, pos)
                    items.append(item)
                self.trade_counterpart = {"partner": partner_name, "items": items}
            elif opcode == 0x7F:
                self.trade_own = None
                self.trade_counterpart = None
                self.trade_closed = True
            elif opcode == 0x82:
                pos += 2
            elif opcode == 0x83:
                x, y, z, effect = struct.unpack_from("<HHBB", body, pos)
                pos += 6
                self.magic_effects.append(((x, y, z), effect))
                self.protocol_events.append(
                    ("effect", (x, y, z), effect)
                )
            elif opcode == 0x84:
                x, y, z, color = struct.unpack_from("<HHBB", body, pos)
                pos += 6
                text, pos = read_string(body, pos)
                self.events.append("animated %d %s at %d,%d,%d" % (
                    color, text, x, y, z
                ))
            elif opcode == 0x85:
                fx, fy, fz, tx, ty, tz, missile = struct.unpack_from("<HHBHHBB", body, pos)
                pos += 11
                self.distance_shoots.append(((fx, fy, fz), (tx, ty, tz), missile))
                self.protocol_events.append(
                    ("distance_shoot", (fx, fy, fz), (tx, ty, tz), missile)
                )
            elif opcode == 0x8C:
                creature_id, percent = struct.unpack_from("<IB", body, pos)
                pos += 5
                self.creature_health[creature_id] = percent
                if creature_id in self.creatures:
                    self.creatures[creature_id]["health"] = percent
                self.health_updates.append((creature_id, percent))
                self.protocol_events.append(
                    ("health", creature_id, percent)
                )
            elif opcode == 0x8D:
                creature_id, level, color = struct.unpack_from("<IBB", body, pos)
                pos += 6
                self.creature_lights[creature_id] = (level, color)
                self.light_updates.append((creature_id, level, color))
            elif opcode == 0x8E:
                creature_id, looktype = struct.unpack_from("<IH", body, pos)
                pos += 6
                if looktype == 0:
                    (look_item,) = struct.unpack_from("<H", body, pos)
                    pos += 2
                    head, b_color, legs, feet = look_item, 0, 0, 0
                else:
                    head, b_color, legs, feet = struct.unpack_from("<BBBB", body, pos)
                    pos += 4
                self.creature_outfits[creature_id] = (looktype, head, b_color, legs, feet)
                self.outfit_updates.append((creature_id, looktype, head, b_color, legs, feet))
                if creature_id in self.creatures:
                    self.creatures[creature_id]["looktype"] = looktype
            elif opcode == 0x8F:
                creature_id, speed = struct.unpack_from("<IH", body, pos)
                pos += 6
                self.creature_speeds[creature_id] = speed
                self.speed_updates.append((creature_id, speed))
                if creature_id in self.creatures:
                    self.creatures[creature_id]["speed"] = speed
            elif opcode == 0x90:
                creature_id, skull = struct.unpack_from("<IB", body, pos)
                pos += 5
                self.creature_skulls[creature_id] = skull
                self.skull_updates.append((creature_id, skull))
                if creature_id in self.creatures:
                    self.creatures[creature_id]["skull"] = skull
            elif opcode == 0x91:
                creature_id, shield = struct.unpack_from("<IB", body, pos)
                pos += 5
                self.creature_shields[creature_id] = shield
                self.shield_updates.append((creature_id, shield))
                if creature_id in self.creatures:
                    self.creatures[creature_id]["shield"] = shield
            elif opcode == 0x96:
                window_id, item_id, max_len = struct.unpack_from("<IHH", body, pos)
                pos += 8
                text, pos = read_string(body, pos)
                author, pos = read_string(body, pos)
                self.text_windows.append((window_id, item_id, max_len, text, author))
            elif opcode == 0x97:
                list_type, window_id = struct.unpack_from("<BI", body, pos)
                pos += 5
                text, pos = read_string(body, pos)
                self.edit_lists.append((list_type, window_id, text))
            elif opcode == 0xA0:
                values = struct.unpack_from("<HHHIHBHHBBB", body, pos)
                pos += 20
                self.stats = {
                    "health": values[0],
                    "max_health": values[1],
                    "capacity": values[2],
                    "experience": values[3],
                    "level": values[4],
                    "level_percent": values[5],
                    "mana": values[6],
                    "max_mana": values[7],
                    "magic_level": values[8],
                    "magic_percent": values[9],
                    "soul": values[10],
                }
                self.stats_events.append(dict(self.stats))
            elif opcode == 0xA1:
                values = struct.unpack_from("<" + "BB" * 7, body, pos)
                pos += 14
                self.skills = tuple(
                    (values[index], values[index + 1])
                    for index in range(0, len(values), 2)
                )
                self.skill_events.append(self.skills)
            elif opcode == 0xA2:
                icons = body[pos]
                pos += 1
                self.icons = icons
                self.icon_events.append(icons)
            elif opcode == 0xA3:
                self.target_cancels += 1
            elif opcode == 0xAA:
                (statement_id,) = struct.unpack_from("<I", body, pos)
                pos += 4
                speaker, pos = read_string(body, pos)
                talk_type = body[pos]
                pos += 1
                if talk_type in (0x01, 0x02, 0x03, 0x10, 0x11):
                    pos += 5
                elif talk_type in (0x05, 0x0A, 0x0C, 0x0E):
                    pos += 2
                elif talk_type == 0x06:
                    pos += 4
                text, pos = read_string(body, pos)
                self.speech.append((statement_id, speaker, talk_type, text))
            elif opcode == 0xAB:
                count = body[pos]
                pos += 1
                channels = []
                for _ in range(count):
                    (cid,) = struct.unpack_from("<H", body, pos)
                    pos += 2
                    cname, pos = read_string(body, pos)
                    channels.append((cid, cname))
                self.channels_list = channels
            elif opcode == 0xAC:
                (cid,) = struct.unpack_from("<H", body, pos)
                pos += 2
                cname, pos = read_string(body, pos)
                self.open_channels[cid] = cname
            elif opcode == 0xAD:
                target_name, pos = read_string(body, pos)
                self.private_logs.append(target_name)
            elif opcode == 0xB2:
                (cid,) = struct.unpack_from("<H", body, pos)
                pos += 2
                cname, pos = read_string(body, pos)
                self.open_channels[cid] = cname
                self.own_channels.append((cid, cname))
            elif opcode == 0xB3:
                (cid,) = struct.unpack_from("<H", body, pos)
                pos += 2
                self.open_channels.pop(cid, None)
                self.closed_channels.append(cid)
            elif opcode == 0xB4:
                message_type = body[pos]
                pos += 1
                text, pos = read_string(body, pos)
                self.text_messages.append((message_type, text))
            elif opcode == 0xB5:
                pos += 1
                self.walk_cancels += 1
            elif opcode == 0xC8:
                looktype, head, b_color, legs, feet, start_lt, end_lt = struct.unpack_from("<HBBBBHH", body, pos)
                pos += 10
                self.outfit_dialog = {
                    "looktype": looktype,
                    "head": head,
                    "body": b_color,
                    "legs": legs,
                    "feet": feet,
                    "start_looktype": start_lt,
                    "end_looktype": end_lt,
                }
                self.outfit_dialogs.append(dict(self.outfit_dialog))
            elif opcode == 0xD2:
                creature_id, = struct.unpack_from("<I", body, pos)
                pos += 4
                name, pos = read_string(body, pos)
                is_online, = struct.unpack_from("<B", body, pos)
                pos += 1
                self.vip_entries.append((creature_id, name, is_online))
            elif opcode == 0xD3:
                creature_id, = struct.unpack_from("<I", body, pos)
                pos += 4
                self.vip_logins.append(creature_id)
            elif opcode == 0xD4:
                creature_id, = struct.unpack_from("<I", body, pos)
                pos += 4
                self.vip_logouts.append(creature_id)
            else:
                raise TestFailure(
                    "%s received unknown opcode 0x%02X at byte %d/%d" %
                    (self.name, opcode, pos - 1, len(body))
                )


def live_sockets(clients):
    return [client.sock for client in clients if not client.closed]


def pump_once(clients, timeout):
    sockets = live_sockets(clients)
    if not sockets:
        return False
    readable, _, _ = select.select(sockets, [], [], timeout)
    by_socket = dict((client.sock, client) for client in clients if not client.closed)
    for ready in readable:
        by_socket[ready].receive()
    return bool(readable)


def pump_until(clients, predicate, description, timeout=5.0):
    deadline = time.time() + timeout
    while not predicate():
        remaining = deadline - time.time()
        if remaining <= 0:
            raise TestFailure("timed out waiting for %s" % description)
        pump_once(clients, min(0.2, remaining))


def drain(clients, max_time=1.0, quiet_time=0.12):
    deadline = time.time() + max_time
    while time.time() < deadline:
        if not pump_once(clients, quiet_time):
            return


def pump_for(clients, duration):
    """Keep all sockets serviced while a gameplay cooldown elapses."""
    deadline = time.time() + duration
    while True:
        remaining = deadline - time.time()
        if remaining <= 0:
            return
        pump_once(clients, min(0.1, remaining))


def open_backpack(client, clients):
    client.containers.pop(0, None)
    client.send(use_item((0xFFFF, 3, 0), 2854, 0, 0))
    pump_until(clients, lambda: 0 in client.containers,
               "%s backpack" % client.name)
    return client.containers[0]


def send_words(client, text):
    client.send(b"\x96\x01" + pack_string(text))


def fight_modes(fight, chase=0, secure=0):
    return b"\xA0" + struct.pack("<BBB", fight, chase, secure)


def attack_creature(creature_id):
    return b"\xA1" + struct.pack("<I", creature_id)


def look_at(position, stackpos, ignored_sprite=0):
    # Classic 7.70 opcode 0x8C carries only a position. The server resolves
    # the top object; later protocol revisions added client-side thing data.
    del stackpos, ignored_sprite
    return b"\x8C" + struct.pack("<HHB", position[0], position[1],
                                  position[2])


def stats_are(client, health, mana):
    return (client.stats is not None and
            client.stats["health"] == health and
            client.stats["mana"] == mana)


def all_health_is(clients, creature_id, health):
    percent = health_percent(health)
    return all(client.creature_health.get(creature_id) == percent for client in clients)


def positions_adjacent(first, second):
    return (first[2] == second[2] and
            max(abs(first[0] - second[0]),
                abs(first[1] - second[1])) == 1)


def position_visible(viewer, position):
    return (viewer.pos is not None and viewer.pos[2] == position[2] and
            viewer.pos[0] - 8 <= position[0] <= viewer.pos[0] + 9 and
            viewer.pos[1] - 6 <= position[1] <= viewer.pos[1] + 7)


def combat_distance(first, second):
    """Return the same Chebyshev distance used by melee adjacency."""
    if first[2] != second[2]:
        return 0xFFFF
    return max(abs(first[0] - second[0]), abs(first[1] - second[1]))


def tile_looks_walkable(client, tile_pos, allow_creature=False):
    """Use independent Tibia.dat flags to find a safe integration-test tile."""
    things = client.tile_things.get(tile_pos)
    if not things:
        return False
    for thing in things:
        if thing[0] == "creature":
            if not allow_creature:
                return False
            continue
        if 0x0C in CLIENT_ITEM_FLAGS.get(thing[1], ()):
            return False
    return True


def find_chase_test_destination(chaser, clients, minimum_distance=4,
                                maximum_distance=6):
    """Find an empty cardinally reachable tile inside the current viewport."""
    start = chaser.pos
    queue = [(start, 0)]
    visited = set((start,))
    occupied = set(
        client.pos for client in clients
        if not client.closed and client.pos is not None and client is not chaser
    )
    directions = ((0, -1), (1, 0), (0, 1), (-1, 0))
    while queue:
        position, distance = queue.pop(0)
        if (minimum_distance <= distance <= maximum_distance and
                combat_distance(start, position) >= minimum_distance and
                position not in occupied and
                tile_looks_walkable(chaser, position)):
            return position
        if distance >= maximum_distance:
            continue
        for dx, dy in directions:
            candidate = (position[0] + dx, position[1] + dy, position[2])
            if candidate in visited or not position_visible(chaser, candidate):
                continue
            if candidate in occupied:
                continue
            if not tile_looks_walkable(chaser, candidate):
                continue
            visited.add(candidate)
            queue.append((candidate, distance + 1))
    return None


def teleport_client(client, clients, destination, description):
    before_maps = len(client.map_updates)
    send_words(client, "/tp %d %d %d" % destination)
    pump_until(
        clients,
        lambda: (client.pos == destination and
                 len(client.map_updates) > before_maps),
        description,
    )


def place_client_adjacent(client, anchor, clients, description):
    """Teleport a client onto an empty walkable tile beside an anchor."""
    occupied = set(
        other.pos for other in clients
        if not other.closed and other.pos is not None and other is not client
    )
    ax, ay, az = anchor.pos
    for dx, dy in ((0, -1), (1, 0), (0, 1), (-1, 0),
                   (1, -1), (1, 1), (-1, 1), (-1, -1)):
        candidate = (ax + dx, ay + dy, az)
        if candidate in occupied:
            continue
        if tile_looks_walkable(anchor, candidate):
            teleport_client(client, clients, candidate, description)
            return candidate
    raise TestFailure("no empty walkable tile beside %s" % anchor.name)


def reconnect_client(clients, dead_client, description):
    """Replace a dead protocol connection with the same account identity."""
    account_record = next(
        record for record in ACCOUNTS if record[3] == dead_client.expected_id
    )
    replacement = ProtocolClient(dead_client.host, *account_record)
    replacement.connect()
    index = clients.index(dead_client)
    clients[index] = replacement
    pump_until(
        clients,
        lambda: (replacement.player_id == replacement.expected_id and
                 replacement.pos is not None and
                 replacement.stats is not None and
                 replacement.skills is not None),
        description,
        timeout=10.0,
    )
    return replacement


def find_shared_drop_tile(dropper, picker):
    ax, ay, az = dropper.pos
    bx, by, bz = picker.pos
    if az != bz:
        return None
    candidates = []
    for x in range(ax - 1, ax + 2):
        for y in range(ay - 1, ay + 2):
            tile_pos = (x, y, az)
            if max(abs(x - bx), abs(y - by)) > 1:
                continue
            things = dropper.tile_things.get(tile_pos)
            if not things or tile_pos not in picker.tile_things or len(things) >= 9:
                continue
            if any(thing[0] == "creature" for thing in things):
                continue
            candidates.append(tile_pos)
    return candidates[0] if candidates else None


def drop_equipment_for_capacity(client, clients, slot, item_id, target,
                                description):
    """Drop one equipped root and wait for both capacity and floor sync."""
    require(client.inventory.get(slot) == (item_id, 0),
            "%s slot %d is %r, expected item %d" %
            (client.name, slot, client.inventory.get(slot), item_id))
    before_capacity = client.stats["capacity"]
    before_stats = len(client.stats_events)
    viewers = [viewer for viewer in clients
               if position_visible(viewer, target)]
    require(client in viewers,
            "%s cannot see its capacity-drop tile %r" %
            (client.name, target))
    floor_before = dict(
        (viewer, viewer.item_count(target, item_id)) for viewer in viewers
    )
    client.send(move_thing(
        (0xFFFF, slot, 0), item_id, 0, target, 1
    ))
    pump_until(
        clients,
        lambda: (
            slot not in client.inventory and
            len(client.stats_events) > before_stats and
            client.stats["capacity"] > before_capacity and
            all(viewer.item_count(target, item_id) ==
                floor_before[viewer] + 1 for viewer in viewers)
        ),
        description,
    )
    return before_capacity, floor_before


def find_backpack_drag_tile(source, actors, viewers):
    """Find a backpack-free adjacent tile in reach of each actor."""
    sx, sy, sz = source
    candidates = []
    for x in range(sx - 1, sx + 2):
        for y in range(sy - 1, sy + 2):
            tile_pos = (x, y, sz)
            if tile_pos == source:
                continue
            if any(actor.pos[2] != sz or
                   max(abs(x - actor.pos[0]), abs(y - actor.pos[1])) > 1
                   for actor in actors):
                continue
            if any(tile_pos not in viewer.tile_things for viewer in viewers):
                continue
            things = actors[0].tile_things.get(tile_pos)
            if not things or len(things) >= 9:
                continue
            if any(thing[0] == "item" and thing[1] == 2854
                   for thing in things):
                continue
            candidates.append(tile_pos)
    return candidates[0] if candidates else None


def test_accounts(host):
    print("login server: four account/character mappings")
    for account, password, character, _ in ACCOUNTS:
        names = read_login_character_list(host, account, password)
        require(names == [character],
                "account %d returned characters %r, expected %r" %
                (account, names, [character]))


def test_idle_login_deadline(host):
    print("session pool: unauthenticated sockets expire and release their slots")
    idle = []
    probe = None
    try:
        for _ in ACCOUNTS:
            idle.append(socket.create_connection((host, GAME_PORT), timeout=5))

        # config.h currently grants the first game packet five seconds. The
        # event loop caps sleeps at one second, so this covers the final tick.
        time.sleep(6.2)

        account, password, name, expected_id = ACCOUNTS[0]
        probe = ProtocolClient(host, account, password, name, expected_id)
        probe.connect()
        pump_until(
            [probe],
            lambda: probe.player_id == expected_id and probe.stats is not None,
            "a game slot after idle-login expiry",
        )
        probe.send(b"\x14")
        pump_until([probe], lambda: probe.closed, "probe logout")
    finally:
        if probe is not None:
            probe.close()
        for sock in idle:
            try:
                sock.close()
            except OSError:
                pass


def test_slot_identity_reuse(host):
    print("creature cache: a reused connection slot announces the new identity")
    clients = []
    try:
        for account, password, name, expected_id in ACCOUNTS[:2]:
            client = ProtocolClient(host, account, password, name, expected_id)
            client.connect()
            clients.append(client)
            pump_until(
                clients,
                lambda c=client: c.player_id == c.expected_id and c.pos is not None,
                "%s setup for slot reuse" % name,
            )
            drain(clients)

        observer, leaving = clients
        leaving.send(b"\x14")
        pump_until(clients, lambda: leaving.closed, "old slot owner logout")

        account, password, name, expected_id = ACCOUNTS[2]
        replacement = ProtocolClient(host, account, password, name, expected_id)
        replacement.connect()
        clients.append(replacement)
        pump_until(
            clients,
            lambda: (replacement.player_id == expected_id and
                     expected_id in observer.visible_creature_ids()),
            "replacement creature announcement",
        )
        require(observer.creatures[expected_id]["name"] == name,
                "reused slot sent a known marker for unseen creature %s" % name)

        replacement.send(b"\x14")
        observer.send(b"\x14")
        pump_until(clients, lambda: replacement.closed and observer.closed,
                   "slot-reuse cleanup")
    finally:
        for client in clients:
            client.close()


def connect_players(host):
    clients = []
    for account, password, name, expected_id in ACCOUNTS:
        print("game login: %s (%d)" % (name, account))
        client = ProtocolClient(host, account, password, name, expected_id)
        client.connect()
        clients.append(client)
        pump_until(
            clients,
            lambda c=client: (c.player_id is not None and c.pos is not None and
                              c.stats is not None and len(c.inventory) == 10),
            "%s initial state" % name,
        )
        require(client.player_id == expected_id,
                "%s got id 0x%08X, expected 0x%08X" %
                (name, client.player_id, expected_id))
        require(stats_are(client, MAX_HEALTH, MAX_MANA),
                "%s initial stats are %r" % (name, client.stats))
        require(client.stats["capacity"] == 30,
                "%s initial free capacity is %r, expected 30 oz" %
                (name, client.stats["capacity"]))
        drain(clients)
    return clients


def test_visibility_and_speech(clients):
    print("multiplayer: mutual visibility and local speech")
    expected_ids = set(client.expected_id for client in clients)
    drain(clients)
    for client in clients:
        require(expected_ids.issubset(client.visible_creature_ids()),
                "%s sees %r, expected all %r" %
                (client.name, sorted(client.visible_creature_ids()), sorted(expected_ids)))

    speaker = clients[0]
    before = dict((client, len(client.speech)) for client in clients)
    text = "hello from four clients"
    send_words(speaker, text)
    pump_until(
        clients,
        lambda: all(any(
            entry[1:] == (speaker.name, 0x01, text)
            for entry in client.speech[before[client]:]
        ) for client in clients),
        "broadcast say",
    )

    observer, target = clients[0], clients[1]
    before_text = len(observer.text_messages)
    # 7.7 consumes the client fields but resolves a map look from the
    # authoritative top-visible tile state, so deliberately send a bogus
    # sprite and stack position here.
    observer.send(look_at(target.pos, 0xFF, 0xFFFF))
    pump_until(
        clients,
        lambda: any(text == "You see %s (Level 1). He has no vocation." % target.name
                    for _, text in observer.text_messages[before_text:]),
        "look at another player through canonical top-visible tile state",
    )


def test_shared_floor(clients):
    print("multiplayer: cross-player floor pickup preserves item subtypes")
    dropper, picker = clients[0], clients[1]
    dropper_bag = open_backpack(dropper, clients)
    picker_bag = open_backpack(picker, clients)
    require((2874, 7) in dropper_bag["items"],
            "mana-fluid vial (2874, subtype 7) missing from backpack")
    require((2874, 7) in picker_bag["items"],
            "second player's mana-fluid vial is missing")

    target = find_shared_drop_tile(dropper, picker)
    require(target is not None, "no empty floor tile is adjacent to both players")

    # Human carry strength is loaded from mon/human.mon: 400 oz at level 1.
    # The 363.40 oz starter set therefore leaves 36 client-visible ounces.
    # A second player's 100 oz chain armor must remain on the floor and report
    # the classic capacity failure, while its owner can pick it back up after
    # having freed exactly that carried weight.
    heavy_capacity = picker.stats["capacity"]
    heavy_bag_count = picker_bag["items"].count((3358, 0))
    _, heavy_floor_before = drop_equipment_for_capacity(
        dropper, clients, 4, 3358, target,
        "dropping chain armor for the overweight pickup regression",
    )
    heavy_stack = max(
        index for index, thing in enumerate(picker.tile_things[target])
        if thing[0] == "item" and thing[1] == 3358
    )
    heavy_messages = len(picker.text_messages)
    picker.send(move_thing(
        target, 3358, heavy_stack, (0xFFFF, 0x40, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: any(
            message_type == 0x17 and text == "This object is too heavy."
            for message_type, text in picker.text_messages[heavy_messages:]
        ),
        "classic overweight floor-pickup rejection",
    )
    require(picker.stats["capacity"] == heavy_capacity and
            picker.containers[0]["items"].count((3358, 0)) == heavy_bag_count and
            all(client.item_count(target, 3358) ==
                heavy_floor_before[client] + 1
                for client in heavy_floor_before),
            "overweight pickup mutated capacity, backpack, or floor state")

    owner_stack = max(
        index for index, thing in enumerate(dropper.tile_things[target])
        if thing[0] == "item" and thing[1] == 3358
    )
    owner_stats = len(dropper.stats_events)
    dropper.send(move_thing(
        target, 3358, owner_stack, (0xFFFF, 4, 0), 1
    ))
    pump_until(
        clients,
        lambda: (
            dropper.inventory.get(4) == (3358, 0) and
            len(dropper.stats_events) > owner_stats and
            dropper.stats["capacity"] == heavy_capacity and
            all(client.item_count(target, 3358) ==
                heavy_floor_before[client] for client in heavy_floor_before)
        ),
        "chain-armor owner picking its freed weight back up",
    )

    rope_index = dropper_bag["items"].index((3003, 0))
    base_counts = dict((client, client.item_count(target, 3003)) for client in clients)
    picker_ropes = picker_bag["items"].count((3003, 0))

    dropper.send(move_thing(
        (0xFFFF, 0x40, rope_index), 3003, 0, target, 1
    ))
    pump_until(
        clients,
        lambda: (dropper.containers[0]["items"].count((3003, 0)) == 0 and
                 all(client.item_count(target, 3003) == base_counts[client] + 1
                     for client in clients)),
        "shared floor drop",
    )

    picker_things = picker.tile_things[target]
    rope_stack = max(
        index for index, thing in enumerate(picker_things)
        if thing[0] == "item" and thing[1] == 3003
    )
    picker.send(move_thing(
        target, 3003, rope_stack, (0xFFFF, 0x40, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: (picker.containers[0]["items"].count((3003, 0)) == picker_ropes + 1 and
                 all(client.item_count(target, 3003) == base_counts[client]
                     for client in clients)),
        "cross-player floor pickup",
    )

    # Mana is logical fluid type 10 on the server and wire color 7 in the
    # 7.70 protocol. It must remain 7 through both floor serialization and
    # insertion into a different player's backpack.
    dropper_items = dropper.containers[0]["items"]
    vial_index = dropper_items.index((2874, 7))
    vial_base_counts = dict(
        (client, client.item_count(target, 2874)) for client in clients
    )
    picker_vials = picker.containers[0]["items"].count((2874, 7))
    dropper.send(move_thing(
        (0xFFFF, 0x40, vial_index), 2874, 0, target, 1
    ))
    pump_until(
        clients,
        lambda: (dropper.containers[0]["items"].count((2874, 7)) == 0 and
                 all(client.item_count(target, 2874) == vial_base_counts[client] + 1
                     and client.item_subtypes(target, 2874)[-1] == 7
                     for client in clients)),
        "shared mana-fluid floor subtype",
    )
    picker_things = picker.tile_things[target]
    vial_stack = max(
        index for index, thing in enumerate(picker_things)
        if thing[0] == "item" and thing[1:] == (2874, 7)
    )
    picker.send(move_thing(
        target, 2874, vial_stack, (0xFFFF, 0x40, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: (picker.containers[0]["items"].count((2874, 7)) == picker_vials + 1 and
                 all(client.item_count(target, 2874) == vial_base_counts[client]
                     for client in clients)),
        "cross-player mana-fluid pickup",
    )


def test_shared_container_tree(clients):
    print("containers: nested tree survives floor transfer between players")
    owner, picker = clients[2], clients[3]
    owner_pack = open_backpack(owner, clients)
    open_backpack(picker, clients)

    nested_index = owner_pack["items"].index((2853, 0))
    owner.send(use_item((0xFFFF, 0x40, nested_index), 2853, 0, 1))
    pump_until(clients, lambda: 1 in owner.containers,
               "owner nested bag before world transfer")
    expected_root = list(owner.containers[0]["items"])
    expected_nested = list(owner.containers[1]["items"])

    # The equipped backpack owns the open nested bag, so moving that root into
    # its own child must be rejected without detaching or mutating either node.
    before_text = len(owner.text_messages)
    owner.send(move_thing(
        (0xFFFF, 3, 0), 2854, 0, (0xFFFF, 0x41, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: any(text == "Sorry, not possible."
                    for _, text in owner.text_messages[before_text:]),
        "owned-container cycle cancellation message",
    )
    require(owner.inventory.get(3) == (2854, 0),
            "owned-container cycle rejection detached slot 3")
    require(owner.containers.get(0, {}).get("items") == expected_root and
            owner.containers.get(1, {}).get("items") == expected_nested,
            "owned-container cycle rejection changed the nested tree")

    target = find_shared_drop_tile(owner, picker)
    require(target is not None,
            "no shared adjacent tile for container-tree transfer")

    # Picking up another player's complete backpack is a genuine ownership
    # transfer, so it is capacity-checked. Free a deterministic 100 oz before
    # the transfer; the armor can remain on this test-only floor tile.
    drop_equipment_for_capacity(
        picker, clients, 4, 3358, target,
        "freeing capacity for the cross-player backpack transfer",
    )
    picker.capacity_test_floor_item = (target, 3358)
    base_floor = dict((client, client.item_count(target, 2854))
                      for client in clients)

    owner.send(move_thing((0xFFFF, 3, 0), 2854, 0, target, 1))
    pump_until(
        clients,
        lambda: (3 not in owner.inventory and
                 0 not in owner.containers and 1 not in owner.containers and
                 all(client.item_count(target, 2854) == base_floor[client] + 1
                     for client in clients)),
        "drop equipped backpack with nested bag",
    )

    owner_floor_stack = max(
        index for index, thing in enumerate(owner.tile_things[target])
        if thing[0] == "item" and thing[1] == 2854
    )
    picker_floor_stack = max(
        index for index, thing in enumerate(picker.tile_things[target])
        if thing[0] == "item" and thing[1] == 2854
    )
    owner.send(use_item(target, 2854, owner_floor_stack, 0))
    picker.send(use_item(target, 2854, picker_floor_stack, 3))
    pump_until(
        clients,
        lambda: (0 in owner.containers and 3 in picker.containers and
                 owner.containers[0]["items"] == expected_root and
                 picker.containers[3]["items"] == expected_root),
        "two players open the same floor backpack",
    )

    owner_nested_index = owner.containers[0]["items"].index((2853, 0))
    picker_nested_index = picker.containers[3]["items"].index((2853, 0))
    owner.send(use_item(
        (0xFFFF, 0x40, owner_nested_index), 2853, 0, 1
    ))
    picker.send(use_item(
        (0xFFFF, 0x43, picker_nested_index), 2853, 0, 4
    ))
    pump_until(
        clients,
        lambda: (1 in owner.containers and 4 in picker.containers and
                 owner.containers[1]["items"] == expected_nested and
                 picker.containers[4]["items"] == expected_nested),
        "two players open the transferred nested bag on the floor",
    )

    # Drag the same stable world root to another floor tile. Both viewers are
    # kept adjacent, so their root and nested windows must remain valid while
    # every client observes the atomic old-tile/new-tile update.
    moved_target = find_backpack_drag_tile(target, (owner, picker), clients)
    require(moved_target is not None,
            "no adjacent shared tile for world-container drag")
    moved_base = dict((client, client.item_count(moved_target, 2854))
                      for client in clients)
    picker.send(move_thing(
        target, 2854, picker_floor_stack, moved_target, 1
    ))
    pump_until(
        clients,
        lambda: (all(client.item_count(target, 2854) == base_floor[client]
                    for client in clients) and
                 all(client.item_count(moved_target, 2854) ==
                     moved_base[client] + 1 for client in clients) and
                 owner.containers.get(0, {}).get("items") == expected_root and
                 owner.containers.get(1, {}).get("items") == expected_nested and
                 picker.containers.get(3, {}).get("items") == expected_root and
                 picker.containers.get(4, {}).get("items") == expected_nested),
        "adjacent floor-to-floor world-container drag",
    )
    target = moved_target
    base_floor = moved_base
    picker_floor_stack = max(
        index for index, thing in enumerate(picker.tile_things[target])
        if thing[0] == "item" and thing[1] == 2854
    )

    # Reopen the moved tree through a fresh pair of windows, then navigate
    # from its nested bag back up to the root at the new floor position.
    picker.send(use_item(target, 2854, picker_floor_stack, 5))
    pump_until(
        clients,
        lambda: (5 in picker.containers and
                 picker.containers[5]["items"] == expected_root),
        "reopen moved world backpack",
    )
    moved_nested_index = picker.containers[5]["items"].index((2853, 0))
    picker.send(use_item(
        (0xFFFF, 0x45, moved_nested_index), 2853, 0, 6
    ))
    pump_until(
        clients,
        lambda: (6 in picker.containers and
                 picker.containers[6]["items"] == expected_nested),
        "open moved world backpack child",
    )
    picker.send(b"\x88\x06")
    pump_until(
        clients,
        lambda: (picker.containers.get(6, {}).get("item") == 2854 and
                 picker.containers[6]["items"] == expected_root and
                 not picker.containers[6]["has_parent"]),
        "navigate from moved child to world root",
    )

    before_text = len(picker.text_messages)
    picker.send(move_thing(
        target, 2854, picker_floor_stack,
        (0xFFFF, 0x44, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: any(text == "Sorry, not possible."
                    for _, text in picker.text_messages[before_text:]),
        "container-cycle cancellation message",
    )
    require(all(client.item_count(target, 2854) == base_floor[client] + 1
                for client in clients),
            "container cycle rejection removed the world root")
    require(picker.containers.get(3, {}).get("items") == expected_root and
            picker.containers.get(4, {}).get("items") == expected_nested,
            "container cycle rejection changed the open world tree")

    bread_index = owner.containers[1]["items"].index((3600, 1))
    owner.send(move_thing(
        (0xFFFF, 0x41, bread_index), 3600, 0,
        (0xFFFF, 0x40, 0xFF), 1
    ))
    expected_nested.remove((3600, 1))
    expected_root.append((3600, 1))
    pump_until(
        clients,
        lambda: (owner.containers[0]["items"] == expected_root and
                 owner.containers[1]["items"] == expected_nested and
                 picker.containers[3]["items"] == expected_root and
                 picker.containers[4]["items"] == expected_nested),
        "live refresh for shared floor-container mutation",
    )

    # Moving beyond adjacent range must revoke both floor-anchored windows.
    before_pos = owner.pos
    before_distance = max(abs(before_pos[0] - target[0]),
                          abs(before_pos[1] - target[1]))
    candidates = []
    for opcode, delta in ((b"\x65", (0, -1)), (b"\x66", (1, 0)),
                          (b"\x67", (0, 1)), (b"\x68", (-1, 0))):
        next_pos = (before_pos[0] + delta[0], before_pos[1] + delta[1])
        distance = max(abs(next_pos[0] - target[0]),
                       abs(next_pos[1] - target[1]))
        if distance > before_distance:
            candidates.append((opcode, distance))
    moved_away = False
    for opcode, _ in sorted(candidates, key=lambda value: -value[1]):
        old_pos = owner.pos
        old_cancel = owner.walk_cancels
        owner.send(opcode)
        pump_until(
            clients,
            lambda: owner.pos != old_pos or owner.walk_cancels > old_cancel,
            "floor-container range movement",
        )
        if owner.pos != old_pos and max(abs(owner.pos[0] - target[0]),
                                        abs(owner.pos[1] - target[1])) > 1:
            moved_away = True
            break
    require(moved_away, "could not move away from the floor container")
    pump_until(
        clients,
        lambda: 0 not in owner.containers and 1 not in owner.containers,
        "floor-container windows close outside interaction range",
    )

    picker_backpacks = picker.containers[0]["items"].count((2854, 0))
    picker.send(move_thing(
        target, 2854, picker_floor_stack, (0xFFFF, 0x40, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: (picker.containers[0]["items"].count((2854, 0)) ==
                 picker_backpacks + 1 and
                 all(window not in picker.containers
                     for window in (3, 4, 5, 6)) and
                 all(client.item_count(target, 2854) == base_floor[client]
                     for client in clients)),
        "other player picks up world backpack",
    )

    transferred_index = max(
        index for index, item in enumerate(picker.containers[0]["items"])
        if item == (2854, 0)
    )
    picker.send(use_item(
        (0xFFFF, 0x40, transferred_index), 2854, 0, 1
    ))
    pump_until(
        clients,
        lambda: (1 in picker.containers and
                 picker.containers[1]["items"] == expected_root),
        "open transferred backpack",
    )

    transferred_bag_index = picker.containers[1]["items"].index((2853, 0))
    picker.send(use_item(
        (0xFFFF, 0x41, transferred_bag_index), 2853, 0, 2
    ))
    pump_until(
        clients,
        lambda: (2 in picker.containers and
                 picker.containers[2]["items"] == expected_nested),
        "open transferred nested bag",
    )

    apple_index = picker.containers[2]["items"].index((3585, 1))
    root_apples = picker.containers[0]["items"].count((3585, 1))
    picker.send(move_thing(
        (0xFFFF, 0x42, apple_index), 3585, 0,
        (0xFFFF, 0x40, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: ((3585, 1) not in picker.containers[2]["items"] and
                 picker.containers[0]["items"].count((3585, 1)) ==
                 root_apples + 1),
        "mutate transferred nested contents",
    )


def test_observed_movement(clients):
    print("multiplayer: observers track another player's movement")
    actor = clients[0]
    old_pos = actor.pos
    directions = ((b"\x65", "north"), (b"\x66", "east"),
                  (b"\x67", "south"), (b"\x68", "west"))
    for opcode, label in directions:
        before_cancel = actor.walk_cancels
        actor.send(opcode)
        pump_until(
            clients,
            lambda: actor.pos != old_pos or actor.walk_cancels > before_cancel,
            "%s movement result" % label,
        )
        if actor.pos != old_pos:
            break
    require(actor.pos != old_pos, "all four cardinal movement attempts were rejected")
    new_pos = actor.pos
    pump_until(
        clients,
        lambda: all(new_pos in observer.creature_positions(actor.player_id)
                    for observer in clients[1:]),
        "observer movement update",
    )


def damage_player(client, clients, amount, expected_health, expected_mana):
    before_stats = len(client.stats_events)
    viewers = [observer for observer in clients
               if not observer.closed and position_visible(observer,
                                                            client.pos)]
    require(client in viewers, "damaged player cannot observe itself")
    before_health = dict((observer, len(observer.health_updates))
                         for observer in viewers)
    send_words(client, "!hurt %d" % amount)
    pump_until(
        clients,
        lambda: (len(client.stats_events) > before_stats and
                 stats_are(client, expected_health, expected_mana) and
                 all(len(observer.health_updates) > before_health[observer]
                     for observer in viewers) and
                 all_health_is(viewers, client.player_id, expected_health)),
        "%s damage/stat broadcast" % client.name,
    )


def cast_heal(client, clients, words, starting_health, maximum_gain, expected_mana):
    before_stats = len(client.stats_events)
    before_effects = dict((observer, len(observer.magic_effects)) for observer in clients)
    cast_pos = client.pos
    send_words(client, words)

    def completed():
        if len(client.stats_events) <= before_stats or client.stats is None:
            return False
        result_health = client.stats["health"]
        maximum_health = min(MAX_HEALTH, starting_health + maximum_gain)
        return (starting_health < result_health <= maximum_health and
                client.stats["mana"] == expected_mana and
                all_health_is(clients, client.player_id, result_health) and
                all(any(effect_pos == cast_pos
                        for effect_pos, _ in
                        observer.magic_effects[before_effects[observer]:])
                    for observer in clients))

    pump_until(
        clients,
        completed,
        "%s result" % words,
    )
    return client.stats["health"]


def test_spells_and_stats(clients):
    print("spells: health, mana, light and spatial effects")

    healer = clients[0]
    damage_player(healer, clients, 50, 135, 100)
    cast_heal(healer, clients, "exura", 135, 30, 75)

    light_caster = clients[1]
    before_stats = len(light_caster.stats_events)
    before_light = dict((observer, len(observer.light_updates)) for observer in clients)
    send_words(light_caster, "utevo lux")
    pump_until(
        clients,
        lambda: (len(light_caster.stats_events) > before_stats and
                 stats_are(light_caster, 185, 80) and
                 all(len(observer.light_updates) > before_light[observer]
                     for observer in clients) and
                 all(observer.creature_lights.get(light_caster.player_id) == (6, 215)
                     for observer in clients)),
        "utevo lux mana/light broadcast",
    )

    before_stats = len(light_caster.stats_events)
    before_text = len(light_caster.text_messages)
    before_effects = dict((observer, len(observer.magic_effects)) for observer in clients)
    send_words(light_caster, "UTEVO   LUX")
    pump_until(
        clients,
        lambda: (any(text == "You are exhausted."
                     for _, text in light_caster.text_messages[before_text:]) and
                 all(any(pos == light_caster.pos and effect == 3
                         for pos, effect in
                         observer.magic_effects[before_effects[observer]:])
                     for observer in clients)),
        "one-second spell exhaustion",
    )
    require(len(light_caster.stats_events) == before_stats and
            stats_are(light_caster, 185, 80),
            "exhausted cast changed mana/stats")

    pump_for(clients, 1.1)  # authentic support-spell exhaustion is 1000 ms
    before_stats = len(light_caster.stats_events)
    before_light = dict((observer, len(observer.light_updates)) for observer in clients)
    send_words(light_caster, "utevo gran lux")
    pump_until(
        clients,
        lambda: (len(light_caster.stats_events) > before_stats and
                 stats_are(light_caster, 185, 20) and
                 all(len(observer.light_updates) > before_light[observer]
                     for observer in clients) and
                 all(observer.creature_lights.get(light_caster.player_id) == (8, 215)
                     for observer in clients)),
        "utevo gran lux mana/light broadcast",
    )

    energy_caster = clients[2]
    direction = energy_caster.creatures[energy_caster.player_id]["direction"]
    dx, dy = DIR_DELTAS[direction]
    effect_pos = (energy_caster.pos[0] + dx,
                  energy_caster.pos[1] + dy,
                  energy_caster.pos[2])
    before_stats = len(energy_caster.stats_events)
    before_effects = dict((observer, len(observer.magic_effects)) for observer in clients)
    send_words(energy_caster, "exori vis")
    pump_until(
        clients,
        lambda: (len(energy_caster.stats_events) > before_stats and
                 stats_are(energy_caster, 185, 80) and
                 all(any(pos == effect_pos
                         for pos, _ in observer.magic_effects[before_effects[observer]:])
                     for observer in clients)),
        "exori vis forward effect",
    )

    strong_healer = clients[3]
    damage_player(strong_healer, clients, 100, 85, 100)
    cast_heal(strong_healer, clients, "exura gran", 85, 60, 60)


def test_mana_fluid(clients):
    print("fluids: subtype-7 mana vial becomes subtype 0 and restores mana")
    client = clients[3]
    bag = open_backpack(client, clients)
    require((2874, 7) in bag["items"],
            "full mana-fluid vial missing before use: %r" % bag["items"])
    vial_index = bag["items"].index((2874, 7))
    current_health = client.stats["health"]
    before_stats = len(client.stats_events)
    before_speech = dict((observer, len(observer.speech)) for observer in clients)
    client.send(use_item((0xFFFF, 0x40, vial_index), 2874, 0, 0))
    pump_until(
        clients,
        lambda: (len(client.stats_events) > before_stats and
                 stats_are(client, current_health, 100) and
                 vial_index < len(client.containers[0]["items"]) and
                 client.containers[0]["items"][vial_index] == (2874, 0) and
                 all(any(entry[1:] == (client.name, 0x10, "Aaaah...")
                         for entry in observer.speech[before_speech[observer]:])
                     for observer in clients)),
        "mana-fluid consumption and subtype update",
    )


def test_food_regeneration(clients):
    print("conditions: food regenerates health/mana and broadcasts health")
    client = clients[0]
    bag = open_backpack(client, clients)
    require((3577, 1) in bag["items"], "starter meat missing")
    meat_index = bag["items"].index((3577, 1))
    starting_health = client.stats["health"]
    starting_mana = client.stats["mana"]
    before_stats = len(client.stats_events)
    before_health = dict((observer, len(observer.health_updates))
                         for observer in clients)
    before_speech = dict((observer, len(observer.speech)) for observer in clients)

    client.send(use_item((0xFFFF, 0x40, meat_index), 3577, 0, 0))
    pump_until(
        clients,
        lambda: (all(item[0] != 3577 for item in client.containers[0]["items"]) and
                 all(any(entry[1:] == (client.name, 0x10, "Munch.")
                         for entry in observer.speech[before_speech[observer]:])
                     for observer in clients)),
        "food consumption and local sound",
    )

    expected_health = min(MAX_HEALTH, starting_health + 1)
    expected_mana = min(MAX_MANA, starting_mana + 1)
    pump_until(
        clients,
        lambda: (len(client.stats_events) > before_stats and
                 stats_are(client, expected_health, expected_mana) and
                 all(len(observer.health_updates) > before_health[observer]
                     for observer in clients) and
                 all_health_is(clients, client.player_id, expected_health)),
        "food regeneration health broadcast",
        timeout=8.0,
    )


def test_slash_effect_and_teleport(clients):
    print("commands: /fx broadcasts and /tp replaces the local map")
    source = clients[0]
    effect_pos = source.pos
    viewers = [client for client in clients
               if position_visible(client, effect_pos)]
    require(len(viewers) > 1, "/fx test has no remote viewer")
    before_effects = dict((client, len(client.magic_effects))
                          for client in viewers)
    send_words(source, "/fx 4")
    pump_until(
        clients,
        lambda: all(any(pos == effect_pos and effect == 5
                        for pos, effect in
                        client.magic_effects[before_effects[client]:])
                    for client in viewers),
        "/fx 4 wire-effect-5 broadcast",
    )

    # The earlier movement regression guarantees a recently vacated,
    # walkable tile. Teleporting back to it exercises a fresh 0x64 map without
    # depending on hard-coded coordinates from either map fixture.
    departed = [
        old_pos for creature_id, old_pos, _, _ in reversed(source.moves)
        if creature_id == source.player_id and old_pos != source.pos and
        not any(thing[0] == "creature"
                for thing in source.tile_things.get(old_pos, []))
    ]
    require(departed, "no vacated player tile is available for /tp")
    target = departed[0]
    before_maps = len(source.map_updates)
    send_words(source, "/tp %d %d %d" % target)
    pump_until(
        clients,
        lambda: (source.pos == target and
                 len(source.map_updates) > before_maps),
        "/tp full-map replacement",
    )
    require(target in source.creature_positions(source.player_id),
            "teleported player is absent from its replacement map")

    observers = [client for client in clients[1:]
                 if position_visible(client, target)]
    pump_until(
        clients,
        lambda: all(target in observer.creature_positions(source.player_id)
                    for observer in observers),
        "/tp observer creature update",
    )


def unequip_combat_items(client, clients, equipment):
    """Move selected starter equipment into the backpack."""
    open_backpack(client, clients)
    for slot, item_id in equipment:
        # Hands may already be empty after the armor-only regression below.
        if slot not in client.inventory:
            continue
        require(client.inventory.get(slot) == (item_id, 0),
                "%s slot %d is %r, expected item %d" %
                (client.name, slot, client.inventory.get(slot), item_id))
        before = client.containers[0]["items"].count((item_id, 0))
        client.send(move_thing(
            (0xFFFF, slot, 0), item_id, 0,
            (0xFFFF, 0x40, 0xFF), 1
        ))
        pump_until(
            clients,
            lambda slot=slot, item_id=item_id, before=before:
            (slot not in client.inventory and
             client.containers[0]["items"].count((item_id, 0)) == before + 1),
            "%s unequip slot %d for PvP" % (client.name, slot),
        )


def strip_combat_equipment(client, clients):
    """Move defense-bearing starter equipment into the backpack."""
    unequip_combat_items(client, clients, (
        (1, 3351),                    # steel helmet
        (4, 3358),                    # chain armor
        (5, 3264),                    # sword defense
        (6, 3412),                    # wooden shield
        (7, 3362),                    # studded legs
        (8, 3552),                    # leather boots
    ))


def new_visible_rats(clients, previous_ids):
    rats = set()
    for client in clients:
        visible = client.visible_creature_ids()
        for creature_id, creature in client.creatures.items():
            if (creature_id not in previous_ids and
                    creature_id >= 0x40000001 and
                    creature.get("looktype") == 21 and
                    creature_id in visible):
                rats.add(creature_id)
    return rats


def prepare_rat_facing_spawn(spawn_candidates, clients):
    """Choose a front tile that forces the default-south Rat to turn."""
    for spawner in spawn_candidates:
        for spawn_direction in (2, 1, 3):  # south, east, west; never north
            dx, dy = DIR_DELTAS[spawn_direction]
            spawn_pos = (
                spawner.pos[0] + dx,
                spawner.pos[1] + dy,
                spawner.pos[2],
            )
            if not tile_looks_walkable(spawner, spawn_pos):
                continue
            if any(
                    other is not spawner and not other.closed and
                    other.pos is not None and
                    (other.pos == spawn_pos or
                     positions_adjacent(other.pos, spawn_pos))
                    for other in clients):
                continue
            observers = [
                other for other in clients
                if (other is not spawner and not other.closed and
                    position_visible(other, spawn_pos))
            ]
            if not observers:
                continue

            before_turns = len(spawner.protocol_events)
            spawner.send(TURN_OPCODES[spawn_direction])
            pump_until(
                clients,
                lambda: any(
                    event[0] == "turn" and
                    event[1] == spawner.player_id and
                    event[3] == spawn_direction
                    for event in spawner.protocol_events[before_turns:]
                ),
                "positioning the Rat spawner's facing direction",
            )
            drain(clients)
            return (
                spawner,
                spawn_pos,
                (spawn_direction + 2) & 3,
                observers[0],
            )
    raise TestFailure(
        "no visible empty front tile can force a Rat-facing regression"
    )


def visible_monsters_named(client, name):
    """Return currently visible monster ids whose decoded name matches."""
    expected = name.lower()
    visible = client.visible_creature_ids()
    return set(
        creature_id for creature_id, creature in client.creatures.items()
        if (creature_id >= 0x40000001 and creature_id in visible and
            creature.get("name", "").lower() == expected)
    )


def spawnable_tiles_around(client, center, radius=4):
    """Find independently decoded empty/walkable tiles around a spawn point."""
    result = []
    for tile_pos in client.tile_things:
        if tile_pos[2] != center[2] or tile_pos == center:
            continue
        distance = max(abs(tile_pos[0] - center[0]),
                       abs(tile_pos[1] - center[1]))
        if distance <= radius and tile_looks_walkable(client, tile_pos):
            result.append(tile_pos)
    return result


def find_spawn_test_center(client, required=10, radius=4):
    """Pick a visible empty tile with enough independently walkable neighbors."""
    candidates = [client.pos]
    candidates.extend(
        tile_pos for tile_pos in client.tile_things
        if tile_pos != client.pos and tile_looks_walkable(client, tile_pos)
    )
    candidates.sort(key=lambda tile_pos: combat_distance(client.pos, tile_pos))
    for candidate in candidates:
        if len(spawnable_tiles_around(client, candidate, radius)) >= required:
            return candidate
    return None


def test_targeting_and_combat(clients):
    print("combat: targeting, PvP, rat corpse/loot and monster slot reuse")
    attacker = clients[0]
    victim_candidates = [
        client for client in clients[1:]
        if positions_adjacent(attacker.pos, client.pos) and
        client.inventory.get(3) == (2854, 0)
    ]
    require(victim_candidates,
            "no adjacent backpack-equipped player is available for PvP")
    victim = victim_candidates[0]

    # Secure mode is a safety switch for direct attacks against unmarked
    # players.  Player creature descriptions currently carry no skull, so an
    # A1 selection must be rejected before an attack target is installed.
    secure_warning = (
        "Turn secure mode off if you really want to attack unmarked players."
    )
    secure_health = victim.stats["health"]
    secure_position = attacker.pos
    secure_cancel = attacker.target_cancels
    secure_messages = len(attacker.text_messages)
    attacker.send(fight_modes(1, 1, 1))
    attacker.send(attack_creature(victim.player_id))
    pump_until(
        clients,
        lambda: (
            attacker.target_cancels > secure_cancel and
            any(message_type == 0x17 and text == secure_warning
                for message_type, text in
                attacker.text_messages[secure_messages:])
        ),
        "secure-mode rejection of an unmarked player",
    )
    pump_for(clients, 2.2)
    require(victim.stats["health"] == secure_health,
            "secure-mode rejection still damaged the unmarked player")
    require(attacker.pos == secure_position,
            "secure-mode rejection still chased the unmarked player")
    # Changing stance starts the classic two-second attack delay.  Selecting
    # a target while that deadline is still in the future must not reset it
    # and permit an immediate swing.  Every resolved player attack emits a
    # skill packet, including fully blocked hits, so this remains deterministic
    # with the victim's starter armor equipped.
    skill_events_before = len(attacker.skill_events)
    delay_started = time.monotonic()
    attacker.send(fight_modes(2, 0, 0))
    drain(clients)
    attacker.send(attack_creature(victim.player_id))
    pump_until(
        clients,
        lambda: len(attacker.skill_events) > skill_events_before,
        "fight-mode-delayed first attack",
        timeout=5.0,
    )
    require(time.monotonic() - delay_started >= 1.5,
            "target selection erased the fight-mode attack delay")
    before_cancel = attacker.target_cancels
    attacker.send(b"\xBE")
    pump_until(
        clients,
        lambda: attacker.target_cancels > before_cancel,
        "delayed-attack target cancellation acknowledgement",
    )

    # A selected target that leaves the attacker's viewport must be cancelled
    # server-side.  Teleport back to the vacated tile so the remaining combat
    # vectors keep their adjacency precondition.
    original_victim_pos = victim.pos
    retreat = (32099, 32201, 7)
    require(not position_visible(attacker, retreat),
            "target-cancellation retreat is unexpectedly still visible")
    before_cancel = attacker.target_cancels
    attacker.send(attack_creature(victim.player_id))
    send_words(victim, "/tp %d %d %d" % retreat)
    pump_until(
        clients,
        lambda: victim.pos == retreat,
        "combat target teleport outside viewport",
    )
    pump_until(
        clients,
        lambda: attacker.target_cancels > before_cancel,
        "target cancellation after the target leaves viewport",
        timeout=5.0,
    )
    require(victim.player_id not in attacker.visible_creature_ids(),
            "out-of-viewport combat target remains on the attacker map")
    send_words(victim, "/tp %d %d %d" % original_victim_pos)
    pump_until(
        clients,
        lambda: (victim.pos == original_victim_pos and
                 victim.player_id in attacker.visible_creature_ids()),
        "combat target return from outside viewport",
    )

    # Retain all body armor but remove both defensive hand items.  Defensive
    # sword swings are fully absorbed by the 15 armor points.  The first hit
    # consumes the victim's defense window; forcing a second immediate swing
    # makes that result an armor-only block.  Without a shield, neither hit
    # may train shielding.
    unequip_combat_items(victim, clients, (
        (5, 3264),                    # sword
        (6, 3412),                    # wooden shield
    ))
    require(victim.skills is not None,
            "initial skill packet was not decoded")
    shielding_before = victim.skills[5]
    skill_event_start = len(victim.skill_events)
    health_before = victim.stats["health"]
    effect_start = len(attacker.magic_effects)
    attacker.send(fight_modes(3, 0, 0))
    victim.send(fight_modes(1, 0, 0))
    attacker.send(attack_creature(victim.player_id))
    pump_until(
        clients,
        lambda: any(pos == victim.pos
                    for pos, _ in attacker.magic_effects[effect_start:]),
        "priming blocked-hit puff",
        timeout=5.0,
    )
    attacker.send(attack_creature(victim.player_id))
    pump_until(
        clients,
        lambda: sum(pos == victim.pos
                    for pos, _ in attacker.magic_effects[effect_start:]) >= 2,
        "armor-only blocked-hit puff",
        timeout=5.0,
    )
    require(victim.stats["health"] == health_before,
            "armor-only deterministic block dealt damage")
    require(all(event[5] == shielding_before
                for event in victim.skill_events[skill_event_start:]),
            "armor-only block trained shielding without an equipped shield")
    before_cancel = attacker.target_cancels
    attacker.send(b"\xBE")
    pump_until(
        clients,
        lambda: attacker.target_cancels > before_cancel,
        "armor-only target cancellation acknowledgement",
    )

    strip_combat_equipment(victim, clients)

    # Aggressive stance for both sides maximizes the chance of observing real
    # damage while still exercising all three fields of client opcode 0xA0.
    attacker.send(fight_modes(1, 0, 0))
    victim.send(fight_modes(1, 0, 0))
    starting_health = victim.stats["health"]
    before_stats = len(victim.stats_events)
    before_health = len(attacker.health_updates)
    attacker.send(attack_creature(victim.player_id))
    pump_until(
        clients,
        lambda: (len(victim.stats_events) > before_stats and
                 victim.stats["health"] < starting_health and
                 any(creature_id == victim.player_id
                     for creature_id, _ in
                     attacker.health_updates[before_health:])),
        "A1 PvP damage and 0x8C health update",
        timeout=20.0,
    )

    before_cancel = attacker.target_cancels
    attacker.send(b"\xBE")
    pump_until(
        clients,
        lambda: attacker.target_cancels > before_cancel,
        "BE target cancellation acknowledgement",
    )
    stopped_health = victim.stats["health"]
    pump_for(clients, 2.2)
    require(victim.stats["health"] == stopped_health,
            "PvP attacks continued after BE cancellation")

    # The same selected target must not pull a stand-mode player across the
    # map.  Chase mode, however, closes the fixed-path distance and begins
    # melee as soon as the target is adjacent.
    chase_destination = find_chase_test_destination(attacker, clients)
    require(chase_destination is not None,
            "no reachable in-viewport tile is available for chase testing")
    teleport_client(victim, clients, chase_destination,
                    "positioning the PvP target for chase testing")
    starting_distance = combat_distance(attacker.pos, victim.pos)
    require(starting_distance >= 4,
            "chase target starts too close: distance %d" % starting_distance)

    stand_position = attacker.pos
    stand_health = victim.stats["health"]
    attacker.send(fight_modes(1, 0, 0))
    attacker.send(attack_creature(victim.player_id))
    pump_for(clients, 2.2)
    require(attacker.pos == stand_position,
            "stand-mode attacker moved toward its selected target")
    require(victim.stats["health"] == stand_health,
            "stand-mode attacker damaged a non-adjacent target")
    before_cancel = attacker.target_cancels
    attacker.send(b"\xBE")
    pump_until(
        clients,
        lambda: attacker.target_cancels > before_cancel,
        "stand-mode target cancellation acknowledgement",
    )

    chase_position = attacker.pos
    chase_health = victim.stats["health"]
    attacker.send(fight_modes(1, 1, 0))
    attacker.send(attack_creature(victim.player_id))
    pump_until(
        clients,
        lambda: (attacker.pos != chase_position and
                 combat_distance(attacker.pos, victim.pos) == 1 and
                 victim.stats["health"] < chase_health),
        "chase movement to melee range and PvP damage",
        timeout=25.0,
    )

    before_cancel = attacker.target_cancels
    attacker.send(b"\xBE")
    pump_until(
        clients,
        lambda: attacker.target_cancels > before_cancel,
        "chase target cancellation acknowledgement",
    )
    cancelled_position = attacker.pos
    cancelled_health = victim.stats["health"]
    pump_for(clients, 2.2)
    require(attacker.pos == cancelled_position,
            "chase movement continued after BE cancellation")
    require(victim.stats["health"] == cancelled_health,
            "chase combat continued after BE cancellation")

    cancel_destination = find_chase_test_destination(attacker, clients)
    require(cancel_destination is not None,
            "no second reachable tile is available for chase cancellation")
    teleport_client(victim, clients, cancel_destination,
                    "positioning the target for mid-chase cancellation")
    chase_start = attacker.pos
    attacker.send(fight_modes(1, 1, 0))
    attacker.send(attack_creature(victim.player_id))
    pump_until(
        clients,
        lambda: (attacker.pos != chase_start and
                 combat_distance(attacker.pos, victim.pos) > 1),
        "first chase step before cancellation",
        timeout=10.0,
    )
    before_cancel = attacker.target_cancels
    attacker.send(b"\xBE")
    pump_until(
        clients,
        lambda: attacker.target_cancels > before_cancel,
        "mid-chase BE acknowledgement",
    )
    cancelled_position = attacker.pos
    pump_for(clients, 2.2)
    require(attacker.pos == cancelled_position,
            "queued chase steps continued after BE cancellation")

    previous_monsters = set(
        creature_id
        for client in clients
        for creature_id in client.creatures
        if creature_id >= 0x40000001
    )
    spawn_candidate_order = [attacker] + [
        client for client in clients if client is not attacker
    ]
    spawn_candidates = [
        client for client in spawn_candidate_order
        if (client is not victim and
            client.inventory.get(3) == (2854, 0))
    ]
    require(spawn_candidates,
            "no backpack-equipped player is available to spawn the Rat")
    (rat_attacker, expected_rat_pos, expected_rat_direction,
     rat_observer) = prepare_rat_facing_spawn(spawn_candidates, clients)
    facing_event_starts = dict(
        (client, len(client.protocol_events)) for client in clients
    )
    send_words(rat_attacker, "/spawn rat")
    pump_for(clients, 1.0)
    rats = new_visible_rats(clients, previous_monsters)
    require(len(rats) == 1,
            "/spawn rat created %d visible rats instead of one" % len(rats))
    rat_id = min(rats)

    pump_until(
        clients,
        lambda: rat_id in rat_attacker.visible_creature_ids(),
        "spawner rat visibility",
    )
    rat = rat_attacker.creatures.get(rat_id)
    require(rat is not None and rat["name"] == "rat" and
            rat["looktype"] == 21 and rat["id"] >= 0x40000001,
            "spawned rat metadata is invalid: %r" % rat)
    rat_pos = rat["pos"]
    require(rat_pos == expected_rat_pos,
            "Rat did not use the prepared front tile: expected %r, got %r" %
            (expected_rat_pos, rat_pos))
    viewers = [client for client in clients
               if position_visible(client, rat_pos)]
    require(viewers, "spawned rat has no protocol-visible viewer")
    require(rat_observer in viewers and rat_observer is not rat_attacker,
            "prepared remote Rat observer lost protocol visibility")
    pump_until(
        clients,
        lambda: all(rat_id in client.visible_creature_ids()
                    for client in viewers),
        "spawned rat visibility",
    )
    require(all(client.creatures[rat_id]["looktype"] == 21
                for client in viewers),
            "a viewer decoded the rat with the wrong looktype")

    # A hostile monster must acquire a nearby player by itself.  Observe the
    # rat's first combat resolution before sending any A1 attack packet.  A
    # blocked swing produces the classic puff effect, while a hit produces a
    # stats update with lower health; accepting either keeps this deterministic
    # across the original random damage rolls and the player's remaining gear.
    nearby_targets = [
        client for client in clients
        if not client.closed and positions_adjacent(client.pos, rat_pos)
    ]
    require(nearby_targets,
            "spawned rat has no adjacent player to acquire automatically")
    auto_health = dict((client, client.stats["health"])
                       for client in nearby_targets)
    auto_effects = dict((client, len(client.magic_effects))
                        for client in nearby_targets)

    def rat_attacked_automatically():
        for client in nearby_targets:
            if client.stats["health"] < auto_health[client]:
                return True
            if any(pos == client.pos for pos, _ in
                   client.magic_effects[auto_effects[client]:]):
                return True
        return False

    pump_until(
        clients,
        rat_attacked_automatically,
        "rat automatically acquiring and attacking a nearby player",
        timeout=8.0,
    )

    # The Rat starts facing south regardless of its spawn tile.  This setup
    # deliberately puts its sole adjacent target in another direction.  A
    # remote observer must therefore decode a 0x6B turn before the first
    # melee result (0x8C health or the blocked-hit 0x83 puff).  The target
    # may decode the hit before the observer's copy has been read, so wait
    # for the observer as well.
    def observer_saw_result():
        return any(
            (event[0] == "health" and event[1] == rat_attacker.player_id) or
            (event[0] == "effect" and event[1] == rat_attacker.pos)
            for event in rat_observer.protocol_events[facing_event_starts[rat_observer]:])

    try:
        pump_until(clients, observer_saw_result, "observer decoding the Rat's first hit", timeout=5.0)
    except TestFailure:
        pass                                   # reported precisely below
    observed_combat = rat_observer.protocol_events[
        facing_event_starts[rat_observer]:
    ]
    turn_indexes = [
        index for index, event in enumerate(observed_combat)
        if (event[0] == "turn" and event[1] == rat_id and
            event[2] == rat_pos and event[3] == expected_rat_direction)
    ]
    result_indexes = [
        index for index, event in enumerate(observed_combat)
        if ((event[0] == "health" and
             event[1] == rat_attacker.player_id) or
            (event[0] == "effect" and event[1] == rat_attacker.pos))
    ]
    require(turn_indexes,
            "remote observer decoded no Rat turn toward its target")
    require(result_indexes,
            "remote observer decoded no Rat melee health/effect result")
    require(turn_indexes[0] < result_indexes[0],
            "Rat melee resolved before its facing turn reached the observer")
    require(rat_observer.creatures[rat_id]["direction"] ==
            expected_rat_direction,
            "remote observer retained the wrong Rat direction after melee")

    corpse_counts_before = dict(
        (client, dict(
            (tile_pos, client.item_count(tile_pos, RAT_CORPSE_ID))
            for tile_pos in client.tile_things
        ))
        for client in viewers
    )
    before_rat_health = dict((client, len(client.health_updates))
                             for client in viewers)
    before_removals = len(rat_attacker.creature_removals)
    before_cancel = rat_attacker.target_cancels
    # Chase remains necessary once the low-health Rat begins fleeing; natural
    # home activity intentionally changes the shared RNG sequence.
    rat_attacker.send(fight_modes(1, 1, 0))
    rat_attacker.send(attack_creature(rat_id))

    def rat_is_dead():
        health_events = rat_attacker.health_updates[
            before_rat_health[rat_attacker]:
        ]
        return (any(creature_id == rat_id and percent == 0
                    for creature_id, percent in health_events) and
                rat_attacker.target_cancels > before_cancel and
                all(rat_id not in client.visible_creature_ids()
                    for client in viewers))

    pump_until(
        clients,
        rat_is_dead,
        "repeated melee swings to kill and remove the rat",
        timeout=45.0,
    )
    require(any(creature_id == rat_id and percent < 100
                for client in viewers
                for creature_id, percent in
                client.health_updates[before_rat_health[client]:]),
            "rat combat produced no decreasing health update")
    require(any(creature_id == rat_id
                for creature_id, _ in
                rat_attacker.creature_removals[before_removals:]),
            "rat death produced no tracked tile removal")
    rat_attacker.send(fight_modes(1, 0, 0))
    drain(clients)

    death_positions = [
        tile_pos for creature_id, tile_pos in
        rat_attacker.creature_removals[before_removals:]
        if creature_id == rat_id
    ]
    require(death_positions, "rat removal did not identify its death tile")
    death_pos = death_positions[-1]
    corpse_viewers = [
        client for client in viewers if position_visible(client, death_pos)
    ]
    require(corpse_viewers, "rat corpse has no protocol-visible viewer")
    pump_until(
        clients,
        lambda: all(
            client.item_count(death_pos, RAT_CORPSE_ID) ==
            corpse_counts_before[client].get(death_pos, 0) + 1
            for client in corpse_viewers
        ),
        "rat corpse on its death tile",
    )

    require(positions_adjacent(rat_attacker.pos, death_pos),
            "rat corpse is outside the killer's interaction range")
    corpse_stack = max(
        index for index, thing in
        enumerate(rat_attacker.tile_things[death_pos])
        if thing[0] == "item" and thing[1] == RAT_CORPSE_ID
    )
    corpse_window = 15
    rat_attacker.containers.pop(corpse_window, None)
    rat_attacker.send(use_item(
        death_pos, RAT_CORPSE_ID, corpse_stack, corpse_window
    ))
    pump_until(
        clients,
        lambda: corpse_window in rat_attacker.containers,
        "opening the rat corpse",
    )

    corpse = rat_attacker.containers[corpse_window]
    require(corpse["item"] == RAT_CORPSE_ID and corpse["capacity"] == 5,
            "opened rat corpse has invalid type/capacity: %r" % corpse)
    require(len(corpse["items"]) <= len(RAT_LOOT_LIMITS),
            "rat corpse contains duplicate or excessive loot: %r" %
            corpse["items"])
    seen_loot = set()
    for item_id, subtype in corpse["items"]:
        require(item_id in RAT_LOOT_LIMITS,
                "rat corpse contains unknown loot item %d" % item_id)
        require(item_id not in seen_loot,
                "rat corpse contains duplicate loot item %d" % item_id)
        minimum, maximum = RAT_LOOT_LIMITS[item_id]
        require(minimum <= subtype <= maximum,
                "rat loot item %d has invalid subtype/count %d" %
                (item_id, subtype))
        seen_loot.add(item_id)

    require(rat_id not in rat_attacker.visible_creature_ids(),
            "opening the corpse restored the dead rat to the map")
    require(rat_attacker.item_count(death_pos, RAT_CORPSE_ID) ==
            corpse_counts_before[rat_attacker].get(death_pos, 0) + 1,
            "opening the rat corpse removed it from the floor")

    # A corpse is an ordinary world-owned container. Pick it up, reopen it
    # through the equipped backpack, and drop it back while it is open. The
    # container handle and all rolled loot must survive both anchor changes.
    capacity_tile = find_shared_drop_tile(rat_attacker, rat_attacker)
    require(capacity_tile is not None,
            "no adjacent floor tile is available to free corpse capacity")
    drop_equipment_for_capacity(
        rat_attacker, clients, 4, 3358, capacity_tile,
        "freeing capacity before picking up the rat corpse",
    )
    expected_loot = list(corpse["items"])
    backpack = open_backpack(rat_attacker, clients)
    require(len(backpack["items"]) < backpack["capacity"],
            "rat killer's backpack has no room for the corpse")
    backpack_corpses = backpack["items"].count((RAT_CORPSE_ID, 0))
    corpse_stack = max(
        index for index, thing in
        enumerate(rat_attacker.tile_things[death_pos])
        if thing[0] == "item" and thing[1] == RAT_CORPSE_ID
    )
    rat_attacker.send(move_thing(
        death_pos, RAT_CORPSE_ID, corpse_stack,
        (0xFFFF, 0x40, 0xFF), 1
    ))
    pump_until(
        clients,
        lambda: (
            rat_attacker.containers[0]["items"].count(
                (RAT_CORPSE_ID, 0)
            ) == backpack_corpses + 1 and
            corpse_window not in rat_attacker.containers and
            all(client.item_count(death_pos, RAT_CORPSE_ID) ==
                corpse_counts_before[client].get(death_pos, 0)
                for client in corpse_viewers)
        ),
        "picking up the rat corpse",
    )

    carried_corpse_index = max(
        index for index, item in
        enumerate(rat_attacker.containers[0]["items"])
        if item == (RAT_CORPSE_ID, 0)
    )
    rat_attacker.send(use_item(
        (0xFFFF, 0x40, carried_corpse_index), RAT_CORPSE_ID, 0,
        corpse_window
    ))
    pump_until(
        clients,
        lambda: corpse_window in rat_attacker.containers,
        "reopening the carried rat corpse",
    )
    carried_corpse = rat_attacker.containers[corpse_window]
    require(carried_corpse["item"] == RAT_CORPSE_ID and
            carried_corpse["capacity"] == 5 and
            carried_corpse["has_parent"] and
            carried_corpse["items"] == expected_loot,
            "carried rat corpse changed its container contents: %r" %
            carried_corpse)

    rat_attacker.send(move_thing(
        (0xFFFF, 0x40, carried_corpse_index), RAT_CORPSE_ID, 0,
        death_pos, 1
    ))
    pump_until(
        clients,
        lambda: (
            rat_attacker.containers[0]["items"].count(
                (RAT_CORPSE_ID, 0)
            ) == backpack_corpses and
            corpse_window not in rat_attacker.containers and
            all(client.item_count(death_pos, RAT_CORPSE_ID) ==
                corpse_counts_before[client].get(death_pos, 0) + 1
                for client in corpse_viewers)
        ),
        "dropping the carried rat corpse back on the floor",
    )

    corpse_stack = max(
        index for index, thing in
        enumerate(rat_attacker.tile_things[death_pos])
        if thing[0] == "item" and thing[1] == RAT_CORPSE_ID
    )
    rat_attacker.send(use_item(
        death_pos, RAT_CORPSE_ID, corpse_stack, corpse_window
    ))
    pump_until(
        clients,
        lambda: corpse_window in rat_attacker.containers,
        "reopening the dropped rat corpse",
    )
    dropped_corpse = rat_attacker.containers[corpse_window]
    require(dropped_corpse["items"] == expected_loot and
            not dropped_corpse["has_parent"],
            "dropped rat corpse changed its container contents: %r" %
            dropped_corpse)

    # The fixed monster pool reuses the freshly freed slot.  A 7.7 unknown
    # creature marker must carry the old id as its remove-known id, otherwise
    # the client retains a stale cache entry for that slot.
    known_before_respawn = set(
        creature_id
        for client in clients
        for creature_id in client.creatures
        if creature_id >= 0x40000001
    )
    announcement_start = len(rat_attacker.creature_announcements)
    send_words(rat_attacker, "/spawn rat")

    def replacement_rat_id():
        rats = new_visible_rats(clients, known_before_respawn)
        return min(rats) if rats else None

    pump_until(
        clients,
        lambda: replacement_rat_id() is not None,
        "replacement rat in the freed monster slot",
    )
    replacement_rats = new_visible_rats(clients, known_before_respawn)
    require(len(replacement_rats) == 1,
            "countless /spawn rat created %d replacement monsters" %
            len(replacement_rats))
    replacement_id = replacement_rat_id()
    pump_until(
        clients,
        lambda: any(
            removed_id == rat_id and creature_id == replacement_id and
            name == "rat"
            for removed_id, creature_id, name, _ in
            rat_attacker.creature_announcements[announcement_start:]
        ),
        "monster-slot remove-known id announcement",
    )
    require(rat_id not in rat_attacker.creatures,
            "replacement rat left the dead monster in the known cache")


def test_logout_visibility(clients):
    print("multiplayer: logout removes the creature from observers")
    # The PvP killer is still in fight (CipSoft EarliestLogoutRound), so
    # its logout must be refused; a peaceful player then leaves.
    fighters = [c for c in clients if c.icons & 0x80]
    if fighters:
        fighter = fighters[0]
        before = len(fighter.text_messages)
        fighter.send(b"\x14")
        pump_until(
            clients,
            lambda: any("You may not logout" in text
                        for _, text in fighter.text_messages[before:]),
            "in-fight logout refusal",
        )
        require(not fighter.closed, "in-fight player was logged out")
    leaving = next(c for c in reversed(clients) if not c.icons & 0x80)
    observers = [c for c in clients if c is not leaving]
    leaving.send(b"\x14")
    pump_until(
        clients,
        lambda: (leaving.closed and
                 all(leaving.player_id not in observer.visible_creature_ids()
                     for observer in observers)),
        "logout visibility cleanup",
    )


def test_pvp_death_and_respawn(clients):
    print("death: lethal PvP, human corpse, penalty and temple respawn")
    victim = clients[0]
    killer = clients[3]
    place_client_adjacent(
        victim, killer, clients, "positioning the player-death victim"
    )
    strip_combat_equipment(victim, clients)
    require(victim.inventory.get(3) == (2854, 0),
            "PvP victim has no equipped backpack to test corpse transfer")

    death_pos = victim.pos
    viewers = [client for client in clients
               if client is not victim and position_visible(client, death_pos)]
    require(killer in viewers, "PvP killer cannot observe the death tile")
    corpse_before = dict(
        (viewer, viewer.item_count(death_pos, 4240)) for viewer in viewers
    )
    victim_corpse_before = victim.item_count(death_pos, 4240)
    health_events = dict(
        (viewer, len(viewer.health_updates)) for viewer in viewers
    )
    experience_before = victim.stats["experience"]
    skills_before = tuple(victim.skills)

    if victim.stats["health"] > 1:
        damage_player(
            victim, clients, victim.stats["health"] - 1, 1,
            victim.stats["mana"],
        )
    death_messages = len(victim.text_messages)
    killer_target_cancels = killer.target_cancels
    killer.send(fight_modes(1, 0, 0))
    killer.send(attack_creature(victim.player_id))

    pump_until(
        clients,
        lambda: (
            victim.stats["health"] == 0 and
            any(message_type == 0x13 and text == "You are dead.\n"
                for message_type, text in
                victim.text_messages[death_messages:]) and
            killer.target_cancels > killer_target_cancels and
            all(victim.player_id not in viewer.visible_creature_ids()
                for viewer in viewers) and
            all(viewer.item_count(death_pos, 4240) ==
                corpse_before[viewer] + 1 for viewer in viewers) and
            victim.player_id not in victim.visible_creature_ids() and
            victim.item_count(death_pos, 4240) == victim_corpse_before + 1
        ),
        "lethal PvP death state and corpse broadcast",
        timeout=25.0,
    )
    pump_until(
        clients,
        lambda: victim.death_dialog is not None and "Alas! Brave adventurer" in victim.death_dialog,
        "victim received Alas! death dialog",
        timeout=5.0,
    )
    for viewer in viewers:
        require(any(creature_id == victim.player_id and percent == 0
                    for creature_id, percent in
                    viewer.health_updates[health_events[viewer]:]),
                "%s saw no zero-health update for the PvP death" %
                viewer.name)

    corpse_stack = max(
        index for index, thing in enumerate(killer.tile_things[death_pos])
        if thing[0] == "item" and thing[1] == 4240
    )
    corpse_window = 14
    killer.containers.pop(corpse_window, None)
    killer.send(use_item(death_pos, 4240, corpse_stack, corpse_window))
    pump_until(
        clients,
        lambda: corpse_window in killer.containers,
        "opening the PvP victim's human corpse",
    )
    corpse = killer.containers[corpse_window]
    require(corpse["item"] == 4240 and corpse["capacity"] == 10,
            "player corpse has invalid type/capacity: %r" % corpse)
    require(corpse["items"].count((2854, 0)) == 1,
            "player corpse did not receive exactly one equipped backpack: %r" %
            corpse["items"])

    # A window anchored in the world remains world-owned. Capacity therefore
    # does not apply when a heavy floor item is moved into it, and moving an
    # owned root out to that window must release carried weight and refresh
    # the stats packet.
    chain_pos, chain_id = killer.capacity_test_floor_item
    require(chain_id == 3358 and combat_distance(killer.pos, chain_pos) <= 1,
            "capacity-test chain armor is no longer beside the PvP killer")
    chain_stacks = [
        stack for stack, thing in enumerate(killer.tile_things[chain_pos])
        if thing[0] == "item" and thing[1] == chain_id
    ]
    require(chain_stacks,
            "capacity-test chain armor disappeared before corpse transfer")
    chain_stack = max(chain_stacks)
    chain_floor_count = killer.item_count(chain_pos, 3358)
    corpse_chain_count = corpse["items"].count((3358, 0))
    world_capacity = killer.stats["capacity"]
    killer.send(move_thing(
        chain_pos, 3358, chain_stack,
        (0xFFFF, 0x40 + corpse_window, 0xFF), 1,
    ))
    pump_until(
        clients,
        lambda: (
            killer.item_count(chain_pos, 3358) == chain_floor_count - 1 and
            killer.containers[corpse_window]["items"].count((3358, 0)) ==
            corpse_chain_count + 1
        ),
        "heavy floor item moving into a world-owned corpse window",
    )
    require(killer.stats["capacity"] == world_capacity,
            "world-to-world container move changed carried capacity")

    shield_capacity = killer.stats["capacity"]
    shield_stats = len(killer.stats_events)
    corpse_shields = killer.containers[corpse_window]["items"].count((3412, 0))
    require(killer.inventory.get(6) == (3412, 0),
            "PvP killer has no shield for the owned-to-world capacity vector")
    killer.send(move_thing(
        (0xFFFF, 6, 0), 3412, 0,
        (0xFFFF, 0x40 + corpse_window, 0xFF), 1,
    ))
    pump_until(
        clients,
        lambda: (
            6 not in killer.inventory and
            len(killer.stats_events) > shield_stats and
            killer.stats["capacity"] > shield_capacity and
            killer.containers[corpse_window]["items"].count((3412, 0)) ==
            corpse_shields + 1
        ),
        "owned shield moving into a world-owned corpse window",
    )

    # The corpse window is world-owned even though both protocol endpoints
    # use x=0xFFFF. Moving its heavy backpack into the killer's carried pack
    # must run the same ownership-aware capacity preflight as a floor pickup.
    killer_pack = open_backpack(killer, clients)
    corpse_backpack_index = killer.containers[corpse_window]["items"].index(
        (2854, 0)
    )
    killer_pack_backpacks = killer_pack["items"].count((2854, 0))
    killer_capacity = killer.stats["capacity"]
    heavy_messages = len(killer.text_messages)
    killer.send(move_thing(
        (0xFFFF, 0x40 + corpse_window, corpse_backpack_index), 2854, 0,
        (0xFFFF, 0x40, 0xFF), 1,
    ))
    pump_until(
        clients,
        lambda: any(
            message_type == 0x17 and text == "This object is too heavy."
            for message_type, text in killer.text_messages[heavy_messages:]
        ),
        "overweight world-corpse to owned-backpack rejection",
    )
    require(killer.stats["capacity"] == killer_capacity and
            killer.containers[0]["items"].count((2854, 0)) ==
            killer_pack_backpacks and
            killer.containers[corpse_window]["items"].count((2854, 0)) == 1,
            "overweight corpse transfer mutated ownership or capacity")

    pump_until(clients, lambda: victim.closed,
               "victim closed after Alas! death dialog")

    replacement = reconnect_client(
        clients, victim, "PvP victim relog after death"
    )
    expected_experience = experience_before - experience_before * 10 // 100
    require(replacement.stats["experience"] == expected_experience,
            "death XP penalty is %d, expected %d from %d" %
            (replacement.stats["experience"], expected_experience,
             experience_before))
    require(replacement.stats["health"] == replacement.stats["max_health"],
            "dead player did not relog at full recalculated health")
    require(replacement.stats["mana"] == replacement.stats["max_mana"],
            "dead player did not relog at full recalculated mana")
    require(replacement.pos[2] == 7 and
            abs(replacement.pos[0] - 32097) <= 2 and
            abs(replacement.pos[1] - 32219) <= 2,
            "dead player did not respawn near the Rookgaard temple: %r" %
            (replacement.pos,))
    require(3 not in replacement.inventory,
            "relogin duplicated the backpack already dropped in the corpse")

    for old_skill, new_skill in zip(skills_before, replacement.skills):
        require(new_skill[0] <= old_skill[0],
                "death increased a skill level: %r -> %r" %
                (old_skill, new_skill))
        if new_skill[0] == old_skill[0]:
            require(new_skill[1] <= old_skill[1],
                    "death increased same-level skill progress: %r -> %r" %
                    (old_skill, new_skill))

    require(corpse_window in killer.containers and
            killer.containers[corpse_window]["items"].count((2854, 0)) == 1,
            "relogin changed the already-created player corpse")
    pump_until(
        clients,
        lambda: all(
            replacement.player_id in observer.visible_creature_ids()
            for observer in clients if observer is not replacement and
            position_visible(observer, replacement.pos)
        ),
        "respawned player visibility",
    )


def test_monster_death_and_respawn(clients):
    print("death: lethal monster damage and dead-target cleanup")
    victim = clients[1]
    observer = clients[2]
    observer_origin = observer.pos
    monster_test_sites = (
        (32120, 32190, 7),           # open grass north-east of town
        (32075, 32235, 7),           # open grass south-west of town
    )

    # Directly selecting a monster is not a retaliation command in the classic
    # server.  Isolate the intended victim, then keep the protocol observer a
    # few tiles away.  A source-defined nearest-target monster can therefore
    # acquire the victim autonomously without a same-distance tie.
    isolated_sites = [
        position for position in monster_test_sites
        if all(combat_distance(position, client.pos) > 12
               for client in clients
               if client is not victim and not client.closed and
               client.pos is not None)
    ]
    require(isolated_sites,
            "no isolated site is available for deterministic monster damage")
    teleport_client(
        victim, clients, isolated_sites[0],
        "isolating the intended monster-death victim",
    )
    observer_destinations = [
        position for position in victim.tile_things
        if 3 <= combat_distance(victim.pos, position) <= 5 and
        tile_looks_walkable(victim, position)
    ]
    observer_destinations.sort(
        key=lambda position: (combat_distance(victim.pos, position), position)
    )
    require(observer_destinations,
            "no visible observer tile is available for monster damage")
    teleport_client(
        observer, clients, observer_destinations[0],
        "positioning the monster-death observer",
    )
    require(victim.inventory.get(3) == (2854, 0),
            "monster victim has no equipped backpack")
    strip_combat_equipment(victim, clients)

    death_pos = victim.pos
    viewers = [client for client in clients
               if client is not victim and position_visible(client, death_pos)]
    require(observer in viewers, "monster death has no remote observer")
    corpse_before = dict(
        (viewer, viewer.item_count(death_pos, 4240)) for viewer in viewers
    )
    victim_corpse_before = victim.item_count(death_pos, 4240)
    experience_before = victim.stats["experience"]
    if victim.stats["health"] > 1:
        damage_player(
            victim, clients, victim.stats["health"] - 1, 1,
            victim.stats["mana"],
        )
    health_events = dict(
        (viewer, len(viewer.health_updates)) for viewer in viewers
    )
    death_messages = len(victim.text_messages)

    previous_monsters = set(
        creature_id for client in clients for creature_id in client.creatures
        if creature_id >= 0x40000001
    )
    send_words(victim, "/spawn stone golem")

    def spawned_killer_id():
        candidates = [
            creature_id for creature_id, creature in victim.creatures.items()
            if (creature_id not in previous_monsters and
                creature_id in victim.visible_creature_ids() and
                creature.get("name", "").lower() == "stone golem")
        ]
        return min(candidates) if candidates else None

    pump_until(
        clients,
        lambda: spawned_killer_id() is not None,
        "spawning a stone golem for lethal monster damage",
        timeout=10.0,
    )
    killer_id = spawned_killer_id()
    killer_monster = victim.creatures[killer_id]
    require(positions_adjacent(victim.pos, killer_monster["pos"]),
            "spawned stone golem is not adjacent to its intended victim")
    pump_until(
        clients,
        lambda: (
            victim.stats["health"] == 0 and
            any(message_type == 0x13 and text == "You are dead.\n"
                for message_type, text in
                victim.text_messages[death_messages:]) and
            all(victim.player_id not in viewer.visible_creature_ids()
                for viewer in viewers) and
            all(viewer.item_count(death_pos, 4240) ==
                corpse_before[viewer] + 1 for viewer in viewers) and
            victim.player_id not in victim.visible_creature_ids() and
            victim.item_count(death_pos, 4240) == victim_corpse_before + 1
        ),
        "autonomous stone-golem melee killing a player",
        timeout=20.0,
    )
    pump_until(
        clients,
        lambda: victim.death_dialog is not None and "Alas! Brave adventurer" in victim.death_dialog,
        "monster victim received Alas! death dialog",
        timeout=5.0,
    )
    for viewer in viewers:
        require(any(creature_id == victim.player_id and percent == 0
                    for creature_id, percent in
                    viewer.health_updates[health_events[viewer]:]),
                "%s saw no zero-health update for monster damage" %
                viewer.name)

    # The surviving monster can immediately choose another nearby player once
    # its victim dies.  Return the observer to its original, isolated tile
    # before the next attack interval so this test cannot damage a later case.
    teleport_client(
        observer, clients, observer_origin,
        "moving the monster-death observer out of the aggro area",
    )

    pump_until(clients, lambda: victim.closed,
               "monster victim closed after Alas! death dialog")
    replacement = reconnect_client(
        clients, victim, "monster victim relog after death"
    )
    expected_experience = experience_before - experience_before * 10 // 100
    require(replacement.stats["experience"] == expected_experience,
            "monster death applied the wrong XP penalty")
    require(replacement.stats["health"] == replacement.stats["max_health"] and
            replacement.stats["mana"] == replacement.stats["max_mana"],
            "monster victim did not relog with full recalculated resources")
    require(3 not in replacement.inventory,
            "monster-death relog duplicated the dropped backpack")

    # The monster's target slot must be cleared by death. Autonomous acquisition
    # may legitimately select a freshly logged-in player who is still nearby,
    # so move the replacement outside the death area before checking that the
    # reused session slot does not preserve the old combat target.
    occupied = set(client.pos for client in clients
                   if client is not replacement and not client.closed)
    outside_aggro = [
        position for position in monster_test_sites
        if (position not in occupied and
            abs(position[0] - death_pos[0]) > 10 and
            abs(position[1] - death_pos[1]) > 10)
    ]
    require(outside_aggro,
            "no target-cleanup destination is outside both aggro axes")
    cleanup_destination = outside_aggro[0]
    teleport_client(
        replacement, clients, cleanup_destination,
        "moving the relogged monster victim outside the old aggro area",
    )
    respawn_health = replacement.stats["health"]
    pump_for(clients, 2.2)
    require(replacement.stats["health"] == respawn_health,
            "monster retained its dead target across relog")


def test_spawn_counts_and_peaceful_monster(clients):
    print("monsters: peaceful source data and atomic counted /spawn")
    # test_monster_death_and_respawn deliberately moved this replacement away
    # from the surviving hostile monsters before returning.
    tester = clients[1]
    require(not tester.closed, "isolated monster test client is closed")

    # The original black-sheep definition has Attack=0 and its current health
    # is at or below FleeThreshold. A trailing numeric token must be parsed as
    # the count without breaking a multi-word monster name. Classic wild
    # monsters still acquire nearby players; this passive one must flee from
    # its acquired target without dealing damage.
    known_sheep = visible_monsters_named(tester, "black sheep")
    send_words(tester, "/spawn black sheep 1")

    def new_sheep_ids():
        return visible_monsters_named(tester, "black sheep") - known_sheep

    pump_until(
        clients,
        lambda: len(new_sheep_ids()) == 1,
        "spawning one multi-word peaceful monster",
        timeout=8.0,
    )
    sheep_ids = new_sheep_ids()
    require(len(sheep_ids) == 1,
            "/spawn black sheep 1 did not create exactly one monster")
    sheep_id = next(iter(sheep_ids))
    sheep_pos = tester.creatures[sheep_id]["pos"]
    require(positions_adjacent(tester.pos, sheep_pos),
            "black sheep did not spawn beside the requesting player")

    peaceful_health = tester.stats["health"]
    initial_distance = combat_distance(tester.pos, sheep_pos)
    flee_started = time.monotonic()

    def sheep_fled_from_player():
        current = tester.creatures.get(sheep_id, {}).get("pos")
        return (current is not None and current != sheep_pos and
                combat_distance(tester.pos, current) > initial_distance)

    pump_until(
        clients,
        sheep_fled_from_player,
        "Attack=0 black sheep acquiring and fleeing from a nearby player",
        timeout=7.0,
    )
    remaining_observation = 4.3 - (time.monotonic() - flee_started)
    if remaining_observation > 0:
        pump_for(clients, remaining_observation)
    require(tester.stats["health"] == peaceful_health,
            "Attack=0 black sheep damaged a nearby player")

    usage = "Usage: /spawn monster name [1-16]"
    no_room = "There is not enough room to spawn all requested monsters."

    def require_rejected_spawn(command, expected_message, description):
        before_ids = set(tester.visible_creature_ids())
        before_announcements = len(tester.creature_announcements)
        before_messages = len(tester.text_messages)
        send_words(tester, command)
        pump_until(
            clients,
            lambda: any(text == expected_message for _, text in
                        tester.text_messages[before_messages:]),
            description,
        )
        pump_for(clients, 0.15)
        require(tester.visible_creature_ids() == before_ids,
                "%s partially spawned a visible creature" % command)
        require(len(tester.creature_announcements) == before_announcements,
                "%s announced a creature despite rejecting atomically" %
                command)

    require_rejected_spawn(
        "/spawn rat 0", usage, "rejecting zero /spawn count"
    )
    require_rejected_spawn(
        "/spawn rat 17", usage, "rejecting above-limit /spawn count"
    )

    center = find_spawn_test_center(tester, required=10, radius=5)
    require(center is not None,
            "no visible area has ten walkable tiles for counted /spawn")
    if center != tester.pos:
        teleport_client(
            tester, clients, center,
            "positioning the player for counted monster spawning",
        )
    center = tester.pos
    require(len(spawnable_tiles_around(tester, center, 5)) >= 10,
            "counted /spawn center lost its ten walkable destinations")

    known_rats = visible_monsters_named(tester, "rat")
    announcement_start = len(tester.creature_announcements)
    send_words(tester, "/spawn rat 10")

    def counted_rat_ids():
        return visible_monsters_named(tester, "rat") - known_rats

    pump_until(
        clients,
        lambda: len(counted_rat_ids()) >= 10,
        "spawning ten rats",
        timeout=8.0,
    )
    created = counted_rat_ids()
    require(len(created) == 10,
            "/spawn rat 10 created %d monsters instead of ten" %
            len(created))
    announced = set(
        creature_id for _, creature_id, name, _ in
        tester.creature_announcements[announcement_start:]
        if name.lower() == "rat"
    )
    require(created <= announced,
            "counted /spawn omitted one or more creature announcements")

    positions = [tester.creatures[creature_id]["pos"]
                 for creature_id in created]
    require(len(set(positions)) == 10,
            "counted /spawn placed multiple rats on one tile: %r" %
            positions)
    for position in positions:
        require(combat_distance(center, position) <= 5,
                "counted /spawn placed a rat outside radius 5: %r" %
                (position,))
        require(tile_looks_walkable(tester, position, allow_creature=True),
                "counted /spawn used a blocking map tile: %r" %
                (position,))

    # Best-effort spawn creates remaining capacity rather than failing when
    # fewer than requested fit.
    rat_count_before = len(counted_rat_ids())
    before_messages = len(tester.text_messages)
    send_words(tester, "/spawn rat 10")
    pump_until(
        clients,
        lambda: any(text.startswith("Spawned ") for _, text in
                    tester.text_messages[before_messages:]),
        "best-effort spawn announcement",
        timeout=8.0,
    )
    partial_messages = [
        text for _, text in tester.text_messages[before_messages:]
        if text.startswith("Spawned ")
    ]
    require(len(partial_messages) == 1,
            "expected exactly one partial spawn announcement, got %r" %
            partial_messages)
    spawned_partial = len(counted_rat_ids()) - rat_count_before
    require(spawned_partial > 0,
            "best-effort spawn did not create remaining monsters")
    expected_partial_msg = "Spawned %u of 10 requested rat." % spawned_partial
    require(partial_messages[0] == expected_partial_msg,
            "partial spawn announced %r, expected %r" %
            (partial_messages[0], expected_partial_msg))

    # All sixteen command slots are now filled.
    # Rejection occurs when no room remains at all.
    require_rejected_spawn(
        "/spawn rat 1", no_room,
        "counted /spawn rejection when fixed monster capacity is full",
    )


def run(host):
    test_accounts(host)
    test_idle_login_deadline(host)
    test_slot_identity_reuse(host)
    clients = []
    try:
        clients = connect_players(host)
        test_visibility_and_speech(clients)
        test_shared_floor(clients)
        test_shared_container_tree(clients)
        test_observed_movement(clients)
        test_spells_and_stats(clients)
        test_food_regeneration(clients)
        test_mana_fluid(clients)
        test_slash_effect_and_teleport(clients)
        test_targeting_and_combat(clients)
        test_pvp_death_and_respawn(clients)
        test_monster_death_and_respawn(clients)
        test_logout_visibility(clients)
        test_spawn_counts_and_peaceful_monster(clients)
        print("PASS: multiplayer, containers, spells, fluids, combat, death "
              "and autonomous monsters")
        return 0
    finally:
        for client in clients:
            if not client.closed:
                try:
                    client.send(b"\x14")
                except (ConnectionError, OSError, TestFailure):
                    pass
            client.close()


def main(argv):
    host = argv[1] if len(argv) > 1 else "127.0.0.1"
    try:
        return run(host)
    except (TestFailure, ConnectionError, OSError, socket.timeout) as exc:
        print("FAIL: %s" % exc)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
