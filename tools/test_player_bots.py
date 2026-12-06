#!/usr/bin/env python3
"""Live regression for vocation-aware player bots.

The suite is intentionally protocol-facing: a stock 7.70 observer must see
the bots as players, hear their replies, watch them roam/follow, and receive
damage when explicitly challenging one.  ``tools/run_tests.py`` is expected
to provide the disposable server and state directory.
"""

import re
import sys
import time
import urllib.request

from test_game import use_item
from test_map_interactions import item_stack
from test_multiplayer import (
    ACCOUNTS,
    ProtocolClient,
    TestFailure,
    attack_creature,
    combat_distance,
    drain,
    find_chase_test_destination,
    fight_modes,
    look_at,
    place_client_adjacent,
    pump_for,
    pump_until,
    require,
    send_words,
    tile_looks_walkable,
)


OPEN_SQUARE = (32097, 32219, 7)
GRATE_POS = (32097, 32205, 7)
LADDER_POS = (32097, 32205, 8)
LADDER_EXIT = (32097, 32206, 7)
BOT_NAME = "MyBot"
SECOND_BOT_NAME = "OtherBot"
RUNE_BOT_NAME = "RuneBot"
LOGOUT_BOT_NAME = "LogoutBot"
SPAWN_USAGE = "Usage: /spawnbot <k|ek|p|rp|s|ms|d|ed> <8-500> [name]"

FOLLOW_REPLY = "Following and assisting you."
ROAM_REPLY = "I will roam and hunt."
STAY_REPLY = "I will hold this position."
ATTACK_REPLY = "Sparring mode. I am attacking you."


def connect_observer(host):
    observer = ProtocolClient(host, *ACCOUNTS[0])
    observer.connect()
    pump_until(
        [observer],
        lambda: (observer.player_id is not None and observer.pos is not None and
                 observer.stats is not None),
        "observer login",
        timeout=8.0,
    )
    send_words(observer, "/tp %d %d %d" % OPEN_SQUARE)
    pump_until(
        [observer], lambda: observer.pos == OPEN_SQUARE,
        "observer teleport to the open test square",
    )
    drain([observer])
    return observer


def visible_named_creature(client, name):
    wanted = name.lower()
    visible = client.visible_creature_ids()
    for creature_id, creature in client.creatures.items():
        if (creature_id in visible and
                creature.get("name", "").lower() == wanted and
                creature.get("pos") is not None):
            return creature_id
    return None


def bot_position(client, creature_id):
    positions = client.creature_positions(creature_id)
    if positions:
        return next(iter(positions))
    creature = client.creatures.get(creature_id)
    return creature.get("pos") if creature else None


def spawn_bot(client, command, name):
    before_ids = set(client.creatures)
    message_start = len(client.text_messages)
    send_words(client, command)
    pump_until(
        [client],
        lambda: visible_named_creature(client, name) is not None,
        "%s to enter the visible world" % name,
        timeout=8.0,
    )
    pump_until(
        [client],
        lambda: text_message_since(
            client, message_start,
            lambda text: text.startswith("Spawned %s:" % name),
        ) is not None,
        "%s spawn acknowledgement" % name,
        timeout=6.0,
    )
    creature_id = visible_named_creature(client, name)
    require(creature_id not in before_ids,
            "%s reused an already-known creature id" % name)
    require(creature_id != client.player_id,
            "%s reused the observer's creature id" % name)
    creature = client.creatures[creature_id]
    require(creature["looktype"] != 0,
            "%s was serialized as an item outfit" % name)
    require(creature["speed"] > 0,
            "%s was serialized with zero movement speed" % name)
    return creature_id


def assert_requested_identity(client, bot_id):
    position = bot_position(client, bot_id)
    require(position is not None, "%s is not visible for LOOK" % BOT_NAME)
    start = len(client.text_messages)
    client.send(look_at(position, 0))
    expected = re.compile(
        r"^You see %s \(Level 32\)\. (?:He|She) is an elite knight\." %
        re.escape(BOT_NAME), re.IGNORECASE,
    )
    pump_until(
        [client],
        lambda: any(expected.search(text) for _, text in
                    client.text_messages[start:]),
        "level and vocation in the bot LOOK description",
    )


def text_message_since(client, start, predicate):
    for _, text in client.text_messages[start:]:
        if predicate(text):
            return text
    return None


def exact_replies_from(client, start, expected_by_name):
    wanted = dict((name.lower(), text)
                  for name, text in expected_by_name.items())
    found = set()
    for _, speaker, talk_type, text in client.speech[start:]:
        speaker_key = speaker.lower()
        if (speaker_key in wanted and talk_type == 0x01 and
                text.strip() == wanted[speaker_key]):
            found.add(speaker_key)
    return found


def wait_for_exact_reply(client, start, name, expected, description,
                         timeout=6.0):
    pump_until(
        [client],
        lambda: name.lower() in exact_replies_from(
            client, start, {name: expected}),
        description,
        timeout=timeout,
    )


def send_order_and_wait(client, command, name, expected, description,
                        timeout=6.0):
    start = len(client.speech)
    send_words(client, command)
    wait_for_exact_reply(client, start, name, expected, description, timeout)


def greeting_text(client, name, level, vocation):
    return ("Hello, %s. I am %s, a level %d %s. Ask about my job, "
            "equipment, runes or commands." %
            (client.name, name, level, vocation))


def test_spawn_parser_boundaries(client):
    invalid_commands = (
        ("/spawnbot ek 7 TooLow", "TooLow"),
        ("/spawnbot ek 501 TooHigh", "TooHigh"),
        ("/spawnbot bard 32 BadVocation", "BadVocation"),
        ("/spawnbot ek 32 Bad@Name", "Bad@Name"),
    )
    for command, rejected_name in invalid_commands:
        start = len(client.text_messages)
        send_words(client, command)
        pump_until(
            [client],
            lambda: text_message_since(
                client, start, lambda text: text == SPAWN_USAGE,
            ) is not None,
            "usage response for rejected command %r" % command,
            timeout=4.0,
        )
        require(visible_named_creature(client, rejected_name) is None,
                "rejected command unexpectedly spawned %s" % rejected_name)


def test_named_dialogue(client):
    start = len(client.speech)
    send_words(client, "hi %s" % BOT_NAME)
    wait_for_exact_reply(
        client, start, BOT_NAME,
        greeting_text(client, BOT_NAME, 32, "Elite Knight"),
        "targeted bot greeting",
        timeout=6.0,
    )


def bot_moves_since(client, start, bot_id):
    return [move for move in client.moves[start:] if move[0] == bot_id]


def test_named_roam(client, bot_id):
    start = len(client.moves)
    send_order_and_wait(
        client, "/roam %s" % BOT_NAME, BOT_NAME, ROAM_REPLY,
        "named roam acknowledgement",
    )
    pump_until(
        [client],
        lambda: bool(bot_moves_since(client, start, bot_id)),
        "named bot roam step",
        timeout=10.0,
    )
    _, old_pos, new_pos, _ = bot_moves_since(client, start, bot_id)[0]
    require(old_pos[2] == new_pos[2] and
            max(abs(old_pos[0] - new_pos[0]),
                abs(old_pos[1] - new_pos[1])) == 1,
            "roam used a non-adjacent step: %r -> %r" %
            (old_pos, new_pos))
    require(tile_looks_walkable(client, new_pos, allow_creature=True),
            "roam entered a tile the independent client map marks blocked")


def test_named_follow(client, bot_id):
    send_order_and_wait(
        client, "follow me %s" % BOT_NAME, BOT_NAME, FOLLOW_REPLY,
        "named follow acknowledgement",
    )

    destination = find_chase_test_destination(
        client, [client], minimum_distance=5, maximum_distance=7,
    )
    require(destination is not None,
            "no reachable in-view destination for the follow test")
    move_start = len(client.moves)
    send_words(client, "/tp %d %d %d" % destination)
    pump_until([client], lambda: client.pos == destination,
               "observer follow-test teleport")
    pump_until(
        [client], lambda: bot_position(client, bot_id) is not None,
        "named bot to remain observable after the follow-test teleport",
    )
    jumped_distance = combat_distance(bot_position(client, bot_id), client.pos)
    require(jumped_distance >= 3,
            "follow-test destination did not separate observer and bot")

    pump_until(
        [client],
        lambda: (bot_position(client, bot_id) is not None and
                 combat_distance(bot_position(client, bot_id), client.pos) <= 2 and
                 bool(bot_moves_since(client, move_start, bot_id))),
        "named bot to follow the observer",
        timeout=12.0,
    )
    require(combat_distance(bot_position(client, bot_id), client.pos) <
            jumped_distance,
            "follow movement did not reduce distance to the observer")


def opposite_open_target(client, bot_pos, step_dx, step_dy):
    """Find a walkable tile behind a bot's most recent chase direction."""
    perpendicular = (-step_dy, step_dx)
    for distance in (2, 3):
        for lateral in (0, 1, -1):
            candidate = (
                bot_pos[0] - step_dx * distance + perpendicular[0] * lateral,
                bot_pos[1] - step_dy * distance + perpendicular[1] * lateral,
                bot_pos[2],
            )
            if tile_looks_walkable(client, candidate):
                return candidate
    return None


def find_visible_bot_route_destination(client, bot_pos,
                                       minimum_distance=5,
                                       maximum_distance=6):
    """Find a cardinal route that remains inside both observer and bot view."""
    queue = [(bot_pos, 0)]
    visited = set((bot_pos,))
    directions = ((0, -1), (1, 0), (0, 1), (-1, 0))
    while queue:
        position, distance = queue.pop(0)
        if (minimum_distance <= distance <= maximum_distance and
                combat_distance(bot_pos, position) >= minimum_distance and
                position != client.pos and
                tile_looks_walkable(client, position)):
            return position
        if distance >= maximum_distance:
            continue
        for dx, dy in directions:
            candidate = (position[0] + dx, position[1] + dy, position[2])
            in_bot_view = (
                bot_pos[0] - 8 <= candidate[0] <= bot_pos[0] + 9 and
                bot_pos[1] - 6 <= candidate[1] <= bot_pos[1] + 7
            )
            if (candidate in visited or not in_bot_view or
                    candidate == client.pos or
                    not tile_looks_walkable(client, candidate)):
                continue
            visited.add(candidate)
            queue.append((candidate, distance + 1))
    return None


def test_cached_follow_retarget_and_stay(client, bot_id):
    """A cached route must revalidate target movement and mode changes."""
    send_order_and_wait(
        client, "follow me %s" % BOT_NAME, BOT_NAME, FOLLOW_REPLY,
        "cached-path follow acknowledgement",
    )
    destination = find_visible_bot_route_destination(
        client, bot_position(client, bot_id),
    )
    require(destination is not None,
            "no destination for cached follow retarget test")
    first_move_start = len(client.moves)
    send_words(client, "/tp %d %d %d" % destination)
    pump_until([client], lambda: client.pos == destination,
               "cached-path first owner teleport")
    pump_until(
        [client], lambda: bool(bot_moves_since(client, first_move_start, bot_id)),
        "first step of cached follow route", timeout=8.0,
    )
    first_move = bot_moves_since(client, first_move_start, bot_id)[0]
    old_bot_pos, stepped_bot_pos = first_move[1], first_move[2]
    step_dx = stepped_bot_pos[0] - old_bot_pos[0]
    step_dy = stepped_bot_pos[1] - old_bot_pos[1]
    require(step_dx != 0 or step_dy != 0,
            "cached follow emitted a zero-length move")

    retarget = opposite_open_target(
        client, stepped_bot_pos, step_dx, step_dy,
    )
    require(retarget is not None,
            "no opposite walkable tile for cached follow retarget")
    retarget_move_start = len(client.moves)
    send_words(client, "/tp %d %d %d" % retarget)
    pump_until([client], lambda: client.pos == retarget,
               "cached-path opposite owner teleport")

    def moved_toward_retarget():
        for move in bot_moves_since(client, retarget_move_start, bot_id):
            if combat_distance(move[2], retarget) < combat_distance(move[1], retarget):
                return True
        return False

    pump_until([client], moved_toward_retarget,
               "cached path to invalidate after target movement", timeout=6.0)

    # Build another multi-step route, then prove /stay cancels its queued
    # suffix rather than allowing a few stale steps after acknowledgement.
    destination = find_visible_bot_route_destination(
        client, bot_position(client, bot_id),
    )
    require(destination is not None,
            "no destination for cached follow stay test")
    route_start = len(client.moves)
    send_words(client, "/tp %d %d %d" % destination)
    pump_until([client], lambda: client.pos == destination,
               "cached-path stay owner teleport")
    pump_until([client],
               lambda: bool(bot_moves_since(client, route_start, bot_id)),
               "cached route step before stay", timeout=8.0)
    send_order_and_wait(
        client, "stay %s" % BOT_NAME, BOT_NAME, STAY_REPLY,
        "cached-path stay acknowledgement",
    )
    frozen_pos = bot_position(client, bot_id)
    frozen_move_start = len(client.moves)
    pump_for([client], 2.0)
    require(bot_position(client, bot_id) == frozen_pos and
            not bot_moves_since(client, frozen_move_start, bot_id),
            "bot consumed cached chase steps after /stay acknowledgement")


def http_perf(host, reset=False):
    path = "/api/perf?reset=1" if reset else "/api/perf"
    req = urllib.request.Request(
        "http://%s:8080%s" % (host, path),
        headers={"Accept": "text/plain"},
    )
    with urllib.request.urlopen(req, timeout=5) as resp:
        return resp.read().decode("utf-8", "replace")


def parse_bot_path_perf(perf_text):
    match = re.search(
        r"bot BFS:\s+(\d+)\s+calls,\s+(\d+)\s+nodes\s+"
        r"\(([0-9.]+)/call\),\s+(\d+)\s+found,\s+(\d+)\s+failed",
        perf_text,
    )
    require(match is not None,
            "missing bot BFS line in /api/perf:\n%s" % perf_text)
    return (
        int(match.group(2)),
        float(match.group(3)),
        int(match.group(4)),
        int(match.group(5)),
    )


def viewport_bfs_components(client, bot_pos):
    bx, by, bz = bot_pos
    dirs8 = ((0, -1), (1, 0), (0, 1), (-1, 0),
             (-1, 1), (1, 1), (-1, -1), (1, -1))

    def in_bot_view(pos):
        return (pos[2] == bz and
                bx - 8 <= pos[0] <= bx + 9 and
                by - 6 <= pos[1] <= by + 7)

    def static_walkable(pos):
        return tile_looks_walkable(
            client, pos, allow_creature=(pos in (bot_pos, client.pos))
        )

    def walkable(pos):
        return pos == bot_pos or (in_bot_view(pos) and static_walkable(pos))

    dist = {bot_pos: 0}
    queue = [bot_pos]
    while queue:
        cur = queue.pop(0)
        for dx, dy in dirs8:
            nxt = (cur[0] + dx, cur[1] + dy, bz)
            if nxt not in dist and walkable(nxt):
                dist[nxt] = dist[cur] + 1
                queue.append(nxt)

    detour_target = None
    pocket_target = None
    for tx in range(bx - 6, bx + 8):
        for ty in range(by - 4, by + 6):
            candidate = (tx, ty, bz)
            if candidate == bot_pos or not tile_looks_walkable(client, candidate):
                continue
            goals = [
                (tx + dx, ty + dy, bz)
                for dx in (-1, 0, 1)
                for dy in (-1, 0, 1)
                if (dx != 0 or dy != 0) and in_bot_view((tx + dx, ty + dy, bz)) and
                static_walkable((tx + dx, ty + dy, bz))
            ]
            if not goals:
                continue
            reachable_goals = [dist[g] for g in goals if g in dist and g != bot_pos]
            if reachable_goals:
                best_steps = min(reachable_goals)
                cheb_bound = max(0, combat_distance(bot_pos, candidate) - 1)
                if detour_target is None and cheb_bound >= 2 and best_steps > cheb_bound:
                    detour_target = candidate
            elif pocket_target is None and combat_distance(bot_pos, candidate) >= 3:
                pocket = set(goals)
                pqueue = list(goals)
                escaped = False
                while pqueue:
                    pcur = pqueue.pop(0)
                    for dx, dy in dirs8:
                        pnxt = (pcur[0] + dx, pcur[1] + dy, bz)
                        if pnxt == candidate:
                            continue
                        if not in_bot_view(pnxt) or pnxt not in client.tile_things or pnxt == bot_pos:
                            escaped = True
                            break
                        if pnxt not in pocket and static_walkable(pnxt):
                            pocket.add(pnxt)
                            pqueue.append(pnxt)
                            if len(pocket) > 10:
                                escaped = True
                                break
                    if escaped:
                        break
                if not escaped and 1 <= len(pocket) <= 10:
                    pocket_target = candidate
    return detour_target, pocket_target


def nearest_walkable_tile(client, target_pos, bot_pos=None):
    candidates = [
        pos for pos in client.tile_things
        if pos[2] == target_pos[2] and tile_looks_walkable(client, pos) and (
            bot_pos is None or (
                bot_pos[0] - 8 <= pos[0] <= bot_pos[0] + 9 and
                bot_pos[1] - 6 <= pos[1] <= bot_pos[1] + 7
            )
        )
    ]
    if not candidates:
        return None
    return min(candidates, key=lambda pos: combat_distance(pos, target_pos))


def test_pocket_gate_and_obstacle_detour(host, client, bot_id):
    """Verify Approach 1C 12-node pocket gate rejection and Stage 2 A* detours."""
    anchors = (
        (32097, 32205, 7),
        (32100, 32205, 7),
        (32091, 32202, 7),
        (32097, 32198, 7),
        (32097, 32219, 7),
    )
    tested_detour = False
    tested_pocket = False
    for anchor in anchors:
        send_words(client, "/followbot %s" % BOT_NAME)
        cur_bpos = bot_position(client, bot_id)
        if cur_bpos is not None and (abs(cur_bpos[0] - anchor[0]) > 7 or
                                     abs(cur_bpos[1] - anchor[1]) > 5):
            raw_mid = (
                (cur_bpos[0] + anchor[0]) // 2,
                (cur_bpos[1] + anchor[1]) // 2,
                anchor[2],
            )
            mid = nearest_walkable_tile(client, raw_mid, cur_bpos)
            if mid is not None and mid != client.pos:
                send_words(client, "/tp %d %d %d" % mid)
                pump_until([client], lambda m=mid: client.pos == m,
                           "midpoint teleport for bot escort")
                pump_until(
                    [client],
                    lambda m=mid: (bot_position(client, bot_id) is not None and
                                   combat_distance(bot_position(client, bot_id), m) <= 3),
                    "bot arrival near midpoint",
                    timeout=10.0,
                )
        if client.pos != anchor:
            send_words(client, "/tp %d %d %d" % anchor)
            pump_until([client], lambda a=anchor: client.pos == a,
                       "anchor teleport for pathfinder topology scan")
        pump_until(
            [client],
            lambda a=anchor: (bot_position(client, bot_id) is not None and
                              combat_distance(bot_position(client, bot_id), a) <= 2),
            "bot arrival near topology anchor",
            timeout=12.0,
        )
        send_words(client, "/stay %s" % BOT_NAME)
        pump_for([client], 0.3)
        bpos = bot_position(client, bot_id)
        require(bpos is not None, "bot disappeared before topology scan")
        adj = adjacent_open_tile(client, bpos)
        if adj and client.pos != adj:
            send_words(client, "/tp %d %d %d" % adj)
            pump_until([client], lambda p=adj: client.pos == p,
                       "observer alignment beside bot")
        detour, pocket = viewport_bfs_components(client, bpos)

        if not tested_pocket and pocket is not None:
            send_words(client, "/tp %d %d %d" % pocket)
            pump_until([client], lambda p=pocket: client.pos == p,
                       "observer teleport into sealed pocket")
            http_perf(host, reset=True)
            send_words(client, "/followbot %s" % BOT_NAME)
            pump_for([client], 1.1)
            perf_text = http_perf(host)
            _, avg_nodes, found_calls, failed_calls = parse_bot_path_perf(perf_text)
            require(failed_calls >= 1 and found_calls == 0,
                    "sealed pocket unexpectedly found a path:\n%s" % perf_text)
            require(avg_nodes <= 16.0,
                    "12-node pocket gate failed to bound sealed target search "
                    "(%.1f nodes/call):\n%s" % (avg_nodes, perf_text))
            send_words(client, "/stay %s" % BOT_NAME)
            pump_for([client], 0.25)
            return_tile = adj if adj else anchor
            send_words(client, "/tp %d %d %d" % return_tile)
            pump_until([client], lambda r=return_tile: client.pos == r,
                       "observer return from sealed pocket")
            tested_pocket = True
            bpos = bot_position(client, bot_id)
            if bpos is not None:
                detour, _ = viewport_bfs_components(client, bpos)

        if not tested_detour and detour is not None:
            send_words(client, "/tp %d %d %d" % detour)
            pump_until([client], lambda d=detour: client.pos == d,
                       "observer teleport behind obstacle for A* detour")
            http_perf(host, reset=True)
            send_words(client, "/followbot %s" % BOT_NAME)
            pump_until(
                [client],
                lambda d=detour: (bot_position(client, bot_id) is not None and
                                  combat_distance(bot_position(client, bot_id), d) <= 1),
                "bot to detour around multi-tile obstacle via Stage 2 Chebyshev A*",
                timeout=12.0,
            )
            perf_text = http_perf(host)
            total_nodes, _, found_calls, _ = parse_bot_path_perf(perf_text)
            require(found_calls >= 1 and total_nodes >= 1,
                    "obstacle detour did not exercise pathfinding:\n%s" % perf_text)
            tested_detour = True

        if tested_detour and tested_pocket:
            break

    require(tested_detour,
            "could not locate a multi-tile obstacle detour inside Rookgaard viewports")
    require(tested_pocket,
            "could not locate a sealed <=10-tile pocket inside Rookgaard viewports")
    end_bpos = bot_position(client, bot_id)
    if end_bpos is not None and (abs(end_bpos[0] - GRATE_POS[0]) > 7 or
                                 abs(end_bpos[1] - GRATE_POS[1]) > 5):
        raw_mid = ((end_bpos[0] + GRATE_POS[0]) // 2,
                   (end_bpos[1] + GRATE_POS[1]) // 2, GRATE_POS[2])
        mid = nearest_walkable_tile(client, raw_mid, end_bpos)
        if mid is not None and mid != client.pos:
            send_words(client, "/followbot %s" % BOT_NAME)
            send_words(client, "/tp %d %d %d" % mid)
            pump_until([client], lambda m=mid: client.pos == m,
                       "midpoint return toward sewer grate")
            pump_until(
                [client],
                lambda m=mid: (bot_position(client, bot_id) is not None and
                               combat_distance(bot_position(client, bot_id), m) <= 3),
                "bot return toward sewer grate",
                timeout=10.0,
            )


def test_grate_and_ladder_follow(client, bot_id):
    send_order_and_wait(
        client, "follow me %s" % BOT_NAME, BOT_NAME, FOLLOW_REPLY,
        "grate follow acknowledgement",
    )
    send_words(client, "/tp %d %d %d" % GRATE_POS)
    pump_until([client], lambda: client.pos == GRATE_POS,
               "owner teleport to sewer grate")
    pump_until(
        [client],
        lambda: (bot_position(client, bot_id) is not None and
                 combat_distance(bot_position(client, bot_id), GRATE_POS) <= 2),
        "following bot to reach the upper grate",
        timeout=12.0,
    )

    grate_stack = item_stack(client, GRATE_POS, 435)
    require(grate_stack >= 0, "original-map sewer grate is missing")
    lower_move_start = len(client.moves)
    client.send(use_item(GRATE_POS, 435, grate_stack, 0))
    pump_until([client], lambda: client.pos == LADDER_POS,
               "owner sewer-grate descent")

    lower_wait = find_chase_test_destination(
        client, [client], minimum_distance=2, maximum_distance=3,
    )
    require(lower_wait is not None and lower_wait[2] == LADDER_POS[2],
            "no reachable lower-floor waiting tile near the ladder")
    send_words(client, "/tp %d %d %d" % lower_wait)
    pump_until([client], lambda: client.pos == lower_wait,
               "owner lower-floor positioning")
    pump_until(
        [client],
        lambda: any(move[2][2] == LADDER_POS[2] and
                    move[2] != LADDER_POS
                    for move in bot_moves_since(client, lower_move_start,
                                                bot_id)),
        "bot to descend through the sewer grate and leave the ladder tile",
        timeout=12.0,
    )
    send_order_and_wait(
        client, "stay %s" % BOT_NAME, BOT_NAME, STAY_REPLY,
        "lower-floor stay acknowledgement",
    )

    send_words(client, "/tp %d %d %d" % LADDER_POS)
    pump_until([client], lambda: client.pos == LADDER_POS,
               "owner return to lower ladder")
    ladder_stack = item_stack(client, LADDER_POS, 1948)
    require(ladder_stack >= 0, "original-map ladder is missing")
    client.send(use_item(LADDER_POS, 1948, ladder_stack, 0))
    pump_until([client], lambda: client.pos == LADDER_EXIT,
               "owner ladder ascent")
    upper_wait = adjacent_open_tile(client, LADDER_EXIT)
    require(upper_wait is not None,
            "no free upper-floor tile beside the ladder exit")
    send_words(client, "/tp %d %d %d" % upper_wait)
    pump_until([client], lambda: client.pos == upper_wait,
               "owner clearing the ladder exit")
    # The order is issued across floors, so its spatial acknowledgement is
    # intentionally out of hearing range. The observed ladder arrival is the
    # authoritative acknowledgement for this transition-specific case.
    send_words(client, "/followbot %s" % BOT_NAME)
    pump_until(
        [client],
        lambda: bot_position(client, bot_id) == LADDER_EXIT,
        "bot to climb the real ladder",
        timeout=12.0,
    )


def test_wildcard(client, first_bot_id):
    # Successful bot creation is deliberately throttled so repeatedly
    # creating/dismissing actors cannot churn the shared container pool.
    pump_for([client], 3.1)
    second_bot_id = spawn_bot(
        client, "/spawnbot rp 28 %s" % SECOND_BOT_NAME, SECOND_BOT_NAME,
    )

    speech_start = len(client.speech)
    send_words(client, "hi *")
    expected = {
        BOT_NAME: greeting_text(client, BOT_NAME, 32, "Elite Knight"),
        SECOND_BOT_NAME: greeting_text(
            client, SECOND_BOT_NAME, 28, "Royal Paladin"),
    }
    pump_until(
        [client],
        lambda: set(name.lower() for name in expected).issubset(
            exact_replies_from(client, speech_start, expected)),
        "wildcard greeting replies from both bots",
        timeout=8.0,
    )

    move_start = len(client.moves)
    speech_start = len(client.speech)
    send_words(client, "/roam *")
    expected = {BOT_NAME: ROAM_REPLY, SECOND_BOT_NAME: ROAM_REPLY}
    pump_until(
        [client],
        lambda: set(name.lower() for name in expected).issubset(
            exact_replies_from(client, speech_start, expected)),
        "wildcard roam acknowledgements from both bots",
        timeout=8.0,
    )
    pump_until(
        [client],
        lambda: (bool(bot_moves_since(client, move_start, first_bot_id)) and
                 bool(bot_moves_since(client, move_start, second_bot_id))),
        "wildcard roam steps from both bots",
        timeout=12.0,
    )
    return second_bot_id


def test_ranged_kiting(client, bot_id):
    send_order_and_wait(
        client, "follow me %s" % SECOND_BOT_NAME,
        SECOND_BOT_NAME, FOLLOW_REPLY,
        "ranged bot follow acknowledgement",
    )
    send_words(client, "/tp %d %d %d" % OPEN_SQUARE)
    pump_until([client], lambda: client.pos == OPEN_SQUARE,
               "observer return for ranged kiting")
    pump_until(
        [client],
        lambda: (bot_position(client, bot_id) is not None and
                 combat_distance(bot_position(client, bot_id), client.pos) <= 2),
        "ranged bot to catch up before kiting",
        timeout=12.0,
    )

    bot_pos = bot_position(client, bot_id)
    adjacent = adjacent_open_tile(client, bot_pos)
    require(adjacent is not None,
            "no open adjacent tile for ranged kiting test")
    send_words(client, "/tp %d %d %d" % adjacent)
    pump_until([client], lambda: client.pos == adjacent,
               "observer adjacent to ranged bot")
    pump_until(
        [client],
        lambda: (bot_position(client, bot_id) is not None and
                 combat_distance(bot_position(client, bot_id), client.pos) == 1),
        "ranged bot and observer adjacency",
        timeout=4.0,
    )

    initial_distance = combat_distance(bot_position(client, bot_id), client.pos)
    move_start = len(client.moves)
    send_order_and_wait(
        client, "attackme %s" % SECOND_BOT_NAME,
        SECOND_BOT_NAME, ATTACK_REPLY,
        "ranged bot attack acknowledgement",
    )
    pump_until(
        [client],
        lambda: (bot_position(client, bot_id) is not None and
                 combat_distance(bot_position(client, bot_id), client.pos) >
                 initial_distance and
                 bool(bot_moves_since(client, move_start, bot_id))),
        "ranged bot to create fighting distance",
        timeout=8.0,
    )
    send_order_and_wait(
        client, "stay %s" % SECOND_BOT_NAME,
        SECOND_BOT_NAME, STAY_REPLY,
        "ranged bot stop acknowledgement",
    )
    pump_for([client], 0.4)
    send_words(client, "!fullheal")
    pump_until(
        [client],
        lambda: (client.stats is not None and
                 client.stats["health"] == client.stats["max_health"]),
        "observer heal after ranged kiting",
    )


def reported_rune_count(client, start):
    pattern = re.compile(r"currently carry (\d+) charges or rune items",
                         re.IGNORECASE)
    for _, speaker, talk_type, text in client.speech[start:]:
        if speaker.lower() != RUNE_BOT_NAME.lower() or talk_type != 0x01:
            continue
        match = pattern.search(text)
        if match:
            return int(match.group(1))
    return None


def ask_rune_count(client):
    start = len(client.speech)
    send_words(client, "runes %s" % RUNE_BOT_NAME)
    pump_until(
        [client],
        lambda: reported_rune_count(client, start) is not None,
        "caster bot rune inventory reply",
        timeout=6.0,
    )
    return reported_rune_count(client, start)


def test_idle_rune_work(client):
    pump_for([client], 3.1)
    spawn_bot(client, "/spawnbot ed 30 %s" % RUNE_BOT_NAME,
              RUNE_BOT_NAME)
    send_order_and_wait(
        client, "stay %s" % RUNE_BOT_NAME, RUNE_BOT_NAME, STAY_REPLY,
        "caster stay acknowledgement",
    )
    before = ask_rune_count(client)
    observed = [before]
    # The first attempt is due at eight seconds; later attempts deliberately
    # jitter between twelve and twenty-four seconds. Cover one full retry
    # window so a slow CI machine cannot sample just after the first craft.
    deadline = time.monotonic() + 28.0
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        pump_for([client], min(1.0, remaining))
        after = ask_rune_count(client)
        observed.append(after)
        if after > before:
            return
    raise TestFailure(
        "idle elder druid did not turn a blank rune into its preferred rune "
        "within 28 seconds (reported counts: %s)" % observed)


def test_bot_listing(client):
    expected_entries = (
        "MyBot [Elite Knight 32, roam];",
        "OtherBot [Royal Paladin 28, stay];",
        "RuneBot [Elder Druid 30, stay];",
    )
    start = len(client.text_messages)
    send_words(client, "/bots")

    def complete_listing():
        return text_message_since(
            client, start,
            lambda text: (text.startswith("Your bots:") and
                          all(entry in text for entry in expected_entries)),
        )

    pump_until([client], lambda: complete_listing() is not None,
               "complete /bots ownership listing", timeout=6.0)


def test_default_name_and_dismiss(client):
    # Ensure the successful-spawn throttle cannot mask this parser/lifecycle
    # check with a cooldown response from the preceding caster creation.
    pump_for([client], 3.1)
    before_ids = set(client.creatures)
    message_start = len(client.text_messages)
    send_words(client, "/spawnbot k 8")
    spawn_pattern = re.compile(
        r"^Spawned (Knight Bot \d+): level 8 Knight with vocation equipment\.")

    def default_spawn_message():
        return text_message_since(
            client, message_start, lambda text: spawn_pattern.search(text),
        )

    pump_until([client], lambda: default_spawn_message() is not None,
               "default-name spawn acknowledgement", timeout=8.0)
    match = spawn_pattern.search(default_spawn_message())
    default_name = match.group(1)
    pump_until(
        [client],
        lambda: visible_named_creature(client, default_name) is not None,
        "default-named bot to enter the visible world",
        timeout=8.0,
    )
    default_id = visible_named_creature(client, default_name)
    require(default_id not in before_ids,
            "default-named bot reused an already-known creature id")

    list_start = len(client.text_messages)
    send_words(client, "/bots")
    expected_entry = "%s [Knight 8, follow/assist];" % default_name
    pump_until(
        [client],
        lambda: text_message_since(
            client, list_start,
            lambda text: (text.startswith("Your bots:") and
                          expected_entry in text),
        ) is not None,
        "default-named bot in /bots listing",
        timeout=6.0,
    )

    dismiss_start = len(client.text_messages)
    send_words(client, "/dismissbot %s" % default_name)
    pump_until(
        [client],
        lambda: text_message_since(
            client, dismiss_start,
            lambda text: text == "Selected bot(s) dismissed.",
        ) is not None,
        "named /dismissbot acknowledgement",
        timeout=6.0,
    )
    pump_until(
        [client],
        lambda: default_id not in client.visible_creature_ids(),
        "dismissed default-named bot removal",
        timeout=6.0,
    )


def adjacent_open_tile(client, position):
    x, y, z = position
    for dx, dy in ((0, -1), (1, 0), (0, 1), (-1, 0),
                   (1, -1), (1, 1), (-1, 1), (-1, -1)):
        candidate = (x + dx, y + dy, z)
        if tile_looks_walkable(client, candidate):
            return candidate
    return None


def test_named_attack(client, bot_id):
    # Return to the known non-PZ square and let the named bot catch up before
    # challenging it.  This avoids coupling the damage assertion to the roam
    # test's random direction.
    # The bot may have roamed beyond speech range during the rune test. Slash
    # orders still reach an owned bot globally; verify the spoken reply after
    # it has caught up and is audible again.
    send_words(client, "/followbot %s" % BOT_NAME)
    send_words(client, "/tp %d %d %d" % OPEN_SQUARE)
    pump_until([client], lambda: client.pos == OPEN_SQUARE,
               "observer return to non-PZ combat square")
    pump_until(
        [client],
        lambda: (bot_position(client, bot_id) is not None and
                 combat_distance(bot_position(client, bot_id), client.pos) <= 2),
        "named bot to catch up before combat",
        timeout=12.0,
    )
    send_order_and_wait(
        client, "follow me %s" % BOT_NAME, BOT_NAME, FOLLOW_REPLY,
        "pre-combat follow acknowledgement",
    )

    bot_pos = bot_position(client, bot_id)
    combat_pos = adjacent_open_tile(client, bot_pos)
    require(combat_pos is not None,
            "no open tile adjacent to the named bot for combat")
    if client.pos != combat_pos:
        send_words(client, "/tp %d %d %d" % combat_pos)
        pump_until([client], lambda: client.pos == combat_pos,
                   "observer positioning beside attacking bot")

    send_words(client, "!fullheal")
    pump_until(
        [client],
        lambda: (client.stats is not None and
                 client.stats["health"] == client.stats["max_health"]),
        "observer full heal before bot attack",
    )
    starting_health = client.stats["health"]
    speech_start = len(client.speech)
    send_words(client, "attackme %s" % BOT_NAME)
    wait_for_exact_reply(
        client, speech_start, BOT_NAME, ATTACK_REPLY,
        "named attack acknowledgement",
    )
    pump_until(
        [client],
        lambda: (client.stats is not None and
                 client.stats["health"] < starting_health),
        "vocation bot to damage its explicit challenger",
        timeout=15.0,
    )

    # A successful swing establishes the normal two-second combat cooldown.
    # Repeating either spelling of the attack order must select the target
    # without making that future timer immediately ready again.  A blocked
    # early swing is observable even when it rolls zero damage because it
    # emits the puff effect at the victim's tile.
    send_words(client, "!fullheal")
    pump_until(
        [client],
        lambda: (client.stats is not None and
                 client.stats["health"] == client.stats["max_health"]),
        "observer heal before repeated attack-order cooldown check",
    )
    pump_for([client], 0.1)
    effect_start = len(client.magic_effects)
    cooldown_position = client.pos
    send_words(client, "attackme %s" % BOT_NAME)
    pump_for([client], 0.3)
    send_words(client, "/attackbot %s" % BOT_NAME)
    pump_for([client], 0.4)
    early_effects = [
        effect for position, effect in client.magic_effects[effect_start:]
        if position == cooldown_position
    ]
    require(not early_effects,
            "repeated attackme//attackbot bypassed the two-second cooldown")
    require(client.stats["health"] == client.stats["max_health"],
            "repeated attack order dealt damage before the cooldown expired")

    send_order_and_wait(
        client, "stay %s" % BOT_NAME, BOT_NAME, STAY_REPLY,
        "post-combat stay acknowledgement",
    )
    # Let any packet already emitted by the damaging combat tick arrive before
    # healing, then prove that clearing the target keeps the heal intact.
    pump_for([client], 0.4)
    send_words(client, "!fullheal")
    pump_until(
        [client],
        lambda: (client.stats is not None and
                 client.stats["health"] == client.stats["max_health"]),
        "observer post-combat full heal",
    )
    pump_for([client], 0.8)
    require(client.stats["health"] == client.stats["max_health"],
            "named bot kept attacking after the stay order")


def test_autonomous_population(client):
    before = set(client.creatures)
    enable_start = len(client.text_messages)
    send_words(client, "/botauto 1")
    pump_until(
        [client],
        lambda: text_message_since(
            client, enable_start,
            lambda text: text == "Autonomous bot population target: 1.",
        ) is not None,
        "/botauto enable acknowledgement",
        timeout=6.0,
    )

    def new_autonomous_bot():
        visible = client.visible_creature_ids()
        for creature_id, creature in client.creatures.items():
            if (creature_id not in before and creature_id in visible and
                    " bot " in (" " + creature.get("name", "").lower() + " ")):
                return creature_id
        return None

    pump_until([client], lambda: new_autonomous_bot() is not None,
               "autonomous world bot spawn", timeout=8.0)
    autonomous_id = new_autonomous_bot()
    require(autonomous_id != client.player_id,
            "autonomous bot reused the observer creature id")
    disable_start = len(client.text_messages)
    send_words(client, "/botauto 0")
    pump_until(
        [client],
        lambda: text_message_since(
            client, disable_start,
            lambda text: text == "Autonomous bot population target: 0.",
        ) is not None,
        "/botauto disable acknowledgement",
        timeout=6.0,
    )
    pump_until([client],
               lambda: autonomous_id not in client.visible_creature_ids(),
               "autonomous world bot removal", timeout=6.0)


def test_owner_disconnect_stops_assist(host):
    owner = ProtocolClient(host, *ACCOUNTS[1])
    victim = ProtocolClient(host, *ACCOUNTS[2])
    owner.connect()
    victim.connect()
    try:
        pump_until(
            [owner, victim],
            lambda: (owner.player_id is not None and owner.pos is not None and
                     victim.player_id is not None and victim.pos is not None),
            "secondary players to enter the world",
            timeout=8.0,
        )
        send_words(victim, "/tp 32109 32205 7")
        pump_until([owner, victim],
                   lambda: victim.pos == (32109, 32205, 7),
                   "disconnect-test victim outside protection zone")
        place_client_adjacent(
            owner, victim, [owner, victim],
            "disconnect-test owner adjacent to victim",
        )

        bot_id = spawn_bot(
            owner, "/spawnbot ek 25 %s" % LOGOUT_BOT_NAME,
            LOGOUT_BOT_NAME,
        )
        send_order_and_wait(
            owner, "follow me %s" % LOGOUT_BOT_NAME,
            LOGOUT_BOT_NAME, FOLLOW_REPLY,
            "disconnect-test follow acknowledgement",
        )
        pump_until(
            [owner, victim],
            lambda: (bot_position(owner, bot_id) is not None and
                     combat_distance(bot_position(owner, bot_id), owner.pos) <= 2),
            "owned bot to catch up before assisted PvP",
            timeout=12.0,
        )

        send_words(victim, "!fullheal")
        pump_until(
            [owner, victim],
            lambda: (victim.stats is not None and
                     victim.stats["health"] == victim.stats["max_health"]),
            "disconnect-test victim full heal",
        )
        owner.send(fight_modes(1, 0, 0))
        owner.send(attack_creature(victim.player_id))
        pump_until(
            [owner, victim],
            lambda: victim.creatures.get(
                owner.player_id, {}).get("skull") == 3,
            "owned PvP target to register before abrupt disconnect",
            timeout=6.0,
        )
        pump_for([owner, victim], 0.6)

        # Closing the socket exercises leave_game_world rather than the
        # ordinary fight-locked logout command.
        owner.close()
        pump_until(
            [victim],
            lambda: owner.player_id not in victim.visible_creature_ids(),
            "disconnected owner removal",
            timeout=6.0,
        )
        require(bot_id in victim.visible_creature_ids(),
                "owned bot disappeared instead of entering neutral roam")
        pump_for([victim], 0.5)
        send_words(victim, "!fullheal")
        pump_until(
            [victim],
            lambda: (victim.stats is not None and
                     victim.stats["health"] == victim.stats["max_health"]),
            "victim heal after owner disconnect",
        )
        pump_for([victim], 2.6)
        require(victim.stats["health"] == victim.stats["max_health"],
                "owned bot continued assisted PvP after its owner disconnected")
    finally:
        owner.close()
        victim.close()


def run(host):
    client = connect_observer(host)
    try:
        test_spawn_parser_boundaries(client)
        print("PASS: /spawnbot rejects out-of-range, unknown, and malformed input")

        bot_id = spawn_bot(
            client, "/spawnbot ek 32 %s" % BOT_NAME, BOT_NAME,
        )
        assert_requested_identity(client, bot_id)
        print("PASS: /spawnbot creates a visible level-32 elite knight player")

        test_named_dialogue(client)
        print("PASS: hi <name> receives visible player speech")

        test_named_roam(client, bot_id)
        print("PASS: /roam <name> makes a valid autonomous step")

        test_named_follow(client, bot_id)
        print("PASS: follow me <name> acknowledges and closes distance")

        test_cached_follow_retarget_and_stay(client, bot_id)
        print("PASS: cached follow paths revalidate retarget and stay commands")

        test_pocket_gate_and_obstacle_detour(host, client, bot_id)
        print("PASS: 12-node pocket gate bounds sealed targets and A* detours obstacles")

        test_grate_and_ladder_follow(client, bot_id)
        print("PASS: following bot uses the original sewer grate and ladder")

        ranged_bot_id = test_wildcard(client, bot_id)
        print("PASS: '*' fans greeting and roam out to every bot")

        test_ranged_kiting(client, ranged_bot_id)
        print("PASS: ranged player AI backs away to create fighting distance")

        test_idle_rune_work(client)
        print("PASS: idle elder druid consumes a blank and makes a real rune")

        test_bot_listing(client)
        print("PASS: /bots reports owned bots with vocation, level, and mode")

        test_named_attack(client, bot_id)
        print("PASS: attackme damages the speaker, then stay stops combat cleanly")

        test_default_name_and_dismiss(client)
        print("PASS: omitted name is generated and /dismissbot removes that actor")

        test_autonomous_population(client)
        print("PASS: /botauto maintains and removes an autonomous population")

        test_owner_disconnect_stops_assist(host)
        print("PASS: owned bot drops assisted PvP when its owner disconnects")
        return 0
    finally:
        if not client.closed:
            try:
                client.send(b"\x14")
                pump_for([client], 0.2)
            except (ConnectionError, OSError, TestFailure):
                pass
        client.close()


if __name__ == "__main__":
    host = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
    try:
        sys.exit(run(host))
    except (ConnectionError, OSError, TestFailure) as exc:
        print("PLAYER BOT TEST FAILED: %s" % exc, file=sys.stderr)
        sys.exit(1)
