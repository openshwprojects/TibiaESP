#!/usr/bin/env python3
"""Live regression for /play character setup, supplies, hunts and persistence.

Run against a server with disposable state (tools/run_tests.py does this).
This suite never starts, stops, or deletes state belonging to a server.
"""

import re
import sys

from test_game import CLIENT_ITEM_FLAGS, use_item
from test_map_interactions import use_item_ex
from test_multiplayer import (
    ACCOUNTS, ProtocolClient, TestFailure, drain, look_at, pump_for,
    pump_until, require, send_words,
)


TEMPLE = (32097, 32219, 7)
READY = re.compile(
    r"^Ready: level (\d+) (.+?)\. Hunting (.+?) at (\d+), (\d+), (\d+)\."
)
VOCATIONS = {
    "k": ("Knight", "knight"),
    "ek": ("Elite Knight", "knight"),
    "p": ("Paladin", "paladin"),
    "rp": ("Royal Paladin", "paladin"),
    "s": ("Sorcerer", "mage"),
    "ms": ("Master Sorcerer", "mage"),
    "d": ("Druid", "mage"),
    "ed": ("Elder Druid", "mage"),
}


def connect(host):
    client = ProtocolClient(host, *ACCOUNTS[0])
    client.connect()
    pump_until([client], lambda: client.pos is not None and
               client.stats is not None and client.skills is not None,
               "play-test login", timeout=8)
    drain([client])
    return client


def wait_message(client, start, predicate, description):
    try:
        pump_until([client], lambda: any(predicate(text) for _, text in
                   client.text_messages[start:]), description)
    except TestFailure as exc:
        raise TestFailure("%s; server messages: %r" %
                          (exc, client.text_messages[start:])) from exc
    return next(text for _, text in client.text_messages[start:]
                if predicate(text))


def go_temple(client):
    if client.pos != TEMPLE:
        send_words(client, "/tp %d %d %d" % TEMPLE)
        pump_until([client], lambda: client.pos == TEMPLE, "safe temple")
    drain([client])


def check_vocation(client, vocation):
    start = len(client.text_messages)
    client.send(look_at(client.pos, 0))
    message = wait_message(client, start, lambda text:
                           text.startswith("You see yourself"), "self look")
    require(re.search(r"\bYou are (?:a|an) %s\." % re.escape(vocation),
                      message, re.IGNORECASE) is not None,
            "Wrong vocation in self look: %s" % message)


def open_container_path(client, path):
    """Resolve a backpack-relative path using a single reusable window."""
    backpack = client.inventory.get(3)
    require(backpack is not None, "Missing equipped backpack")
    client.containers.pop(0, None)
    client.send(use_item((0xFFFF, 3, 0), backpack[0], 0, 0))
    pump_until([client], lambda: 0 in client.containers, "play backpack")
    for index in path:
        item = client.containers[0]["items"][index]
        require(0x04 in CLIENT_ITEM_FLAGS.get(item[0], ()),
                "Non-container in supply path %r" % (path,))
        client.containers.pop(0, None)
        client.send(use_item((0xFFFF, 0x40, index), item[0], 0, 0))
        pump_until([client], lambda: 0 in client.containers,
                   "nested play container")
    return client.containers[0]


def item_position(client, path):
    open_container_path(client, path[:-1])
    return (0xFFFF, 0x40, path[-1])


def open_kit(client):
    """Read every supply bag, even when the kit exceeds 16 open windows."""
    pending = [()]
    tree, items = [], []
    while pending:
        path = pending.pop(0)
        require(len(tree) < 320, "Unexpectedly large or cyclic supply tree")
        container = open_container_path(client, path)
        contents = tuple(container["items"])
        require(len(contents) <= container["capacity"],
                "Overfilled container at %r" % (path,))
        tree.append((path, container["item"], contents))
        for index, item in enumerate(contents):
            item_path = path + (index,)
            items.append((item, item_path))
            if 0x04 in CLIENT_ITEM_FLAGS.get(item[0], ()):
                pending.append(item_path)
    return tuple(tree), items


def check_kit(client, level, family, inspect_supplies=True):
    for slot in (1, 2, 3, 4, 5, 7, 8):
        require(client.inventory.get(slot, (0,))[0] != 0,
                "Missing equipment slot %d: %r" % (slot, client.inventory))
    require(client.inventory.get(9, (0,))[0] in
            ((3052, 3089) if level < 40 else (3098, 3100)),
            "Missing equipped recovery ring")
    if family == "paladin":
        weapon = client.inventory[5][0]
        ammo = client.inventory.get(10, (0, 0))
        require(weapon in (3349, 3350), "Paladin has no bow/crossbow")
        require(ammo[0] in ((3447,) if weapon == 3350 else (3446, 3450))
                and ammo[1] > 0, "Paladin ammunition does not match weapon")
        require(client.inventory.get(6, (0,))[0] == 0,
                "Paladin has an incompatible shield equipped")
    else:
        require(client.inventory.get(6, (0,))[0] != 0, "Missing shield")
        require(client.inventory.get(10, (0,))[0] == 3047,
                "Magic light wand must be lit and equipped in the arrow slot")
    maximum_capacity = 470 + (level - 8) * {
        "knight": 25, "paladin": 20, "mage": 10,
    }[family]
    require(maximum_capacity // 20 - 1 <= client.stats["capacity"] <=
            maximum_capacity // 10 + 3,
            "Kit must fill 90-95%% of %d oz capacity; %d oz remains" %
            (maximum_capacity, client.stats["capacity"]))
    if not inspect_supplies:
        # Large kits are exhaustively traversed in the offline catalog suite;
        # keep the live network run focused on real use and persistence.
        return (), []
    tree, items = open_kit(client)
    ids = [item[0] for item, _ in items]
    for item_id in (3003, 3457, 3035, 3725, 3153, 3148):
        require(item_id in ids, "Missing utility/supply item %d" % item_id)
    spare_rings = sum(item_id in (3049, 3051, 3052, 3053, 3086, 3088,
                                 3089, 3090, 3098, 3100) for item_id in ids)
    require(spare_rings >= 2, "Missing spare recovery/utility rings")
    if family == "paladin":
        require(3046 in ids, "Paladin must carry a spare magic light wand")
    healing = 3152 if level < 25 else 3160
    require(ids.count(healing) >= 2, "Missing healing-rune supply")
    require(ids.count(2874) >= 3 and all(item[1] == 7 for item, _ in items
                                      if item[0] == 2874),
            "Mana supply must contain filled mana-fluid vials")
    if level >= 25:
        require(ids.count(healing) >= 10 and ids.count(2874) >= 10,
                "Level %d has too few healing runes or mana fluids" % level)
        if family == "paladin":
            require(sum(item[1] for item, _ in items if item[0] == ammo[0]) >= 150,
                    "Paladin lacks reserve ammunition")
    attack_runes = {3174} if level < 15 else {3198}
    if level >= 23:
        attack_runes.add(3191)
    if level >= 31:
        attack_runes.add(3200)
    if level >= 45:
        attack_runes.add(3155)
    require(any(item_id in attack_runes for item_id in ids),
            "Missing level-appropriate attack runes")
    if family == "mage" and level >= 31:
        require(3191 in ids or 3200 in ids, "Missing mage area runes")
    require(client.stats["capacity"] > 0, "Kit leaves no carrying capacity")
    return tree, items


def play(client, level, alias, argument=None, inspect_hunt=True,
         inspect_supplies=True):
    vocation, family = VOCATIONS[alias]
    before_stats = len(client.stats_events)
    before_messages = len(client.text_messages)
    send_words(client, "/play %d %s" % (level, argument or alias))
    message = wait_message(client, before_messages,
                           lambda text: READY.match(text) is not None or
                           text.startswith(("Usage: /play", "No suitable reachable hunt",
                                            "The hunt's monster", "Could not prepare")),
                           "/play %d %s" % (level, argument or alias))
    match = READY.match(message)
    require(match is not None, "Setup failed: %s" % message)
    require(int(match.group(1)) == level and match.group(2) == vocation,
            "Wrong setup summary: %s" % message)
    destination = tuple(int(match.group(i)) for i in (4, 5, 6))
    require(client.pos == destination and client.pos != TEMPLE,
            "Setup did not move to the announced hunt: %r" % (client.pos,))
    hp_gain, mana_gain = {"knight": (15, 5), "paladin": (10, 15),
                          "mage": (5, 30)}[family]
    hp, mana = 185 + (level - 8) * hp_gain, 35 + (level - 8) * mana_gain
    experience = 50 * (level - 1) * ((level - 1) ** 2 - 3 * (level - 1) + 8) // 3
    require(any(stats["level"] == level and stats["experience"] == experience
                and stats["health"] == stats["max_health"] == hp
                and stats["mana"] == stats["max_mana"] == mana
                for stats in client.stats_events[before_stats:]),
            "Setup did not send the requested fully healed level: %r" %
            client.stats_events[before_stats:])
    require(not client.containers, "Setup left old container windows open")
    if inspect_hunt:
        hunt = match.group(3).lower()

        def visible_target():
            return any(creature.get("name", "").lower() == hunt and
                       creature.get("pos") and creature["pos"][2] == destination[2]
                       and max(abs(creature["pos"][0] - destination[0]),
                               abs(creature["pos"][1] - destination[1])) <= 8
                       for creature in client.creatures.values())

        pump_until([client], visible_target, "natural %s at selected hunt" % hunt,
                   timeout=8)
    go_temple(client)
    check_vocation(client, vocation)
    tree, items = check_kit(client, level, family, inspect_supplies)
    if family == "knight":
        require(max(client.skills[index][0] for index in (1, 2, 3)) > 10,
                "Knight was not given melee training")
    elif family == "paladin":
        require(client.skills[4][0] > 10, "Paladin was not given distance training")
    return tree, items


def invalid_commands(client):
    send_words(client, "!fullheal")
    drain([client])
    before = (client.pos, dict(client.stats), dict(client.inventory),
              tuple(client.skills), open_kit(client)[0])
    for command in ("/play", "/play 25", "/play ek 25", "/play 7 ek",
                    "/play 501 ek", "/play -1 ek", "/play 25.5 ek",
                    "/play 25junk ek", "/play 999999999999999999999 ek",
                    "/play 25 ninja", "/play 25 ek extra", "/play 25 none"):
        start = len(client.text_messages)
        send_words(client, command)
        wait_message(client, start, lambda text: text.startswith("Usage: /play"),
                     "validation of %r" % command)
        after = (client.pos, dict(client.stats), dict(client.inventory),
                 tuple(client.skills), open_kit(client)[0])
        require(after == before, "Invalid command changed character: %s" % command)
    print("PASS: invalid /play input preserves character and inventory")


def use_supplies(client, items):
    healing, healing_path = next((item, path) for item, path in items
                                 if item[0] in (3152, 3160))
    healing_pos = item_position(client, healing_path)
    send_words(client, "/hp 10")
    pump_until([client], lambda: client.stats["health"] == 10, "test injury")
    client.send(use_item_ex(healing_pos, healing[0], 0, (0xFFFF, 0, 0), 0, 0))
    pump_until([client], lambda: client.stats["health"] > 10,
               "equipped healing rune works")
    pump_for([client], 1.2)
    _, items = open_kit(client)
    vial, vial_path = next((item, path) for item, path in items if item == (2874, 7))
    vial_pos = item_position(client, vial_path)
    send_words(client, "/mana 0")
    pump_until([client], lambda: client.stats["mana"] == 0, "test mana drain")
    client.send(use_item(vial_pos, vial[0], 0, 0))
    pump_until([client], lambda: client.stats["mana"] > 0 and
               client.containers[vial_pos[1] & 0x0F]["items"][vial_pos[2]] == (2874, 0),
               "equipped mana fluid works")
    print("PASS: supplied healing rune and mana fluid work in gameplay")


def run(host):
    client = connect(host)
    try:
        # Both bounds and downward level/vocation changes use real game packets.
        for level, alias in ((25, "ek"), (500, "ms"), (8, "k"), (20, "p"),
                             (60, "rp"), (120, "s"), (250, "ed"), (40, "d")):
            play(client, level, alias, inspect_supplies=level <= 100)
        print("PASS: all short aliases, level bounds, gear tiers and natural hunts")
        for alias, (name, _) in VOCATIONS.items():
            argument = "  " + name.swapcase().replace(" ", " \t ") + "  "
            play(client, 25, alias, argument, inspect_hunt=False)
        print("PASS: full vocation names accept case and whitespace variations")
        for number, alias in enumerate(("k", "p", "s", "d", "ek", "rp", "ms", "ed"), 1):
            play(client, 25, alias, str(number), inspect_hunt=False)
        print("PASS: numeric vocation aliases 1 through 8")
        invalid_commands(client)
        _, items = open_kit(client)
        use_supplies(client, items)

        # Preserve a clean complete kit, including every nested supply bag.
        expected_tree, _ = play(client, 25, "ek", inspect_hunt=False)
        first_kit = (tuple(sorted(client.inventory.items())), expected_tree)
        for _ in range(5):
            expected_tree, _ = play(client, 25, "ek", inspect_hunt=False)
            if (tuple(sorted(client.inventory.items())), expected_tree) != first_kit:
                break
        else:
            raise TestFailure("Six identical /play setups produced no gear/supply variation")
        print("PASS: repeated setup varies equipment or supplies")
        expected_inventory = dict(client.inventory)
        expected_stats = dict(client.stats)
        expected_skills = tuple(client.skills)
        # A natural monster can attack between arrival and the temple teleport.
        start = len(client.text_messages)
        send_words(client, "/clearfight")
        wait_message(client, start, lambda text: "Combat status" in text,
                     "clear incidental combat before persistence check")
        client.send(b"\x14")
        pump_until([client], lambda: client.closed, "clean logout")
        client.close()
        client = connect(host)
        require(client.pos == TEMPLE and dict(client.inventory) == expected_inventory,
                "Equipment/position did not survive logout")
        for key in ("level", "experience", "max_health", "max_mana"):
            require(client.stats[key] == expected_stats[key],
                    "Persisted %s changed" % key)
        require(tuple(client.skills) == expected_skills, "Skills did not persist")
        check_vocation(client, "Elite Knight")
        require(open_kit(client)[0] == expected_tree, "Nested supplies did not persist")
        print("PASS: vocation, level, skills, gear and supplies survive reconnect")
        return 0
    finally:
        if not client.closed:
            try:
                client.send(b"\x14")
            except (ConnectionError, OSError, TestFailure):
                pass
        client.close()


if __name__ == "__main__":
    try:
        sys.exit(run(sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"))
    except (TestFailure, ConnectionError, OSError, StopIteration) as exc:
        print("FAIL: %s" % exc)
        sys.exit(1)
