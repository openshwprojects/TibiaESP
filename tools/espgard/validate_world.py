#!/usr/bin/env python3
"""Walk the generated Espgard world and prove it is playable.

Starting at the temple spawn it floods every tile a player can reach on foot,
taking sewer grates, ladders, holes, rope spots and stairs between floors the
way the server does. It then checks that every NPC can be talked to, every
quest chest opened and every boss lair entered, and reports spawn homes that
stand on blocked or unreachable ground.

    python tools/espgard/validate_world.py [--dataset espgard]
    python tools/espgard/validate_world.py --show 11 31850 32090 31930 32135

--show prints a floor region: '*' reachable, '.' walkable but cut off,
'#' blocked, 'O' hole, '^' way up, 'v' way down, ' ' nothing.

Exit status 1 when an NPC, a boss or a quest chest is out of reach.
"""
import argparse
import json
import sys
from collections import deque

from tibia_map import ROOT, load_objects, read_sector

HOLES = {385, 394, 594, 595, 607, 609, 615}     # step in: fall one floor
ROPE_SPOTS = {386}                              # rope: climb to (x, y+1, z-1)
LADDERS = {1948, 1968}                          # use: climb to (x, y+1, z-1)
GRATES = {435}                                  # use: drop to (x, y, z+1)
STAIRS_DOWN = {428}
STAIRS_UP = {1947}
# moveuse.dat: stepping on a ramp lifts you one floor in its direction, the
# grounds at a plateau's edge bring you back down
RAMPS_UP = {1950: (1, 0), 1952: (-1, 0), 1954: (0, 1), 1956: (0, -1)}
RAMPS_DOWN = {451: (0, 1), 465: (0, -1), 466: (-1, 0), 467: (1, 0)}


def load_world(dataset):
    tiles = {}
    for path in (ROOT / "data" / dataset / "map").glob("*.sec"):
        sx, sy, z = (int(v) for v in path.stem.split("-"))
        for (lx, ly), ids in read_sector(path).items():
            tiles[(sx * 32 + lx, sy * 32 + ly, z)] = ids
    return tiles


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--dataset", default="espgard")
    parser.add_argument("--show", nargs=5, type=int, metavar=("Z", "X1", "Y1", "X2", "Y2"),
                        help="print a floor region with the reachable tiles marked")
    args = parser.parse_args()

    objects = load_objects(ROOT / "data" / args.dataset / "dat" / "objects.srv")
    layout = json.loads((ROOT / "data" / args.dataset / "layout.json").read_text(encoding="utf-8"))
    tiles = load_world(args.dataset)
    print("loaded %d tiles" % len(tiles))

    def blocked(ids):
        for i in ids:
            t = objects.get(i)
            if t and "Unpass" in t.flags and i not in HOLES:
                return True
        return False

    def walkable(p):
        ids = tiles.get(p)
        return bool(ids) and not blocked(ids)

    def land(x, y, z):
        """Where a floor change ends: the tile, else a free neighbour."""
        for dx, dy in ((0, 0), (0, 1), (1, 0), (0, -1), (-1, 0), (1, 1), (-1, -1), (1, -1), (-1, 1)):
            p = (x + dx, y + dy, z)
            if walkable(p):
                return p
        return None

    # the temple, plus every surface place an NPC can ship or ferry a player
    # to; underground places (Deepforge's lift) must be reachable on foot too
    starts = [tuple(p) for p in layout["places"].values() if p[2] == 7 and walkable(tuple(p))]
    seen = set(starts)
    queue = deque(starts)
    while queue:
        x, y, z = queue.popleft()
        ids = tiles.get((x, y, z), [])
        # Tibia lets a player step diagonally, even between two blocked corners
        nexts = [(x + dx, y + dy, z) for dx in (-1, 0, 1) for dy in (-1, 0, 1) if dx or dy]
        idset = set(ids)
        if idset & HOLES or idset & STAIRS_DOWN:
            nexts.append(land(x, y, z + 1))
        if idset & STAIRS_UP:
            nexts.append(land(x, y - 1, z - 1))
        for i in idset:
            if i in RAMPS_UP:
                nexts.append(land(x + RAMPS_UP[i][0], y + RAMPS_UP[i][1], z - 1))
            elif i in RAMPS_DOWN:
                nexts.append(land(x + RAMPS_DOWN[i][0], y + RAMPS_DOWN[i][1], z + 1))
        # usable things on this or a neighbouring tile
        for nx, ny in ((x, y), (x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            nid = set(tiles.get((nx, ny, z), []))
            if nid & GRATES:
                nexts.append(land(nx, ny, z + 1))
            if nid & LADDERS or nid & ROPE_SPOTS:
                nexts.append(land(nx, ny + 1, z - 1))
        for p in nexts:
            if p and p not in seen and walkable(p):
                seen.add(p)
                queue.append(p)
    floors = {}
    for p in seen:
        floors[p[2]] = floors.get(p[2], 0) + 1
    print("reachable from the temple: %d tiles %s" % (
        len(seen), " ".join("z%d:%d" % kv for kv in sorted(floors.items()))))

    if args.show:
        z, x1, y1, x2, y2 = args.show
        for y in range(y1, y2 + 1):
            row = []
            for x in range(x1, x2 + 1):
                ids = set(tiles.get((x, y, z), ()))
                if not ids:
                    row.append(" ")
                elif ids & HOLES:
                    row.append("O")
                elif ids & (ROPE_SPOTS | LADDERS | STAIRS_UP):
                    row.append("^")
                elif ids & (GRATES | STAIRS_DOWN):
                    row.append("v")
                elif blocked(ids):
                    row.append("#")
                else:
                    row.append("*" if (x, y, z) in seen else ".")
            print("%5d %s" % (y, "".join(row)))
        return 0

    def near(p, r):
        x, y, z = p
        return any((x + dx, y + dy, z) in seen for dx in range(-r, r + 1) for dy in range(-r, r + 1))

    failures = []
    for stem, pos in sorted(layout["npcs"].items()):
        if not near(tuple(pos), 2):
            failures.append("NPC %s at %s cannot be reached" % (stem, pos))
    for boss in layout["bosses"]:
        if not near(tuple(boss["pos"]), 3):
            failures.append("boss %s lair at %s cannot be reached" % (boss["name"], boss["pos"]))
    for chest in layout["quest_chests"]:
        if not near(tuple(chest["pos"]), 1):
            failures.append("quest chest %d at %s cannot be reached" % (chest["id"], chest["pos"]))
    for t in layout["transitions"]:
        if t.get("area") and t["pos"][2] == 7 and not near(tuple(t["pos"]), 1):
            failures.append("entrance to %s at %s cannot be reached" % (t["area"], t["pos"]))
    for name, pos in layout.get("landmarks", {}).items():
        if name.startswith(("plateau", "upstairs")) and not near(tuple(pos), 2):
            failures.append("%s at %s cannot be reached" % (name, pos))

    spawn_bad = 0
    spawn_unreached = 0
    unreached = []
    total = 0
    for line in (ROOT / "data" / args.dataset / "dat" / "monster.db").read_text().splitlines():
        parts = line.split()
        if len(parts) != 7 or not parts[0].isdigit() or parts[0] == "0":
            continue
        total += 1
        p = (int(parts[1]), int(parts[2]), int(parts[3]))
        if not walkable(p):
            spawn_bad += 1
        elif not near(p, 4):
            spawn_unreached += 1
            unreached.append(p)
    print("spawn homes: %d, on blocked tiles: %d, out of reach: %d" % (total, spawn_bad, spawn_unreached))
    if unreached:
        print("  out of reach: %s" % " ".join("%d,%d,%d" % p for p in unreached[:8]))
    for f in failures:
        print("FAIL: " + f)
    if failures:
        return 1
    print("PASS: all %d NPCs, %d bosses, %d quest chests and %d area entrances are reachable" % (
        len(layout["npcs"]), len(layout["bosses"]), len(layout["quest_chests"]),
        sum(1 for t in layout["transitions"] if t.get("area") and t["pos"][2] == 7)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
