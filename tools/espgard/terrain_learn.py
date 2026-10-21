#!/usr/bin/env python3
"""Learn how CipSoft's map joins terrains, from the original 7.7 map.

For every tile of the sampled regions the 8-neighbourhood of terrain classes
is recorded together with what CipSoft put there:

  * the ground id (cave walls are ground tiles chosen by the shape of the
    adjacent floor, e.g. "a stone wall" 373..384 around "dirt floor"),
  * the structural overlay items (Clip borders such as grass/shore edges,
    mountain edges) drawn on that tile.

It also records the ground-variant mix inside each terrain and which
decorations stand on its interior tiles, and how often. The Espgard world
generator renders its terrain-class grids with these rules, so its edges,
caves and flora are the ones a 7.7 player knows instead of hand-written
approximations. Output: tools/espgard/terrain_rules.json (item ids only).

    python tools/espgard/terrain_learn.py
"""
import json
from collections import Counter, defaultdict
from pathlib import Path

from tibia_map import ROOT, load_objects, read_sector

MAP_DIR = ROOT / "data" / "realots-map" / "origmap"
OUT = Path(__file__).with_name("terrain_rules.json")

# (min sx, max sx, min sy, max sy) regions to learn from: Rookgaard, Thais,
# Carlin, Kazordoon, Ab'Dendriel, the plains between them and their caves,
# and the desert coasts of Darashia and Ankrahmun.
REGIONS = [
    (997, 1006, 1001, 1010),
    (1000, 1022, 978, 1008),
    (1030, 1041, 1011, 1028),
]
FLOORS = (7, 8, 9, 10, 11)
DIRS = ((0, -1), (1, 0), (0, 1), (-1, 0), (-1, -1), (1, -1), (1, 1), (-1, 1))


def ground_class(item):
    name = item.name.lower()
    if item.id == 101 or (373 <= item.id <= 384) or name in ("earth", "a stone wall") and "Bank" in item.flags:
        return "rock"
    for key, cls in (("shallow water", "water"), ("sea", "water"), ("swamp", "swamp"),
                     ("lava", "lava"), ("mountain", "mountain"), ("snow", "snow"),
                     ("ice", "ice"), ("sand", "sand"), ("grass", "grass")):
        if key in name:
            return cls
    return name or "ground%d" % item.id


def main():
    objects = load_objects()

    def in_regions(sx, sy):
        return any(a <= sx <= b and c <= sy <= d for a, b, c, d in REGIONS)

    variants = defaultdict(Counter)
    full_rules = defaultdict(Counter)
    cap_rules = defaultdict(Counter)        # z7 neighbourhood -> what lies on z6 above
    single_rules = defaultdict(Counter)
    decor_tiles = Counter()
    decor_sets = defaultdict(Counter)
    class_of = {}

    def classify(gid):
        if gid not in class_of:
            item = objects.get(gid)
            class_of[gid] = ground_class(item) if item else "unknown"
        return class_of[gid]

    def structural(i):
        # Clip borders, plus the Bottom pieces that draw mountain sides
        item = objects.get(i)
        if item is None:
            return False
        return "Clip" in item.flags or (item.name == "a mountain" and "Bottom" in item.flags)

    def decoration(i):
        item = objects.get(i)
        if item is None or "Clip" in item.flags:
            return False
        flags = item.flags
        # natural fixed scenery: trees, bushes, stones, flowers, stalagmites...
        # nothing that moves you between floors, burns, triggers or is used
        # (ramps, stairs, fields, cots), and no furniture or puddles
        return "Unmove" in flags and \
            not ({"Container", "Chest", "Door", "Bed", "CollisionEvent", "UseEvent"} & flags) and \
            not any(w in item.name for w in ("wall", "door", "window", "counter", "table",
                                             "chair", "lamp", "sign", "fence", "railing", "ramp",
                                             "stair", "ladder", "hole", "grate", "cot", "pool",
                                             "fire", "field", "gas", "blackboard", "dustbin",
                                             "altar", "basin", "lever", "switch"))

    # the dungeons style_learn.py studies are learned too, so their floors
    # (stone tiles, black marble, lava...) get proper edges against rock
    from style_learn import STYLES
    cave_regions = [(x1 >> 5, x2 >> 5, y1 >> 5, y2 >> 5, zs)
                    for regions in STYLES.values() for x1, x2, y1, y2, zs in regions]

    def in_cave_regions(sx, sy, z):
        return any(a <= sx <= b and c <= sy <= d and z in zs for a, b, c, d, zs in cave_regions)

    floors = sorted(set(FLOORS) | set(z for r in cave_regions for z in r[4]))
    for z in floors:
        sectors = {}
        for path in MAP_DIR.glob("*-%02d.sec" % z):
            sx, sy, _ = (int(v) for v in path.stem.split("-"))
            if (z in FLOORS and in_regions(sx, sy)) or in_cave_regions(sx, sy, z):
                sectors[(sx, sy)] = read_sector(path)

        def tile(x, y):
            sec = sectors.get((x >> 5, y >> 5))
            return sec.get((x & 31, y & 31)) if sec else None

        above = {}
        if z == 7:
            for path in MAP_DIR.glob("*-06.sec"):
                sx, sy, _ = (int(v) for v in path.stem.split("-"))
                if in_regions(sx, sy):
                    above[(sx, sy)] = read_sector(path)

        def tile_above(x, y):
            sec = above.get((x >> 5, y >> 5))
            return sec.get((x & 31, y & 31)) if sec else None

        def cls_at(x, y):
            ids = tile(x, y)
            return classify(ids[0]) if ids else "void"

        count = 0
        for (sx, sy), sec in sectors.items():
            for (lx, ly), ids in sec.items():
                x, y = sx * 32 + lx, sy * 32 + ly
                gid = ids[0]
                c = classify(gid)
                neigh = tuple(cls_at(x + dx, y + dy) for dx, dy in DIRS)
                items = tuple(i for i in ids[1:] if structural(i))
                count += 1
                if z == 7 and c == "mountain":
                    up = tile_above(x, y)
                    cap = tuple(i for i in (up or ()) if i == 1127 or structural(i))
                    cap_rules[c + "|" + ",".join(neigh)][cap] += 1
                if all(n == c for n in neigh):
                    variants[c][gid] += 1
                    decor = tuple(i for i in ids[1:] if decoration(i))
                    decor_tiles[c] += 1
                    if decor:
                        decor_sets[c][decor] += 1
                    continue
                key = c + "|" + ",".join(neigh)
                full_rules[key][(gid, items)] += 1
                others = set(n for n in neigh if n != c)
                if len(others) == 1:
                    d = others.pop()
                    mask = sum(1 << k for k, n in enumerate(neigh) if n == d)
                    single_rules["%s|%s|%d" % (c, d, mask)][(gid, items)] += 1
        print("floor %d: %d sectors, %d tiles" % (z, len(sectors), count))

    def best(counter, minimum):
        (gid, items), n = counter.most_common(1)[0]
        return [gid, list(items), n] if n >= minimum else None

    out = {
        "class_of": {str(k): v for k, v in class_of.items()},
        "variants": {c: [[g, n] for g, n in cnt.most_common()] for c, cnt in variants.items()
                     if sum(cnt.values()) >= 20},
        "full_rules": {k: r for k, r in ((k, best(v, 2)) for k, v in full_rules.items()) if r},
        "single_rules": {k: r for k, r in ((k, best(v, 1)) for k, v in single_rules.items()) if r},
        "cap_rules": {k: list(v.most_common(1)[0][0]) for k, v in cap_rules.items()
                      if v.most_common(1)[0][0]},
        "decor": {
            c: {"interior_tiles": decor_tiles[c],
                "sets": [[list(s), n] for s, n in decor_sets[c].most_common(80) if n >= 2]}
            for c in decor_sets if decor_tiles[c] >= 50
        },
    }
    OUT.write_text(json.dumps(out, separators=(",", ":")), encoding="utf-8")
    print("wrote %s: %d classes, %d full rules, %d single rules" % (
        OUT, len(out["variants"]), len(out["full_rules"]), len(out["single_rules"])))


if __name__ == "__main__":
    main()
