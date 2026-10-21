#!/usr/bin/env python3
"""Learn what makes each kind of 7.7 dungeon look the way it does.

terrain_learn.py teaches the generator how terrains join; this script
teaches it the character of a place. Each style below is a set of regions
of the original map, found from where the matching monsters live
(monster.db): the dwarven mines under Kazordoon, the orc tunnels of
Ulderek's Rock, the smuggler caves near Thais, Folda's frost troll caves,
the Ankrahmun tombs and so on. For every style it records

  * the mix of floor classes (dirt floor, muddy floor, stone tile, lava...),
  * the scenery standing on floor tiles and how often,
  * what hangs on or stands against the cave walls (torches, beams...).

Output: tools/espgard/style_rules.json (item ids and counts only).

    python tools/espgard/style_learn.py
"""
import json
from collections import Counter, defaultdict
from pathlib import Path

from terrain_learn import MAP_DIR, ground_class
from tibia_map import load_objects, read_sector

OUT = Path(__file__).with_name("style_rules.json")

# style -> [(x1, x2, y1, y2, floors)], tile coordinates of the 7.7 map
STYLES = {
    "mines": [(32450, 32640, 31870, 31995, (8, 9, 10, 11))],
    "orc": [(33120, 33200, 31880, 31940, (8, 9, 10, 11)), (32900, 32960, 31740, 31800, (8, 9))],
    "minotaur": [(32080, 32170, 31555, 31610, (9, 10)), (32380, 32450, 32090, 32180, (14, 15))],
    "dragon": [(32770, 32870, 32130, 32175, (8, 9)), (32770, 32885, 32260, 32365, (10, 11, 12, 13, 14, 15))],
    "frost": [(31960, 32170, 31525, 31665, (8, 9))],
    "fire": [(32555, 32595, 32070, 32110, (11, 12)), (33220, 33270, 31585, 31610, (12, 13, 14))],
    "smuggler": [(32595, 32680, 32320, 32420, (8,)), (32540, 32570, 32660, 32690, (8,))],
    "swamp": [(32900, 32955, 32170, 32250, (8, 9)), (32650, 32705, 32580, 32700, (8, 9, 10))],
    "tomb": [(33150, 33280, 32520, 32700, (9, 10, 11, 12))],
    "crypt": [(32195, 32250, 31808, 31870, (8, 9, 10, 11, 12)), (32138, 32181, 31883, 31935, (9, 10, 11, 12))],
    "rookcave": [(32005, 32127, 32142, 32250, (8, 9, 10, 11))],
    "cyclops": [(33217, 33340, 31630, 31730, (8, 9, 10, 11))],
    "elf": [(33030, 33080, 32170, 32200, (8, 9))],
    "troll": [(32645, 32705, 31615, 31670, (9, 10, 11, 12))],
}

DIRS8 = ((0, -1), (1, 0), (0, 1), (-1, 0), (-1, -1), (1, -1), (1, 1), (-1, 1))
SKIP_WORDS = ("door", "stair", "ladder", "hole", "grate", "sign", "lever", "switch", "trapdoor",
              "rope", "coin", "parcel", "letter", "bed", "window", "counter", "chest", "box",
              "crate", "barrel", "locker", "depot", "mailbox", "fence", "railing", "ramp",
              "mountain", "pool", "blackboard", "floor")
# furniture made of several tiles (a lone half looks broken) and fields
# that hurt whoever steps in
SKIP_NAMES = {"a cot", "a big table", "a fountain", "a fire", "poison gas", "an energy field",
              "smoke", "a sacrificial stone", "a magic forcefield",
              # loose furniture only makes sense as a set
              "a wooden chair", "a small table", "a table", "a sofa chair", "a red cushioned chair",
              "a green cushioned chair", "a rocking chair", "a stool", "a bench"}


def main():
    objects = load_objects()

    def scenery(i):
        """Fixed scenery a generator may copy: no loot, nothing usable."""
        item = objects.get(i)
        if item is None:
            return False
        flags = item.flags
        if {"Clip", "Bank", "Container", "Chest", "Door", "Bed", "Take"} & flags:
            return False
        if item.name in SKIP_NAMES:
            return False
        if "wall" in item.name and "Hang" not in flags:
            return False
        return not any(w in item.name for w in SKIP_WORDS)

    def is_rock(cls):
        return cls in ("rock", "void") or "wall" in cls

    sector_cache = {}

    def sector(sx, sy, z):
        key = (sx, sy, z)
        if key not in sector_cache:
            path = MAP_DIR / ("%04d-%04d-%02d.sec" % (sx, sy, z))
            sector_cache[key] = read_sector(path) if path.exists() else {}
        return sector_cache[key]

    def tile(x, y, z):
        return sector(x >> 5, y >> 5, z).get((x & 31, y & 31))

    out = {}
    for style, regions in STYLES.items():
        floors = Counter()
        decor = Counter()
        hang = defaultdict(Counter)     # wall ground id -> what is on it
        floor_tiles = 0
        wall_tiles = 0
        for x1, x2, y1, y2, zs in regions:
            for z in zs:
                for y in range(y1, y2 + 1):
                    for x in range(x1, x2 + 1):
                        ids = tile(x, y, z)
                        if not ids:
                            continue
                        item = objects.get(ids[0])
                        cls = ground_class(item) if item else "void"
                        if is_rock(cls):
                            near_floor = False
                            for dx, dy in DIRS8:
                                n = tile(x + dx, y + dy, z)
                                if n and objects.get(n[0]) and not is_rock(ground_class(objects[n[0]])):
                                    near_floor = True
                                    break
                            if near_floor:
                                wall_tiles += 1
                                h = tuple(i for i in ids[1:] if scenery(i))
                                if h:
                                    hang[ids[0]][h] += 1
                            continue
                        floor_tiles += 1
                        floors[cls] += 1
                        d = tuple(i for i in ids[1:] if scenery(i) and "Hang" not in objects[i].flags)
                        if d:
                            decor[d] += 1
        out[style] = {
            "floor_tiles": floor_tiles,
            "floors": floors.most_common(8),
            "decor_rate": round(sum(decor.values()) / float(max(1, floor_tiles)), 4),
            "decor": [[list(k), n] for k, n in decor.most_common(40) if n >= 2],
            "wall_rate": round(sum(sum(c.values()) for c in hang.values()) / float(max(1, wall_tiles)), 4),
            # keyed by the wall's ground id: that id fixes which way a
            # hanging item has to face
            "wall": {str(g): [[list(k), n] for k, n in c.most_common(6) if n >= 2]
                     for g, c in hang.items() if sum(c.values()) >= 3},
        }
        print("%-9s %6d floor tiles, decor %.3f, wall %.3f, floors %s" % (
            style, floor_tiles, out[style]["decor_rate"], out[style]["wall_rate"],
            ", ".join("%s %d" % kv for kv in floors.most_common(4))))
    OUT.write_text(json.dumps(out, indent=1), encoding="utf-8")
    print("-> %s" % OUT)


if __name__ == "__main__":
    main()
