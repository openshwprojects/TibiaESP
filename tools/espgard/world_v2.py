#!/usr/bin/env python3
"""Espgard world, second edition: an organic island in the Rookgaard manner.

The first Espgard was a 512x512 square of rectangular biomes, straight
roads and identical octagonal cave rooms. This generator builds the world
the way CipSoft's maps are shaped instead:

  * a noise-shaped island with an irregular coast, offshore islets, ridges
    and scattered rock outcrops, lakes and rivers that wind to the sea,
    snowy north, desert south, boggy east and forests in between;
  * winding dirt roads found with A* across the terrain, bridges where they
    cross water;
  * a compact town of varied houses grown along curving streets around a
    temple plaza, with gardens, fences, wells and lamps;
  * underground, networks of narrow winding tunnels joining irregular
    chambers, with loops, dead ends and levels linked by holes, ladders and
    rope spots - plus brick sewers below the town;
  * every terrain edge, cave wall and piece of scenery rendered from the
    rules learned from the original map (terrain_learn.py), so borders and
    flora look like 7.7.

It writes data/espgard/map/*.sec, dat/monster.db and data/espgard/layout.json
(NPC homes, houses, travel destinations, bosses, quest chests) which
gen_npcs.py, gen_dat.py and test_espgard.py read.
"""
import heapq
import json
import math
import random
from collections import defaultdict
from pathlib import Path

import gen_world as gw
from tibia_map import load_objects

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
LAYOUT_PATH = ROOT / "data" / "espgard" / "layout.json"

X_MIN, X_MAX, Y_MIN, Y_MAX = gw.X_MIN, gw.X_MAX, gw.Y_MIN, gw.Y_MAX

# island frame
CX, CY = 32010, 32186            # island centre
RX, RY = 178, 196                # island radii
TOWN = (32097, 32210)            # Espgard plaza
# boat destinations off the east coast: (centre, radius, kind)
ISLETS = [((32262, 32262), 30, "jungle"), ((32258, 32090), 26, "crag")]
TEMPLE_SPAWN = (32097, 32219)    # NewbieStart / temple courtyard

DIRS8 = ((0, -1), (1, 0), (0, 1), (-1, 0), (-1, -1), (1, -1), (1, 1), (-1, 1))
DIRS4 = ((0, -1), (1, 0), (0, 1), (-1, 0))

WATER = "water"
GRASS = "grass"
SAND = "sand"
SNOW = "snow"
ICE = "ice"
SWAMP = "swamp"
MOUNTAIN = "mountain"
DIRT = "dirt"
COBBLE = "cobbled pavement"
LAVA = "lava"
ROCK = "rock"
CAVE = "dirt floor"
MUD = "muddy floor"
SOIL = "ploughed soil"

# what grows on swamp ground in the Venore marshes (tile counts on the
# CipSoft map, where 29% of swamp tiles carry one of these)
SWAMP_DECOR = [(3696, 87), (3689, 50), (3683, 49), (3693, 45), (3688, 36), (3690, 28),
               (3691, 24), (3685, 22), (3687, 21), (3686, 20), (3694, 17), (3692, 11),
               (3684, 7), (3698, 2)]
SWAMP_DECOR_SETS = [(i,) for i, _ in SWAMP_DECOR]
SWAMP_DECOR_WEIGHTS = [n for _, n in SWAMP_DECOR]

WALKABLE_SURFACE = {GRASS, SAND, SNOW, DIRT, COBBLE, SOIL, "gravel", "rock soil"}


# ---------------------------------------------------------------- noise

class Noise:
    """Seeded 2-D value noise with fractal sums."""

    def __init__(self, seed):
        self.seed = seed & 0x7FFFFFFF

    def _lattice(self, ix, iy):
        h = (ix * 374761393 + iy * 668265263 + self.seed * 1442695041) & 0xFFFFFFFF
        h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
        return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0

    def value(self, x, y):
        ix, iy = math.floor(x), math.floor(y)
        fx, fy = x - ix, y - iy
        sx, sy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
        a = self._lattice(ix, iy)
        b = self._lattice(ix + 1, iy)
        c = self._lattice(ix, iy + 1)
        d = self._lattice(ix + 1, iy + 1)
        top = a + (b - a) * sx
        bottom = c + (d - c) * sx
        return top + (bottom - top) * sy

    def fbm(self, x, y, octaves=4):
        total, amp, norm, freq = 0.0, 1.0, 0.0, 1.0
        for _ in range(octaves):
            total += self.value(x * freq, y * freq) * amp
            norm += amp
            amp *= 0.5
            freq *= 2.03
        return total / norm


# ---------------------------------------------------------------- learned rules

class TerrainRules:
    """Renders terrain classes with the rules learned from the CipSoft map."""

    def __init__(self, rng):
        data = json.loads((HERE / "terrain_rules.json").read_text(encoding="utf-8"))
        self.rng = rng
        self.full = data["full_rules"]
        self.single = data["single_rules"]
        self.class_of = {int(k): v for k, v in data["class_of"].items()}
        self.variants = {}
        for cls, pairs in data["variants"].items():
            total = float(sum(n for _, n in pairs))
            # only grounds that really are common inside the terrain count as
            # plain variants; rare ones (a lone cave-wall ground inside rock)
            # must not wash out the learned edge grounds
            pairs = [(g, n) for g, n in pairs if n / total >= 0.012]
            ids = [g for g, _ in pairs]
            weights = [n for _, n in pairs]
            self.variants[cls] = (ids, weights, set(ids))
        self.caps = data.get("cap_rules", {})
        self.decor = data["decor"]

    def variant(self, cls, x, y):
        entry = self.variants.get(cls)
        if not entry:
            return None
        ids, weights, _ = entry
        # deterministic per tile, so re-rendering a region is stable
        r = random.Random((x * 73856093) ^ (y * 19349663) ^ hash(cls))
        return r.choices(ids, weights)[0]

    def cap(self, cls, neigh):
        """What CipSoft puts on the floor above such a tile (mountain tops)."""
        key = cls + "|" + ",".join(neigh)
        if key in self.caps:
            return self.caps[key]
        if cls == "mountain" and all(n == cls for n in neigh):
            return [1127]
        return None

    def render(self, cls, neigh, x, y):
        """-> (ground id, [structural overlay ids]) for one tile."""
        if all(n == cls for n in neigh):
            return self.variant(cls, x, y), []
        rule = self.full.get(cls + "|" + ",".join(neigh))
        if rule:
            ground, items = rule[0], list(rule[1])
        else:
            ground, items = None, []
            for other in sorted(set(n for n in neigh if n != cls)):
                mask = sum(1 << k for k, n in enumerate(neigh) if n == other)
                r = self.single.get("%s|%s|%d" % (cls, other, mask))
                if r:
                    if ground is None:
                        ground = r[0]
                    for i in r[1]:
                        if i not in items:
                            items.append(i)
        plain = self.variants.get(cls)
        if ground is None or (plain and ground in plain[2]) or self.class_of.get(ground) != cls:
            ground = self.variant(cls, x, y) or ground
        return ground, items


# ---------------------------------------------------------------- helpers

def dist(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


class Grid:
    """Terrain classes of one floor."""

    def __init__(self, default=None):
        self.cells = {}
        self.default = default

    def get(self, x, y):
        return self.cells.get((x, y), self.default)

    def set(self, x, y, cls):
        if X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX:
            self.cells[(x, y)] = cls

    def neigh(self, x, y):
        return tuple(self.get(x + dx, y + dy) or "void" for dx, dy in DIRS8)


def astar(start, goal, cost_fn, limit=60000):
    """4-connected A*; cost_fn(x, y) -> step cost or None when blocked."""
    open_heap = [(0, start)]
    came = {start: None}
    g = {start: 0}
    expanded = 0
    while open_heap:
        _, cur = heapq.heappop(open_heap)
        if cur == goal:
            path = []
            while cur:
                path.append(cur)
                cur = came[cur]
            return path[::-1]
        expanded += 1
        if expanded > limit:
            return None
        for dx, dy in DIRS4:
            nxt = (cur[0] + dx, cur[1] + dy)
            c = cost_fn(*nxt)
            if c is None:
                continue
            ng = g[cur] + c
            if ng < g.get(nxt, 1e18):
                g[nxt] = ng
                came[nxt] = cur
                h = abs(nxt[0] - goal[0]) + abs(nxt[1] - goal[1])
                heapq.heappush(open_heap, (ng + h, nxt))
    return None


# ---------------------------------------------------------------- the world

class World:
    def __init__(self, seed=7702027):
        self.rng = random.Random(seed)
        self.noise = Noise(seed)
        self.rules = TerrainRules(self.rng)
        self.objects = load_objects(ROOT / "data" / "espgard" / "dat" / "objects.srv")
        self.wb = gw.WorldBuilder()
        self.surface = Grid()
        self.caves = {z: Grid() for z in range(8, 13)}
        self.biome = {}
        self.forest = {}
        self.reserved = set()            # surface tiles owned by structures
        self.roads = set()
        self.layout = {"npcs": {}, "houses": [], "places": {}, "bosses": [],
                       "quest_chests": [], "transitions": [], "spawn_areas": []}
        self.races = self._load_races()
        self.big_items = self._load_sprite_sizes()

    # -- data lookups

    def _load_races(self):
        races = {}
        for path in (ROOT / "data" / "espgard" / "mon").glob("*.mon"):
            race, name = None, None
            for line in path.read_text(encoding="latin-1").splitlines()[:6]:
                if line.startswith("RaceNumber"):
                    race = int(line.split("=")[1])
                elif line.startswith("Name"):
                    name = line.split('"')[1]
            if race and name:
                races[name.lower()] = race
        return races

    def _load_sprite_sizes(self):
        """Items whose sprite spans more than one tile (big trees, boulders)."""
        import struct
        dat = (ROOT / "Tibia 7.7" / "Tibia.dat").read_bytes()
        _, max_item = struct.unpack_from("<IH", dat, 0)
        payload = {0: 2, 8: 2, 9: 2, 21: 4, 24: 4, 25: 2, 28: 2, 29: 2}
        pos = 12
        big = set()
        self.sprite_layout = {}
        for idx in range(max_item - 100 + 1):
            while True:
                flag = dat[pos]
                pos += 1
                if flag == 0xFF:
                    break
                pos += payload.get(flag, 0)
            w, h = dat[pos], dat[pos + 1]
            pos += 2
            if w > 1 or h > 1:
                pos += 1
                big.add(100 + idx)
            layers, px, py, pz, anim = struct.unpack_from("<BBBBB", dat, pos)
            count = w * h * layers * px * py * pz * anim
            if 100 + idx in (1128,):
                sprites = struct.unpack_from("<%dH" % count, dat, pos + 5)
                self.sprite_layout[100 + idx] = (w, h, layers, px, py, sprites)
            pos += 5 + count * 2
        return big

    def mountain_body_covered(self, x, y):
        """Mountain interior (1099, drawn as the 2x2 sprite 1128 with a 4x4
        pattern) paints a tile from the tile itself and its south/east
        neighbours. True when some sub-sprite lands on (x, y)."""
        w, h, layers, px, py, sprites = self.sprite_layout[1128]
        for ty in (0, 1):
            for tx in (0, 1):
                sx, sy = x + tx, y + ty
                if self.wb.get_ground(sx, sy, 7) != 1099:
                    continue
                idx = ((((sy % py) * px + (sx % px)) * layers) * h + ty) * w + tx
                if sprites[idx]:
                    return True
        return False

    def race(self, name):
        name = name.lower()
        if name not in self.races:
            raise KeyError("no monster named %r in data/espgard/mon" % name)
        return self.races[name]

    # ------------------------------------------------------------ surface

    def elevation(self, x, y):
        nx, ny = (x - CX) / RX, (y - CY) / RY
        d = math.sqrt(nx * nx + ny * ny)
        e = self.noise.fbm(x / 70.0, y / 70.0, 5) * 0.55 + 0.45 - d * d * 0.95
        e += (self.noise.fbm(x / 13.0 + 31, y / 13.0 + 17, 3) - 0.5) * 0.12
        # keep the town and its harbour on dry land
        dt = dist((x, y), TOWN)
        if dt < 75:
            e += ((75 - dt) / 75.0) ** 1.5 * 0.30
        for (ix, iy), r, _ in ISLETS:
            di = dist((x, y), (ix, iy)) / r
            if di < 1.6:
                e = max(e, 0.62 - di * di * 0.42 + (self.noise.fbm(x / 9.0 + ix, y / 9.0, 3) - 0.5) * 0.25)
        return e

    def islet_at(self, x, y):
        for (ix, iy), r, kind in ISLETS:
            if dist((x, y), (ix, iy)) < r * 1.5:
                return kind
        return None

    def build_terrain(self):
        n = self.noise
        sea = 0.27
        for y in range(Y_MIN, Y_MAX + 1):
            for x in range(X_MIN, X_MAX + 1):
                e = self.elevation(x, y)
                if e < sea:
                    self.surface.set(x, y, WATER)
                    continue
                t = (y - (CY - RY)) / (2.0 * RY) + (n.fbm(x / 90.0 + 50, y / 90.0 + 50, 3) - 0.5) * 0.35
                m = n.fbm(x / 80.0 + 100, y / 80.0 + 100, 4) + (x - CX) / RX * 0.22
                if t < 0.27:
                    biome = SNOW
                elif t > 0.75 and m < 0.66:
                    biome = SAND
                elif m > 0.66 and t > 0.30:
                    biome = SWAMP
                else:
                    biome = GRASS
                islet = self.islet_at(x, y)
                if islet == "jungle":
                    biome = "jungle"
                elif islet == "crag":
                    biome = "crag"
                self.biome[(x, y)] = biome
                cls = biome if biome not in (SWAMP, "jungle", "crag") else GRASS
                if biome == "crag":
                    # a volcanic cone: mountain ring around a lava lake
                    (ix, iy), r, _ = ISLETS[1]
                    d = dist((x, y), (ix, iy))
                    if d < r * 0.22:
                        cls = LAVA
                    elif d < r * 0.55 and self.noise.value(x / 3.0, y / 3.0) > 0.25:
                        cls = MOUNTAIN
                    else:
                        cls = "rock soil" if self.noise.value(x / 5.0, y / 5.0) > 0.45 else GRASS
                    self.surface.set(x, y, cls)
                    self.forest[(x, y)] = 0.3
                    continue
                if e < sea + 0.025 and biome != SNOW:
                    cls = SAND                                   # beaches
                if biome == SWAMP and n.fbm(x / 9.0 + 700, y / 9.0 + 700, 3) > 0.58 and e > sea + 0.03:
                    cls = SWAMP                                  # bog pools
                ridge = 1.0 - abs(2.0 * n.fbm(x / 46.0 + 200, y / 46.0 + 200, 4) - 1.0)
                rocky = n.fbm(x / 17.0 + 300, y / 17.0 + 300, 3)
                far_from_town = dist((x, y), TOWN) > 42
                if far_from_town and cls not in (SWAMP,) and e > sea + 0.05 and \
                        (ridge > 0.935 or (rocky > 0.80 and biome != SAND)):
                    cls = MOUNTAIN
                lake = n.fbm(x / 33.0 + 400, y / 33.0 + 400, 3)
                if far_from_town and lake > 0.79 and e > sea + 0.06 and cls != MOUNTAIN:
                    cls = ICE if biome == SNOW else WATER
                self.surface.set(x, y, cls)
                self.forest[(x, y)] = n.fbm(x / 24.0 + 500, y / 24.0 + 500, 4)
        # swamp never touches a mountain: the CipSoft map has no edge pieces
        # for that seam, so keep a grass margin between them
        for (x, y), cls in list(self.surface.cells.items()):
            if cls == SWAMP and any(self.surface.get(x + dx, y + dy) == MOUNTAIN
                                    for dx in range(-2, 3) for dy in range(-2, 3)):
                self.surface.set(x, y, GRASS)

    def carve_river(self, start, rng):
        """Walk downhill from start to the sea, meandering."""
        x, y = start
        seen = set()
        for _ in range(900):
            if self.surface.get(x, y) == WATER and (x, y) not in seen and \
                    self.elevation(x, y) < 0.27:
                break
            seen.add((x, y))
            width = 2 if self.noise.value(x / 9.0, y / 9.0) > 0.55 else 1
            for wx in range(width):
                for wy in range(width):
                    tx, ty = x + wx, y + wy
                    if dist((tx, ty), TOWN) > 30 and (tx, ty) not in self.reserved:
                        self.surface.set(tx, ty, ICE if self.biome.get((tx, ty)) == SNOW else WATER)
            best, best_e = None, None
            for dx, dy in DIRS4:
                nx, ny = x + dx, y + dy
                if (nx, ny) in seen:
                    continue
                e = self.elevation(nx, ny) + rng.uniform(-0.012, 0.012)
                if best_e is None or e < best_e:
                    best, best_e = (nx, ny), e
            if best is None:
                break
            x, y = best

    # ------------------------------------------------------------ roads

    def road_cost(self, x, y):
        if not (X_MIN + 2 <= x <= X_MAX - 2 and Y_MIN + 2 <= y <= Y_MAX - 2):
            return None
        if (x, y) in self.reserved or (x, y) in self.wb.fences[7]:
            return None
        c = self.surface.get(x, y)
        if (x, y) in self.roads:
            return 0.6
        if c in (GRASS, SOIL):
            base = 1.0
        elif c == SAND:
            base = 1.4
        elif c == SNOW:
            base = 1.5
        elif c in (DIRT, COBBLE):
            base = 0.7
        elif c in (WATER, ICE, SWAMP):
            base = 18.0                                          # bridges are rare
        else:
            return None
        wander = self.noise.value(x / 11.0 + 900, y / 11.0 + 900) * 2.4 + \
            self.noise.value(x / 4.0, y / 4.0) * 0.6
        return base + wander

    def lay_road(self, a, b, cls=DIRT, width=1):
        path = astar(a, b, self.road_cost)
        if not path:
            print("    road %s -> %s: no route" % (a, b))
            return []
        priority = {DIRT: 1, COBBLE: 2}
        for i, (x, y) in enumerate(path):
            tiles = [(x, y)]
            if cls == DIRT and width > 1:
                wide = dist((x, y), TOWN) > 56 and self.noise.value(x / 13.0 + 1300, y / 13.0 + 1300) > 0.62
                r = (-1, 0, 1) if wide else (0, 1)
                tiles = [(x + dx, y + dy) for dx in r for dy in r]
            elif width > 1:
                px, py = path[i - 1] if i else path[min(1, len(path) - 1)]
                horizontal = abs(px - x) > 0 or (i + 1 < len(path) and path[i + 1][1] == y)
                tiles.append((x, y + 1) if horizontal else (x + 1, y))
            for tx, ty in tiles:
                c = self.surface.get(tx, ty)
                if c in (WATER, ICE, SWAMP):
                    self.bridges.add((tx, ty))
                elif c != MOUNTAIN and (tx, ty) not in self.reserved and \
                        priority.get(c, 0) < priority[cls]:
                    self.surface.set(tx, ty, cls)
                self.roads.add((tx, ty))
        return path

    def smooth_streets(self):
        """Round off cobble streets: fill notches, drop lone stubs."""
        for _ in range(2):
            changes = []
            for (x, y) in list(self.roads):
                for dx in (-1, 0, 1):
                    for dy in (-1, 0, 1):
                        p = (x + dx, y + dy)
                        if self.surface.get(*p) != GRASS or p in self.reserved:
                            continue
                        n = sum(1 for ddx, ddy in DIRS4 if self.surface.get(p[0] + ddx, p[1] + ddy) == COBBLE)
                        if n >= 3:
                            changes.append(p)
            for p in changes:
                self.surface.set(p[0], p[1], COBBLE)
                self.roads.add(p)

    # ------------------------------------------------------------ town

    def plan_town(self):
        rng = self.rng
        tx, ty = TOWN
        # clear the town ground
        for y in range(ty - 50, ty + 51):
            for x in range(tx - 52, tx + 53):
                if dist((x, y), TOWN) < 47 and self.surface.get(x, y) in (MOUNTAIN, ICE, SWAMP, SNOW):
                    self.surface.set(x, y, GRASS)
        # plaza: an irregular cobbled square in front of the temple
        for y in range(ty - 9, ty + 12):
            for x in range(tx - 12, tx + 13):
                r = 9.5 + (self.noise.value(x / 3.0, y / 3.0) - 0.5) * 3
                if dist((x, y), (tx, ty + 2)) < r:
                    self.surface.set(x, y, COBBLE)
                    self.roads.add((x, y))
        # main streets winding out of the plaza to the town edge
        self.gates = {}
        street_ends = {
            "north": (tx + 4, ty - 44),
            "east": (tx + 46, ty + 3),
            "south": (tx - 3, ty + 44),
            "west": (tx - 47, ty - 2),
            "northwest": (tx - 33, ty - 32),
            "southeast": (tx + 31, ty + 33),
        }
        self.streets = []
        for name, end in street_ends.items():
            end = self.land_point(end, want=(GRASS,), max_r=12)
            start = (tx + (8 if end[0] > tx + 5 else -8 if end[0] < tx - 5 else 0),
                     ty + 2 + (8 if end[1] > ty + 5 else -8 if end[1] < ty - 5 else 0))
            if name == "north":
                start = (tx + 12, ty - 4)          # around the temple, not through it
            path = self.lay_road(start, end, cls=COBBLE, width=2)
            self.streets.append((name, path))
        self.smooth_streets()
        for name, path in self.streets:
            if name in ("north", "east", "south", "west"):
                self.gates[name] = path[-1] if path else end

    def try_building(self, x1, y1, w, h, door_side, margin=1):
        x2, y2 = x1 + w - 1, y1 + h - 1
        for y in range(y1 - margin, y2 + margin + 1):
            for x in range(x1 - margin, x2 + margin + 1):
                if (x, y) in self.reserved or (x, y) in self.roads:
                    return None
                if self.surface.get(x, y) not in (GRASS, DIRT, SOIL, SAND):
                    return None
        if dist(((x1 + x2) / 2.0, (y1 + y2) / 2.0), TOWN) > 41:
            return None
        return (x1, y1, x2, y2, door_side)

    def place_town_buildings(self):
        rng = self.rng
        lots = []
        # the temple anchors the plaza's north side
        tx, ty = TOWN
        temple = (tx - 8, ty - 22, tx + 8, ty - 9, "S")
        lots.append(("temple", temple))
        for y in range(temple[1] - 1, temple[3] + 2):
            for x in range(temple[0] - 1, temple[2] + 2):
                self.reserved.add((x, y))
        # buildings grow along both sides of every street
        for name, path in self.streets:
            i = 3
            while i < len(path) - 3:
                x, y = path[i]
                px, py = path[max(0, i - 2)]
                nx_, ny_ = path[min(len(path) - 1, i + 2)]
                horizontal = abs(nx_ - px) >= abs(ny_ - py)
                placed = False
                for side in (1, -1) if rng.random() < 0.5 else (-1, 1):
                    w, h = rng.randint(6, 9), rng.randint(5, 7)
                    if horizontal:
                        bx = x - w // 2
                        by = y + 3 if side > 0 else y - 2 - h
                        door = "N" if side > 0 else "S"
                    else:
                        by = y - h // 2
                        bx = x + 3 if side > 0 else x - 2 - w
                        door = "W" if side > 0 else "E"
                    lot = self.try_building(bx, by, w, h, door)
                    if lot:
                        lots.append(("house", lot))
                        for yy in range(lot[1] - 1, lot[3] + 2):
                            for xx in range(lot[0] - 1, lot[2] + 2):
                                self.reserved.add((xx, yy))
                        placed = True
                i += rng.randint(4, 7) if placed else 2
        # fill the gaps: lots facing any street or the plaza
        road_list = sorted(self.roads)
        for _ in range(4000):
            if len(lots) >= 40:
                break
            x, y = rng.choice(road_list)
            if dist((x, y), TOWN) > 46:
                continue
            w, h = rng.randint(5, 8), rng.randint(5, 7)
            side = rng.choice("NSWE")
            if side == "N":
                bx, by = x - w // 2, y + 2
            elif side == "S":
                bx, by = x - w // 2, y - 1 - h
            elif side == "W":
                bx, by = x + 2, y - h // 2
            else:
                bx, by = x - 1 - w, y - h // 2
            lot = self.try_building(bx, by, w, h, side)
            if lot:
                lots.append(("house", lot))
                for yy in range(lot[1] - 1, lot[3] + 2):
                    for xx in range(lot[0] - 1, lot[2] + 2):
                        self.reserved.add((xx, yy))
        print("    town: %d buildings" % len(lots))
        return lots

    def build_town(self):
        wb, rng = self.wb, self.rng
        lots = self.place_town_buildings()
        tx, ty = TOWN
        # roles for the NPCs, nearest-to-plaza buildings first
        roles = ["depot", "bank", "post", "smith", "armor", "fletcher", "magic", "alchemy",
                 "tools", "tavern", "tanner", "jeweler", "furniture",
                 "knight_guild", "paladin_guild", "sorcerer_guild", "druid_guild",
                 "archive", "bakery"]
        houses = [lot for kind, lot in lots if kind == "house"]
        houses.sort(key=lambda l: dist(((l[0] + l[2]) / 2, (l[1] + l[3]) / 2), (tx, ty)))
        styles = [(gw.W_BRICK, gw.G_WOOD, "tiled"), (gw.W_STONE, gw.G_STONE_FLOOR, "flat"),
                  (gw.W_FRAME, gw.G_WOOD, "tiled"), (gw.W_BRICK, gw.G_STONE_FLOOR, "flat")]
        assigned = {}
        house_id = 1001
        for i, lot in enumerate(houses):
            role = roles[i] if i < len(roles) else "home"
            wall, floor, roof = styles[rng.randrange(len(styles))]
            if role in ("knight_guild", "paladin_guild", "sorcerer_guild", "druid_guild", "archive"):
                wall, floor, roof = gw.W_STONE, gw.G_STONE_FLOOR, "flat"
            self.build_house(lot, wall, floor, roof, role)
            assigned[role] = lot
            if role == "home":
                x1, y1, x2, y2, side = lot
                door = self.door_pos(lot)
                exit_pos = self.outside_of(lot, door)
                self.layout["houses"].append({
                    "id": house_id, "name": "%s Cottage %d" % (self.street_name(lot), house_id - 1000),
                    "door": [door[0], door[1], 7], "exit": [exit_pos[0], exit_pos[1], 7],
                    "rect": [x1, y1, x2, y2, 7], "rent": 300 + (x2 - x1) * (y2 - y1) * 12,
                })
                house_id += 1
        self.build_temple([l for k, l in lots if k == "temple"][0])
        self.place_npcs(assigned)
        self.decorate_town()

    def street_name(self, lot):
        cx = (lot[0] + lot[2]) / 2.0 - TOWN[0]
        cy = (lot[1] + lot[3]) / 2.0 - TOWN[1]
        if abs(cx) > abs(cy):
            return "Harbour Lane" if cx > 0 else "Miller's Way"
        return "Kingsgate" if cy < 0 else "Southmarch"

    def door_pos(self, lot):
        x1, y1, x2, y2, side = lot
        mx, my = (x1 + x2) // 2, (y1 + y2) // 2
        return {"N": (mx, y1), "S": (mx, y2), "W": (x1, my), "E": (x2, my)}[side]

    def outside_of(self, lot, door):
        side = lot[4]
        dx, dy = {"N": (0, -1), "S": (0, 1), "W": (-1, 0), "E": (1, 0)}[side]
        return (door[0] + dx, door[1] + dy)

    def path_to_street(self, start):
        """Short dirt path from a door to the nearest road tile."""
        best = None
        for (rx, ry) in self.roads:
            d = abs(rx - start[0]) + abs(ry - start[1])
            if d < 14 and (best is None or d < best[0]):
                best = (d, (rx, ry))
        if not best:
            return
        x, y = start
        gx, gy = best[1]
        steps = 0
        while (x, y) != (gx, gy) and steps < 30:
            if (x, y) not in self.reserved and self.surface.get(x, y) in (GRASS, SAND, SNOW):
                self.surface.set(x, y, DIRT)
            if x != gx and (abs(gx - x) >= abs(gy - y) or y == gy):
                x += 1 if gx > x else -1
            else:
                y += 1 if gy > y else -1
            steps += 1

    def build_house(self, lot, wall, floor, roof, role):
        wb = self.wb
        x1, y1, x2, y2, side = lot
        door = self.door_pos(lot)
        door_item = 1633 if side in ("N", "S") else 1630
        wb.build_room(x1, y1, x2, y2, 7, wall_base=wall, floor_id=floor,
                      doors=[(door[0], door[1], door_item)], windows=True, roof=roof)
        out = self.outside_of(lot, door)
        self.path_to_street(out)
        self.furnish(lot, role)
        # a fenced garden behind some homes
        if role == "home" and self.rng.random() < 0.45:
            gy1, gy2 = (y2 + 2, y2 + 5) if side == "N" else (y1 - 5, y1 - 2)
            if all(self.surface.get(x, y) == GRASS and (x, y) not in self.reserved
                   for x in range(x1, x2 + 1) for y in range(gy1, gy2 + 1)):
                gate = (x1 + 1, gy2 if side == "N" else gy1)
                wb.build_fence_rect(x1, gy1, x2, gy2, 7, openings=[gate])
                for y in range(gy1 + 1, gy2):
                    for x in range(x1 + 1, x2):
                        self.surface.set(x, y, SOIL)
                        if self.rng.random() < 0.5:
                            self.later_items.append((x, y, 7, self.rng.choice([3653, 3653, 3666])))
                for y in range(gy1, gy2 + 1):
                    for x in range(x1, x2 + 1):
                        self.reserved.add((x, y))

    def furnish(self, lot, role):
        wb, rng = self.wb, self.rng
        x1, y1, x2, y2, side = lot
        inner = [(x, y) for y in range(y1 + 1, y2) for x in range(x1 + 1, x2)]
        door = self.door_pos(lot)
        keep_clear = {(door[0] + dx, door[1] + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)}

        def put(x, y, item):
            if (x, y) in keep_clear:
                return False
            wb.add_item(x, y, 7, item, protect=True)
            keep_clear.add((x, y))
            return True

        far_wall_y = y1 + 1 if side == "S" else y2 - 1
        if role == "depot":
            # a row of lockers against the far wall, one per cubicle
            ly = y1 + 1 if side != "N" else y2 - 1
            for x in range(x1 + 1, x2, 2):
                if (x, ly) not in keep_clear:
                    wb.add_item(x, ly, 7, 3499 if side != "N" else 3497, protect=True)
            return
        if role == "home":
            # bed (two tiles), a table with chairs, a chest
            bx = x2 - 1
            if y2 - y1 >= 4:
                put(bx, y1 + 1, 2487) and put(bx, y1 + 2, 2488)
            put(x1 + 1, y1 + 1, 2480)
            tx, ty = (x1 + x2) // 2, (y1 + y2) // 2
            if put(tx, ty, 2322):
                put(tx - 1, ty, 2358 + 1)
            return
        # shops: a counter row facing the door with stock behind it
        counter_y = (y1 + y2) // 2 if side in ("N", "S") else None
        if side in ("N", "S"):
            cy = y1 + 2 if side == "S" else y2 - 2
            for x in range(x1 + 2, x2 - 1):
                put(x, cy, 2321)
        else:
            cx = x1 + 2 if side == "E" else x2 - 2
            for y in range(y1 + 2, y2 - 1):
                put(cx, y, 2320)
        stock = {
            "smith": [3458, 2519], "armor": [3458, 2519], "fletcher": [2519, 2471],
            "magic": [2435, 2436], "alchemy": [2904, 2876], "tools": [2471, 2471],
            "tavern": [2519, 2523], "bakery": [2535, 2519], "tanner": [2471, 2524],
            "jeweler": [2435, 2480], "furniture": [2441, 2427], "bank": [2480, 2480],
            "post": [3501, 2471], "archive": [2435, 2436, 2437],
        }.get(role, [2471])
        corner = (x1 + 1, far_wall_y) if side in ("N", "S") else (x1 + 1 if side == "E" else x2 - 1, y1 + 1)
        for k, item in enumerate(stock):
            px = corner[0] + (k if side in ("N", "S") else 0)
            py = corner[1] + (0 if side in ("N", "S") else k)
            put(px, py, item)
        if role == "tavern":
            for y in range(y1 + 2, y2 - 1, 2):
                for x in range(x1 + 2, x2 - 1, 3):
                    if put(x, y, 2322):
                        put(x + 1, y, 2358 + 3)

    def build_temple(self, lot):
        wb = self.wb
        x1, y1, x2, y2, side = lot
        door = self.door_pos(lot)
        wb.build_room(x1, y1, x2, y2, 7, wall_base=gw.W_STONE, floor_id=gw.G_MARBLE_WHITE,
                      doors=[(door[0] - 1, door[1], "ARCH")], windows=True, roof="flat")
        cx = (x1 + x2) // 2
        # altar, pillars and a carpet of black marble down the nave
        for y in range(y1 + 3, y2):
            wb.set_ground(cx, y, 7, gw.G_MARBLE_BLACK)
            wb.set_ground(cx - 1, y, 7, gw.G_MARBLE_BLACK)
        wb.add_item(cx, y1 + 2, 7, 3515, protect=True)
        wb.add_item(cx - 1, y1 + 2, 7, 3516, protect=True)
        for y in range(y1 + 3, y2 - 1, 3):
            wb.add_item(x1 + 2, y, 7, 2153, protect=True)
            wb.add_item(x2 - 2, y, 7, 2153, protect=True)
        # the Oracle's chamber above, reached by stairs in the north-east
        ox1, oy1, ox2, oy2 = cx - 4, y1, cx + 4, y1 + 6
        wb.build_room(ox1, oy1, ox2, oy2, 6, wall_base=gw.W_STONE, floor_id=gw.G_MARBLE_WHITE,
                      doors=None, windows=True, roof="flat")
        wb.link_stairs(cx + 3, y1 + 2, 6, top_floor=gw.G_MARBLE_WHITE, bot_floor=gw.G_MARBLE_WHITE)
        self.temple = lot
        self.layout["npcs"]["seraphina"] = [cx, y1 + 4, 7]
        self.layout["npcs"]["aethelgard"] = [cx, oy1 + 3, 6]
        self.layout["places"]["temple"] = [cx, y2 + 2, 7]

    def place_npcs(self, assigned):
        role_npc = {
            "bank": "aurelius", "post": "lyra", "smith": "thargrim", "armor": "brynhild",
            "fletcher": "artemis", "magic": "zephyra", "alchemy": "sylvara", "tools": "diggory",
            "tavern": "barnabas", "bakery": "mira", "tanner": "garrett", "jeweler": "cassian",
            "furniture": "isolde", "knight_guild": "valerius", "paladin_guild": "elowen",
            "sorcerer_guild": "solarius", "druid_guild": "thalindra", "archive": "cornelius",
        }
        for role, npc in role_npc.items():
            lot = assigned.get(role)
            if not lot:
                raise RuntimeError("town has no building for %s" % role)
            x1, y1, x2, y2, side = lot
            # behind the counter, away from the door
            if side == "S":
                pos = ((x1 + x2) // 2, y1 + 1)
            elif side == "N":
                pos = ((x1 + x2) // 2, y2 - 1)
            elif side == "E":
                pos = (x1 + 1, (y1 + y2) // 2)
            else:
                pos = (x2 - 1, (y1 + y2) // 2)
            # never stand on furniture
            self.wb.items[7].pop(pos, None)
            self.layout["npcs"][npc] = [pos[0], pos[1], 7]
        for gate, npc in (("north", "roland"), ("east", "freya"), ("south", "darius"), ("west", "gideon")):
            gx, gy = self.gates[gate]
            self.layout["npcs"][npc] = [gx, gy, 7]

    def decorate_town(self):
        wb, rng = self.wb, self.rng
        tx, ty = TOWN
        # a well and benches on the plaza, lamps along the streets
        wb.add_item(tx + 5, ty + 6, 7, 1922, protect=True)
        for bx in (tx - 6, tx + 6):
            wb.add_item(bx, ty + 9, 7, 2370, protect=True)
        for name, path in self.streets:
            for i in range(6, len(path), 9):
                x, y = path[i]
                for nx_, ny_ in ((x + 2, y), (x - 2, y), (x, y + 2), (x, y - 2)):
                    if (nx_, ny_) not in self.roads and (nx_, ny_) not in self.reserved and \
                            self.surface.get(nx_, ny_) == GRASS:
                        wb.add_item(nx_, ny_, 7, 2109, protect=True)
                        self.reserved.add((nx_, ny_))
                        break
        # a mailbox and signs at the plaza
        wb.add_item(tx - 5, ty + 6, 7, 3501, protect=True)
        wb.add_sign(tx + 2, ty - 7, 7, "Espgard Temple. May the gods guide your steps.")
        self.reserved.update({(tx + 5, ty + 6), (tx - 5, ty + 6), (tx + 2, ty - 7),
                              (tx - 6, ty + 9), (tx + 6, ty + 9)})
        self.layout["places"]["espgard"] = [TEMPLE_SPAWN[0], TEMPLE_SPAWN[1], 7]

    # ------------------------------------------------------------ caves

    def carve_blob(self, grid, cx, cy, r, cls=CAVE):
        for y in range(cy - r - 2, cy + r + 3):
            for x in range(cx - r - 2, cx + r + 3):
                rr = r + (self.noise.value(x / 2.3 + cx, y / 2.3 + cy) - 0.5) * r * 0.9
                if dist((x, y), (cx, cy)) <= rr:
                    grid.set(x, y, cls)

    def carve_tunnel(self, grid, a, b, cls=CAVE, wide=False):
        """Winding 1-2 wide tunnel: a biased random walk from a to b."""
        rng = self.rng
        x, y = a
        steps = 0
        while (abs(x - b[0]) + abs(y - b[1])) > 1 and steps < 2000:
            steps += 1
            dx = (b[0] > x) - (b[0] < x)
            dy = (b[1] > y) - (b[1] < y)
            r = rng.random()
            if r < 0.30 and dy:
                x, y = x, y + dy
            elif r < 0.60 and dx:
                x, y = x + dx, y
            elif r < 0.80:
                ddx, ddy = rng.choice(DIRS4)
                x, y = x + ddx, y + ddy
            else:
                if abs(b[0] - x) > abs(b[1] - y):
                    x += dx
                else:
                    y += dy
            grid.set(x, y, cls)
            if wide and rng.random() < 0.55:
                ox, oy = rng.choice(DIRS4)
                grid.set(x + ox, y + oy, cls)
        grid.set(*b, cls)

    def cave_network(self, z, center, radius, chambers, rng=None, mud=0.15, pools=0,
                     extra_loops=0.3, dead_ends=4):
        """Chambers spread around center, joined by a spanning tree of
        winding tunnels plus a few loops and dead-end side passages.
        Returns the chamber centres (first one nearest to center)."""
        rng = rng or self.rng
        grid = self.caves[z]
        pts = []
        tries = 0
        while len(pts) < chambers and tries < chambers * 60:
            tries += 1
            ang = rng.uniform(0, 2 * math.pi)
            r = radius * math.sqrt(rng.random())
            p = (int(center[0] + math.cos(ang) * r), int(center[1] + math.sin(ang) * r * 0.85))
            if all(dist(p, q) > 9 for q in pts):
                pts.append(p)
        pts.sort(key=lambda p: dist(p, center))
        for i, p in enumerate(pts):
            self.carve_blob(grid, p[0], p[1], rng.randint(2, 5) if i else 4)
        # Prim's spanning tree over the chambers
        connected = [pts[0]]
        rest = pts[1:]
        edges = []
        while rest:
            a, b = min(((a, b) for a in connected for b in rest), key=lambda e: dist(*e))
            edges.append((a, b))
            connected.append(b)
            rest.remove(b)
        for a, b in edges:
            self.carve_tunnel(grid, a, b, wide=rng.random() < 0.35)
        # loops make it a network, not a tree
        for _ in range(int(len(pts) * extra_loops)):
            a, b = rng.sample(pts, 2)
            if dist(a, b) < radius * 0.9:
                self.carve_tunnel(grid, a, b)
        # dead ends that reward exploration
        ends = []
        for _ in range(dead_ends):
            a = rng.choice(pts)
            ang = rng.uniform(0, 2 * math.pi)
            b = (int(a[0] + math.cos(ang) * rng.randint(7, 14)), int(a[1] + math.sin(ang) * rng.randint(7, 14)))
            self.carve_tunnel(grid, a, b)
            self.carve_blob(grid, b[0], b[1], 1)
            ends.append(b)
        # muddy patches and the odd pool
        for (x, y), c in list(grid.cells.items()):
            if c == CAVE and self.noise.value(x / 4.0 + z * 7, y / 4.0) < mud:
                grid.cells[(x, y)] = MUD
        # pools only in dead-end leaves (never on a through passage, and
        # never the first one, which holds the area's chest)
        for p in ends[1:1 + pools]:
            self.carve_blob(grid, p[0], p[1], 2)
            for y in range(p[1] - 1, p[1] + 2):
                for x in range(p[0] - 1, p[0] + 2):
                    if dist((x, y), p) < 1.2:
                        grid.set(x, y, WATER)
        return pts, ends

    DUNGEON_STYLES = {
        # walls, floor, scenery for rooms
        "crypt": (gw.W_STONE, gw.G_STONE_FLOOR,
                  [1983, 1984, 1985, 2563, 2563, 2152, 1990, 5015, 2911]),
        "tomb": (gw.W_SANDSTONE, gw.G_SANDSTONE,
                 [1992, 1993, 2034, 2904, 2563, 2188, 2563]),
    }

    def built_dungeon(self, z, center, first_at, rooms_wanted, style, rng=None):
        """Walled halls joined by corridors - crypts and tombs instead of
        natural caves. Room 0 is centred on first_at (where the rope spot
        from the floor above lands). Returns (room centres, leaf rooms)."""
        rng = rng or self.rng
        wall, floor_id, scenery = self.DUNGEON_STYLES[style]
        rooms = []

        def free(r):
            x1, y1, x2, y2 = r
            return all(x2 + 3 < o[0] or o[2] + 3 < x1 or y2 + 3 < o[1] or o[3] + 3 < y1 for o in rooms)

        w, h = rng.randint(5, 7), rng.randint(5, 6)
        rooms.append((first_at[0] - w // 2, first_at[1] - h // 2, first_at[0] - w // 2 + w, first_at[1] - h // 2 + h))
        for _ in range(400):
            if len(rooms) >= rooms_wanted:
                break
            w, h = rng.randint(4, 9), rng.randint(4, 7)
            cx = center[0] + rng.randint(-22, 22)
            cy = center[1] + rng.randint(-18, 18)
            r = (cx - w // 2, cy - h // 2, cx - w // 2 + w, cy - h // 2 + h)
            if free(r):
                rooms.append(r)
        centres = [((r[0] + r[2]) // 2, (r[1] + r[3]) // 2) for r in rooms]
        floor = set()
        for x1, y1, x2, y2 in rooms:
            for y in range(y1, y2 + 1):
                for x in range(x1, x2 + 1):
                    floor.add((x, y))
        # spanning tree of 2-wide L-shaped corridors, plus one loop
        connected, rest, edges = [0], list(range(1, len(rooms))), []
        while rest:
            a, b = min(((a, b) for a in connected for b in rest),
                       key=lambda e: dist(centres[e[0]], centres[e[1]]))
            edges.append((a, b))
            connected.append(b)
            rest.remove(b)
        if len(rooms) > 3:
            edges.append(tuple(rng.sample(range(len(rooms)), 2)))
        corridor = set()
        for a, b in edges:
            (ax, ay), (bx, by) = centres[a], centres[b]
            for x in range(min(ax, bx), max(ax, bx) + 2):
                corridor.add((x, ay))
                corridor.add((x, ay + 1))
            for y in range(min(ay, by), max(ay, by) + 2):
                corridor.add((bx, y))
                corridor.add((bx + 1, y))
        floor |= corridor
        wb = self.wb
        for (x, y) in floor:
            wb.set_ground(x, y, z, floor_id)
            wb.protected[z].add((x, y))
        for (x, y) in floor:
            for dx, dy in DIRS8:
                p = (x + dx, y + dy)
                if p not in floor and p not in wb.walls[z]:
                    wb.set_ground(p[0], p[1], z, floor_id)
                    wb.set_wall(p[0], p[1], z, wall)
        # the floor's cave grid must not draw rock over the halls
        for p in floor:
            self.caves[z].cells[p] = "built"
        # scenery along the room walls, centres kept free for passage
        for i, (x1, y1, x2, y2) in enumerate(rooms):
            for x in range(x1, x2 + 1):
                spot = (x, y1)
                if rng.random() < 0.35 and spot not in corridor and \
                        not any((x + dx, y1 + dy) in corridor for dx, dy in DIRS4):
                    wb.add_item(x, y1, z, rng.choice(scenery), protect=True)
        # hangings on straight wall pieces: torches in crypts, cobra reliefs
        # in tombs (north walls take the horizontal variant, west walls the
        # vertical one, as on the CipSoft map)
        hang_h, hang_v = {"crypt": (2929, 2931), "tomb": (2057, 2055)}[style]
        walls = wb.walls[z]
        for x1, y1, x2, y2 in rooms:
            north = [x for x in range(x1 + 1, x2) if (x, y1) in floor and (x, y1 - 1) in walls
                     and (x - 1, y1 - 1) in walls and (x + 1, y1 - 1) in walls and (x, y1 - 2) not in walls]
            west = [y for y in range(y1 + 1, y2) if (x1, y) in floor and (x1 - 1, y) in walls
                    and (x1 - 1, y - 1) in walls and (x1 - 1, y + 1) in walls and (x1 - 2, y) not in walls]
            for x in rng.sample(north, min(len(north), 2 if x2 - x1 > 5 else 1)):
                wb.add_item(x, y1 - 1, z, hang_h, protect=True)
            if west and rng.random() < 0.6:
                wb.add_item(x1 - 1, rng.choice(west), z, hang_v, protect=True)
        leaves = [centres[i] for i in range(1, len(rooms))
                  if sum(1 for e in edges if i in e) == 1]
        return centres, leaves or centres[1:]

    def alcove(self, grid, p):
        """A one-tile niche off p whose only opening is p, so whatever stands
        in it (a quest chest) can never block a passage."""
        for dx, dy in DIRS4:
            c = (p[0] + dx, p[1] + dy)
            if grid.cells.get(c, ROCK) != ROCK:
                continue
            around = [(c[0] + ex, c[1] + ey) for ex, ey in DIRS8]
            if all(q == p or grid.cells.get(q, ROCK) == ROCK
                   for q in around if abs(q[0] - p[0]) + abs(q[1] - p[1]) > 1 or q == p):
                grid.set(c[0], c[1], CAVE)
                return c
        return p

    def build_sewers(self):
        """Brick sewers below the town: corridors under the main streets."""
        wb = self.wb
        z = 8
        grid = self.caves[z]
        tx, ty = TOWN
        corridors = [((tx - 30, ty + 4), (tx + 30, ty + 4)), ((tx + 2, ty - 26), (tx + 2, ty + 30)),
                     ((tx - 22, ty - 14), (tx - 22, ty + 22)), ((tx + 22, ty - 18), (tx + 22, ty + 18))]
        self.sewer_tiles = set()
        for (ax, ay), (bx, by) in corridors:
            for x in range(min(ax, bx), max(ax, bx) + 1):
                for y in range(min(ay, by), max(ay, by) + 1):
                    for d in (-1, 0, 1):
                        p = (x, y + d) if ay == by else (x + d, y)
                        self.sewer_tiles.add(p)
        for (x, y) in self.sewer_tiles:
            grid.set(x, y, "stone floor")
        # a drain channel down the middle of the long corridors
        self.sewer_water = set()
        for (ax, ay), (bx, by) in corridors[:2]:
            for x in range(min(ax, bx) + 2, max(ax, bx) - 1):
                for y in range(min(ay, by) + 2, max(ay, by) - 1):
                    if (x, y) != (tx + 2, ty + 4):
                        self.sewer_water.add((x, y))
        # grates: plaza and two streets
        grates = []
        for want in ((tx - 3, ty + 4), (tx + 22, ty + 4), (tx - 22, ty + 4)):
            best = min((p for p in self.sewer_tiles
                        if self.surface.get(*p) == COBBLE and p not in self.reserved and
                        (p[0], p[1] - 1) in self.sewer_tiles),
                       key=lambda p: dist(p, want), default=None)
            if best and best not in grates:
                grates.append(best)
        self.sewer_grates = grates
        self.layout["places"]["sewers"] = [grates[0][0], grates[0][1] - 1, 8]

    # ------------------------------------------------------------ themed areas

    def flood_reachable(self):
        """Surface tiles a player can walk to from the temple or from a
        travel destination, judged on terrain classes (scenery is placed
        later and kept off entrances)."""
        passable = {GRASS, SAND, SNOW, DIRT, COBBLE, SOIL, "rock soil"}
        starts = [TEMPLE_SPAWN] + [tuple(p[:2]) for k, p in self.layout["places"].items() if p[2] == 7]
        seen = set()
        queue = []
        for s in starts:
            if s not in seen:
                seen.add(s)
                queue.append(s)
        while queue:
            x, y = queue.pop()
            for dx, dy in DIRS4:
                p = (x + dx, y + dy)
                if p in seen or p in self.reserved or p in self.wb.fences[7]:
                    continue
                if (self.surface.get(*p) in passable and not self.near_mountain(p)) or p in self.bridges:
                    seen.add(p)
                    queue.append(p)
        self.reachable = seen
        print("    reachable surface: %d tiles" % len(seen))

    def near_mountain(self, p):
        """Mountain edge pieces (unpassable) stand on every tile around a
        mountain cell."""
        return any(self.surface.get(p[0] + dx, p[1] + dy) == MOUNTAIN for dx, dy in DIRS8)

    def open_point(self, near, max_r=40):
        """A walkable tile with open ground all around: no mountain edge,
        shore, fence or reserved spot - somewhere a ship can land you."""
        ok = (GRASS, SAND, SNOW, DIRT, "rock soil", COBBLE)
        for r in range(0, max_r):
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    if max(abs(dx), abs(dy)) != r:
                        continue
                    p = (near[0] + dx, near[1] + dy)
                    if p in self.reserved or p in self.wb.fences[7]:
                        continue
                    if all(self.surface.get(p[0] + ex, p[1] + ey) in ok for ex, ey in DIRS8 + ((0, 0),)):
                        return p
        return self.land_point(near)

    def reach_point(self, near, max_r=60):
        for r in range(0, max_r):
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    if max(abs(dx), abs(dy)) != r:
                        continue
                    p = (near[0] + dx, near[1] + dy)
                    if p in self.reachable and p not in self.roads:
                        return p
        return self.land_point(near)

    def connect_trail(self, top, goal=None):
        """A dirt trail from top to the nearest road (or to goal)."""
        if goal is None:
            candidates = [r for r in self.roads if abs(r[0] - top[0]) + abs(r[1] - top[1]) < 90]
            if not candidates:
                return
            goal = min(candidates, key=lambda r: abs(r[0] - top[0]) + abs(r[1] - top[1]))
        path = astar(top, goal, self.road_cost, limit=40000)
        if not path:
            print("    trail from %s: no route" % (top,))
            return
        for (px, py) in path:
            for x, y in ((px, py), (px + 1, py), (px, py + 1), (px + 1, py + 1)):
                c = self.surface.get(x, y)
                if (x, y) in self.reserved or (x, y) in self.wb.fences[7]:
                    continue
                if c in (WATER, ICE, SWAMP):
                    if (x, y) == (px, py):
                        self.bridges.add((x, y))
                    else:
                        continue
                elif c in (GRASS, SAND, SNOW, "rock soil"):
                    self.surface.set(x, y, DIRT)
                elif c not in (DIRT, COBBLE):
                    continue
                self.roads.add((x, y))

    def area(self, name, center, z_levels, monsters, boss=None, chest=None, surface_monsters=None,
             entrance="hole", chambers=9, radius=26, pools=1, link_to=None, styles=None):
        """A hunting area: surface spawns plus a cave network on each floor
        of z_levels, linked downwards. monsters[z] -> [(name, count)]."""
        rng = self.rng
        info = {"name": name, "center": list(center), "floors": list(z_levels)}
        if surface_monsters:
            for mname, count in surface_monsters:
                self.spawn_near(mname, center, 7, count, spread=20)
        prev_link = None
        for depth, z in enumerate(z_levels):
            c = (center[0] + rng.randint(-6, 6), center[1] + rng.randint(-6, 6))
            style = (styles or {}).get(z)
            if style and depth > 0:
                pts, ends = self.built_dungeon(z, c, prev_link, max(5, chambers - depth), style)
            else:
                pts, ends = self.cave_network(z, c, radius - depth * 3, max(4, chambers - depth * 2),
                                              pools=pools if depth == 0 else 0)
            for mname, count in monsters.get(z, []):
                for _ in range(max(1, count // 3)):
                    p = rng.choice(pts)
                    self.wb.add_spawn(self.race(mname), p[0], p[1], z, radius=3,
                                      count=min(3, count), regen=rng.randint(60, 180))
            # link this floor with the one above
            entry = pts[0]
            if depth == 0:
                top = self.reach_point(entry)
                if not self.islet_at(*top):         # no road crosses the sea
                    self.connect_trail(top, link_to)
                for dy in (-1, 0, 1, 2):
                    for dx in (-1, 0, 1):
                        self.reserved.add((top[0] + dx, top[1] + dy))
                self.cave_entrances.append((entry, z, entrance, name, top))
            elif style:
                self.cave_links.append((prev_link, None, z))    # lands inside room 0
            else:
                self.cave_links.append((prev_link, entry, z))
            prev_link = pts[-1]
            if boss and z == z_levels[-1]:
                far = max(pts, key=lambda p: dist(p, entry))
                if not style:
                    self.carve_blob(self.caves[z], far[0], far[1], 5)
                self.wb.add_spawn(self.race(boss), far[0], far[1], z, radius=2, count=1, regen=1800)
                self.layout["bosses"].append({"name": boss, "pos": [far[0], far[1], z]})
            if chest and z == z_levels[-1] and ends:
                qid, contents = chest
                spot = ends[0] if style else self.alcove(self.caves[z], ends[0])
                self.chests.append((spot, z, qid, contents))
        self.layout["spawn_areas"].append(info)

    def spawn_near(self, mname, center, z, count, spread=16):
        rng = self.rng
        for _ in range(max(1, count // 2)):
            for _attempt in range(40):
                x = center[0] + rng.randint(-spread, spread)
                y = center[1] + rng.randint(-spread, spread)
                if self.surface.get(x, y) in (GRASS, SAND, SNOW, DIRT) and (x, y) not in self.reserved \
                        and dist((x, y), TOWN) > 48:
                    self.wb.add_spawn(self.race(mname), x, y, z, radius=4,
                                      count=min(3, max(1, count // 2)), regen=rng.randint(60, 120))
                    self.reserved.add((x, y))
                    break

    def land_point(self, near, want=(GRASS, SAND, SNOW, DIRT), max_r=40):
        best = None
        for r in range(0, max_r):
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    if max(abs(dx), abs(dy)) != r:
                        continue
                    p = (near[0] + dx, near[1] + dy)
                    if self.surface.get(*p) in want and p not in self.reserved:
                        return p
        return near

    # ------------------------------------------------------------ render

    def render_surface(self):
        wb, rules = self.wb, self.rules
        g = self.surface
        for (x, y), cls in g.cells.items():
            # structures that laid their own floor keep it; fences, lamps and
            # other protected scenery still need the terrain underneath
            if (x, y) in wb.indoor[7] or ((x, y) in wb.protected[7] and wb.get_ground(x, y, 7)):
                continue
            neigh = g.neigh(x, y)
            ground, items = rules.render(cls, neigh, x, y)
            if ground:
                wb.set_ground(x, y, 7, ground)
            for i in items:
                wb.insert_border_item(x, y, 7, i)
            if cls == MOUNTAIN:
                cap = rules.cap(cls, neigh)
                if not cap and not items:
                    cap = [1127]        # a peak with no learned edge: cap it
                if cap and not wb.get_ground(x, y, 6) and not wb.items[6].get((x, y)):
                    if cap[0] == 1127:
                        wb.set_ground(x, y, 6, 1127)
                        rest = cap[1:]
                    else:
                        rest = cap
                    for i in rest:
                        wb.add_item(x, y, 6, i)
        for (x, y) in self.bridges:
            wb.set_ground(x, y, 7, 1771)
            wb.items[7].pop((x, y), None)
            wb.protected[7].add((x, y))
        # mountain body at an edge the learned rules never saw (next to a
        # swamp, say) has nothing to paint it and no cap above: it would show
        # as a black hole in the client, so it gets the plain 1x1 rock
        patched = 0
        while True:
            # patching one tile can uncover its north-west neighbours
            holes = [(x, y) for (x, y), cls in g.cells.items()
                     if cls == MOUNTAIN and wb.get_ground(x, y, 7) == 1099
                     and not wb.get_ground(x + 1, y + 1, 6) and not self.mountain_body_covered(x, y)]
            if not holes:
                break
            for (x, y) in holes:
                wb.set_ground(x, y, 7, 1127)
            patched += len(holes)
        print("    mountain holes patched: %d" % patched)

    def render_caves(self):
        wb, rules = self.wb, self.rules
        for z, grid in self.caves.items():
            floor_cells = [p for p, c in grid.cells.items() if c not in (ROCK, "built")]
            if not floor_cells:
                continue
            # rock around every passage so the walls have something to stand in
            for (x, y) in floor_cells:
                for dy in range(-3, 4):
                    for dx in range(-3, 4):
                        if (x + dx, y + dy) not in grid.cells:
                            grid.cells[(x + dx, y + dy)] = ROCK
            grid.default = ROCK
            for (x, y), cls in grid.cells.items():
                if not (X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX):
                    continue
                if (x, y) in wb.protected[z] or cls == "built" or (x, y) in wb.walls[z]:
                    continue
                neigh = tuple("rock" if n == "built" else n for n in grid.neigh(x, y))
                ground, items = rules.render(cls, neigh, x, y)
                if ground:
                    wb.set_ground(x, y, z, ground)
                for i in items:
                    wb.insert_border_item(x, y, z, i)

    def scatter_decor(self):
        """Scenery from the learned decoration mix, denser in forests."""
        wb, rules, rng = self.wb, self.rules, self.rng
        blocked = set()
        decor_cache = {}

        def mix(cls):
            if cls not in decor_cache:
                d = rules.decor.get(cls)
                if not d or not d["sets"]:
                    decor_cache[cls] = None
                else:
                    sets = [tuple(s) for s, _ in d["sets"]]
                    weights = [n for _, n in d["sets"]]
                    rate = sum(weights) / float(d["interior_tiles"])
                    decor_cache[cls] = (sets, weights, rate)
            return decor_cache[cls]

        for (x, y), cls in self.surface.cells.items():
            if (x, y) in self.reserved or (x, y) in self.roads or (x, y) in blocked or \
                    (x, y) in wb.protected[7] or wb.items[7].get((x, y)):
                continue
            if any(n != cls for n in self.surface.neigh(x, y)):
                continue
            m = mix(cls)
            if not m:
                continue
            sets, weights, rate = m
            f = self.forest.get((x, y), 0.5)
            density = rate * (0.35 + 3.2 * max(0.0, f - 0.42) ** 1.2 / 0.58)
            if self.biome.get((x, y)) == SWAMP:
                density *= 1.6
            if cls == SWAMP:
                sets, weights, density = SWAMP_DECOR_SETS, SWAMP_DECOR_WEIGHTS, 0.24
            if dist((x, y), TOWN) < 46:
                density *= 0.25
            if rng.random() >= density:
                continue
            chosen = rng.choices(sets, weights)[0]
            if any(i in self.big_items for i in chosen):
                cover = [(x - 1, y), (x, y - 1), (x - 1, y - 1)]
                if any(c in blocked or wb.items[7].get(c) or c in self.roads or c in self.reserved
                       for c in cover):
                    continue
                blocked.update(cover)
            for i in chosen:
                wb.add_item(x, y, 7, i)
            blocked.add((x, y))
        # caves: stalagmites, stones and bones in quiet corners
        cave_mix = rules.decor.get(CAVE)
        sets = [tuple(s) for s, _ in cave_mix["sets"]] if cave_mix else [(388,), (389,)]
        weights = [n for _, n in cave_mix["sets"]] if cave_mix else [1, 1]
        for z, grid in self.caves.items():
            for (x, y), cls in grid.cells.items():
                if cls not in (CAVE, MUD) or (x, y) in wb.protected[z] or wb.items[z].get((x, y)):
                    continue
                if sum(1 for n in grid.neigh(x, y) if n in (CAVE, MUD)) < 7:
                    continue
                if rng.random() < 0.035:
                    chosen = rng.choices(sets, weights)[0]
                    if any(i in self.big_items for i in chosen):
                        continue
                    for i in chosen:
                        wb.add_item(x, y, z, i)

    # ------------------------------------------------------------ world plan

    def build(self):
        rng = self.rng
        self.bridges = set()
        self.later_items = []
        self.cave_entrances = []
        self.cave_links = []
        self.chests = []
        print("  [world2] terrain ...")
        self.build_terrain()
        print("  [world2] town ...")
        self.plan_town()
        tx, ty = TOWN

        # named places around the island (land points chosen on the terrain)
        places = {
            "frostpeak": (32010, 32040), "forest": (32060, 32130), "west": (31890, 32195),
            "rookhaven": (32050, 32250), "oasis": (32050, 32320), "corsair": (31940, 32300),
            "mire": (32135, 32290), "orcs": (31930, 32100), "graveyard": (31990, 32200),
            "elves": (32120, 32100), "minotaurs": (32000, 32260), "amazons": (31930, 32040),
            "harbour": (32148, 32212),
        }
        for k, p in places.items():
            places[k] = self.land_point(p, want=(GRASS, SAND, SNOW))
        self.places = places
        print("  [world2] rivers & roads ...")
        for start in ((31975, 32080), (31915, 32235)):
            self.carve_river(start, rng)
        for gate, target in (("north", "forest"), ("north", "frostpeak"), ("west", "graveyard"),
                             ("west", "west"), ("south", "rookhaven"), ("south", "oasis"),
                             ("south", "minotaurs"), ("east", "harbour"), ("east", "mire"),
                             ("north", "elves"), ("west", "orcs"), ("west", "corsair")):
            self.lay_road(self.gates[gate], places[target], width=2)
        print("  [world2] buildings ...")
        self.build_town()
        self.build_landmarks()
        print("  [world2] underground ...")
        self.flood_reachable()
        self.build_sewers()
        self.build_areas()
        print("  [world2] rendering ...")
        self.render_surface()
        self.render_caves()
        self.place_transitions()
        self.scatter_decor()
        for x, y, z, item in self.later_items:
            self.wb.add_item(x, y, z, item, protect=True)
        self.finish_walls()
        self.write()

    def free_area(self, x1, y1, x2, y2, want=(GRASS, SAND, SNOW, DIRT, "rock soil")):
        return all(self.surface.get(x, y) in want and (x, y) not in self.reserved
                   for y in range(y1, y2 + 1) for x in range(x1, x2 + 1))

    def hut(self, near, w, h, wall, floor, roof, door_side="S", search=14):
        """A small building near a point; returns its lot or None."""
        for r in range(0, search):
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    if max(abs(dx), abs(dy)) != r:
                        continue
                    x1, y1 = near[0] + dx, near[1] + dy
                    if self.free_area(x1 - 1, y1 - 1, x1 + w, y1 + h):
                        lot = (x1, y1, x1 + w - 1, y1 + h - 1, door_side)
                        door = self.door_pos(lot)
                        self.wb.build_room(lot[0], lot[1], lot[2], lot[3], 7, wall_base=wall,
                                           floor_id=floor, windows=True, roof=roof,
                                           doors=[(door[0], door[1], 1633 if door_side in "NS" else 1630)])
                        for yy in range(y1 - 1, y1 + h + 1):
                            for xx in range(x1 - 1, x1 + w + 1):
                                self.reserved.add((xx, yy))
                        out = self.outside_of(lot, door)
                        if self.surface.get(*out) in (GRASS, SNOW, SAND):
                            self.surface.set(out[0], out[1], DIRT)
                        return lot
        return None

    def inside(self, lot):
        x1, y1, x2, y2, side = lot
        return ((x1 + x2) // 2, y1 + 1 if side == "S" else y2 - 1)

    def build_landmarks(self):
        wb, p, rng = self.wb, self.places, self.rng
        # -- harbour: a plank pier into deep water, the captain at its end
        hx, hy = p["harbour"]
        pier = []
        x = hx
        while len(pier) < 9 and x < hx + 30:
            x += 1
            if self.surface.get(x, hy) == WATER:
                pier.append((x, hy))
        for t in pier:
            self.bridges.add(t)
            self.bridges.add((t[0], t[1] + 1))
        end = pier[-1] if pier else (hx, hy)
        self.layout["npcs"]["blackwake"] = [end[0], end[1], 7]
        self.later_items.append((end[0] - 1, end[1] + 1, 7, 2561))
        hut = self.hut((hx - 9, hy - 7), 6, 5, gw.W_FRAME, gw.G_WOOD, "tiled")
        # -- ferry dock south-west of town
        fx, fy = self.land_point((TOWN[0] - 16, TOWN[1] + 30))
        self.layout["npcs"]["finnick"] = [fx, fy, 7]
        # -- western frontier outpost: a stone lodge behind a fence
        lot = self.hut(p["west"], 7, 6, gw.W_STONE, gw.G_STONE_FLOOR, "flat")
        if lot:
            self.layout["npcs"]["borin"] = list(self.inside(lot)) + [7]
            self.later_items.append((lot[0] + 1, lot[1] + 1, 7, 2519))
        else:
            self.layout["npcs"]["borin"] = list(self.land_point(p["west"])) + [7]
        # -- oasis: a pond with palms and the nomad's bamboo hut
        ox, oy = p["oasis"]
        for y in range(oy - 4, oy + 5):
            for x in range(ox - 5, ox + 6):
                if dist((x, y), (ox + 7, oy)) < 3.2 + self.noise.value(x / 2.0, y / 2.0):
                    self.surface.set(x, y, WATER)
                    self.reserved.add((x, y))
        for k in range(10):
            ang = k * 0.63
            px, py = int(ox + 7 + math.cos(ang) * 5), int(oy + math.sin(ang) * 4)
            if self.surface.get(px, py) == SAND and (px, py) not in self.reserved:
                self.later_items.append((px, py, 7, rng.choice([3639, 3640, 2547])))
                self.reserved.add((px, py))
        lot = self.hut((ox - 6, oy - 2), 5, 5, gw.W_BAMBOO, gw.G_WOOD, None, door_side="E")
        self.layout["npcs"]["zahra"] = list(self.inside(lot) if lot else self.land_point(p["oasis"])) + [7]
        # -- Frostpeak: three huts on the snow around a campfire
        fpx, fpy = p["frostpeak"]
        for k, off in enumerate(((-8, -3), (5, -4), (-2, 5))):
            self.hut((fpx + off[0], fpy + off[1]), 5, 4, gw.W_FRAME, gw.G_WOOD, "tiled", search=6)
        self.later_items.append((fpx, fpy, 7, 1998))
        self.reserved.add((fpx, fpy))
        # -- Rookhaven: a farming hamlet with fields and rentable cottages
        rx, ry = p["rookhaven"]
        house_id = 2001
        for k, off in enumerate(((-10, -6), (2, -8), (-12, 4), (4, 3))):
            lot = self.hut((rx + off[0], ry + off[1]), rng.randint(6, 7), 5,
                           rng.choice([gw.W_FRAME, gw.W_BRICK]), gw.G_WOOD, "tiled", search=8)
            if lot:
                self.furnish(lot, "home")
                door = self.door_pos(lot)
                ex = self.outside_of(lot, door)
                self.layout["houses"].append({
                    "id": house_id, "name": "Rookhaven Cottage %d" % (k + 1),
                    "door": [door[0], door[1], 7], "exit": [ex[0], ex[1], 7],
                    "rect": [lot[0], lot[1], lot[2], lot[3], 7], "rent": 250})
                house_id += 1
        for k in range(3):
            fx1, fy1 = rx - 18 + k * 9, ry + 10
            if self.free_area(fx1, fy1, fx1 + 6, fy1 + 5, want=(GRASS,)):
                wb.build_fence_rect(fx1, fy1, fx1 + 6, fy1 + 5, 7, openings=[(fx1 + 3, fy1)])
                for y in range(fy1 + 1, fy1 + 5):
                    for x in range(fx1 + 1, fx1 + 6):
                        self.surface.set(x, y, SOIL)
                        self.later_items.append((x, y, 7, 3653))
                for y in range(fy1, fy1 + 6):
                    for x in range(fx1, fx1 + 7):
                        self.reserved.add((x, y))
        # -- orc war camp: palisade, fire and totems
        ox, oy = p["orcs"]
        for x in range(ox - 8, ox + 9):
            for y in range(oy - 7, oy + 8):
                ring = abs(x - ox) == 8 or abs(y - oy) == 7
                gap = (y == oy + 7 and abs(x - ox) <= 1)
                if ring and not gap and self.surface.get(x, y) in (GRASS, SNOW, SAND, DIRT):
                    wb.set_fence(x, y, 7)
        self.later_items.append((ox, oy, 7, 1998))
        for tx_, ty_ in ((ox - 4, oy - 4), (ox + 4, oy - 3)):
            if self.surface.get(tx_, ty_) in (GRASS, SNOW, DIRT):
                self.later_items.append((tx_, ty_, 7, 2300))
                self.reserved.add((tx_, ty_))
        # -- graveyard: rows of graves among dead trees
        gx, gy = p["graveyard"]
        for y in range(gy - 5, gy + 6, 2):
            for x in range(gx - 7, gx + 8, 2):
                if self.surface.get(x, y) == GRASS and (x, y) not in self.roads and (x, y) not in self.reserved:
                    self.later_items.append((x, y, 7, 1988 if (x + y) % 4 else 1989))
                    self.reserved.add((x, y))
        for k in range(5):
            dx, dy = rng.randint(-10, 10), rng.randint(-8, 8)
            t = (gx + dx, gy + dy)
            if self.surface.get(*t) == GRASS and t not in self.reserved:
                self.later_items.append((t[0], t[1], 7, 3612))
                self.reserved.add(t)
        # -- elven glade: a stone circle around a holy tree
        ex_, ey_ = p["elves"]
        self.later_items.append((ex_, ey_, 7, 3613))
        self.reserved.add((ex_, ey_))
        for k in range(8):
            ang = k * math.pi / 4
            t = (int(round(ex_ + math.cos(ang) * 4)), int(round(ey_ + math.sin(ang) * 4)))
            if self.surface.get(*t) in (GRASS, DIRT) and t not in self.reserved:
                self.later_items.append((t[0], t[1], 7, 1996))
                self.reserved.add(t)
        # -- ruins scattered in the wilds
        landmarks = {name: [x, y, 7] for name, (x, y) in p.items()}
        landmarks["town"] = [TOWN[0], TOWN[1], 7]
        for centre, r, kind in ISLETS:
            landmarks[kind + " islet"] = [centre[0], centre[1], 7]
        for k in range(6):
            for _ in range(60):
                c = (rng.randint(CX - RX + 30, CX + RX - 30), rng.randint(CY - RY + 30, CY + RY - 30))
                if dist(c, TOWN) > 60 and self.free_area(c[0] - 4, c[1] - 4, c[0] + 4, c[1] + 4, want=(GRASS, SAND, SNOW)):
                    self.ruin(c)
                    landmarks["ruin %d" % (k + 1)] = [c[0], c[1], 7]
                    break
        self.layout["landmarks"] = landmarks
        # -- named places for the travel NPCs
        isl = {kind: centre for centre, r, kind in ISLETS}
        dest = {"frostpeak": p["frostpeak"], "oasis": p["oasis"], "jungle": isl["jungle"],
                "dragon crag": isl["crag"], "rookhaven": p["rookhaven"], "cove": p["corsair"],
                "forest": p["forest"], "desert": p["oasis"], "citadel": p["elves"]}
        for name, pt in dest.items():
            pt = self.open_point(pt)
            self.reserved.add(pt)
            self.layout["places"][name] = [pt[0], pt[1], 7]
        self.build_islet_life()

    def ruin(self, c):
        """Broken walls and cracked tiles of a forgotten building."""
        wb, rng = self.wb, self.rng
        w, h = rng.randint(5, 8), rng.randint(4, 6)
        x1, y1 = c[0] - w // 2, c[1] - h // 2
        for x in range(x1, x1 + w):
            for y in range(y1, y1 + h):
                edge = x in (x1, x1 + w - 1) or y in (y1, y1 + h - 1)
                if edge and rng.random() < 0.55:
                    wb.set_wall(x, y, 7, gw.W_STONE)
                elif not edge and rng.random() < 0.5:
                    self.later_items.append((x, y, 7, rng.choice([1796, 2200, 1772])))
                self.reserved.add((x, y))
        for x in range(x1 + 1, x1 + w - 1):
            for y in range(y1 + 1, y1 + h - 1):
                if rng.random() < 0.6:
                    wb.set_ground(x, y, 7, rng.choice([573, 574, 575, 576]))
                    wb.protected[7].add((x, y))

    def build_islet_life(self):
        rng = self.rng
        (jx, jy), jr, _ = ISLETS[0]
        # dense jungle: jungle grass, palms and banana trees
        for y in range(jy - jr, jy + jr + 1):
            for x in range(jx - jr, jx + jr + 1):
                if self.surface.get(x, y) == GRASS and (x, y) not in self.reserved and rng.random() < 0.22:
                    self.later_items.append((x, y, 7, rng.choice([3696, 3696, 3639, 2547, 3640])))
                    self.reserved.add((x, y))

    def wildlife(self):
        """Animals and wanderers on a loose grid over every biome."""
        rng = self.rng
        fauna = {
            GRASS: [("rabbit", 3), ("deer", 2), ("wolf", 3), ("bear", 1), ("snake", 2), ("wasp", 2),
                    ("pig", 2), ("sheep", 2), ("dog", 1)],
            "forest": [("wolf", 3), ("bear", 2), ("spider", 3), ("war wolf", 1), ("poison spider", 2)],
            SNOW: [("winter wolf", 3), ("polar bear", 2), ("frost troll", 3)],
            SAND: [("scorpion", 3), ("cobra", 2), ("hyena", 3), ("lion", 1), ("larva", 2)],
            SWAMP: [("slime", 2), ("swamp troll", 3), ("crocodile", 2), ("bug", 3)],
            "jungle": [("terror bird", 3), ("carniphila", 2), ("centipede", 3), ("spit nettle", 2),
                       ("lizard templar", 2), ("lizard sentinel", 2), ("lizard snakecharmer", 1)],
            "crag": [("dragon", 2), ("fire elemental", 2), ("stone golem", 2), ("cyclops", 2)],
        }
        placed = 0
        for gy in range(Y_MIN + 8, Y_MAX - 8, 15):
            for gx in range(X_MIN + 8, X_MAX - 8, 15):
                x, y = gx + rng.randint(-6, 6), gy + rng.randint(-6, 6)
                if self.surface.get(x, y) not in (GRASS, SAND, SNOW, DIRT, "rock soil") or \
                        (x, y) in self.reserved or (x, y) in self.roads or dist((x, y), TOWN) < 52:
                    continue
                biome = self.biome.get((x, y), GRASS)
                if biome == GRASS and self.forest.get((x, y), 0) > 0.55:
                    biome = "forest"
                choices = fauna.get(biome)
                if not choices:
                    continue
                name, count = rng.choice(choices)
                self.wb.add_spawn(self.race(name), x, y, 7, radius=5, count=count,
                                  regen=rng.randint(60, 150))
                self.reserved.add((x, y))           # no tree on the spawn point
                placed += 1
        print("    wildlife: %d spawn points" % placed)

    def build_areas(self):
        p = self.places
        tx, ty = TOWN
        self.wildlife()
        # deeper adventures on the islets
        (jx, jy), _, _ = ISLETS[0]
        self.area("Tiquanda temple vaults", (jx, jy), [8, 9],
                  {8: [("lizard templar", 6), ("lizard sentinel", 6), ("centipede", 4)],
                   9: [("lizard snakecharmer", 4), ("hydra", 2), ("giant spider", 2)]},
                  chest=(127, "3388, 3043"), radius=18, chambers=7,
                  link_to=tuple(self.layout["places"]["jungle"][:2]))
        (cx_, cy_), _, _ = ISLETS[1]
        self.area("Crag magma vents", (cx_ - 4, cy_ + 6), [8],
                  {8: [("fire devil", 4), ("fire elemental", 4), ("dragon", 2)]},
                  chest=(138, "3280, 3043 Amount=2"), radius=14, chambers=5,
                  link_to=tuple(self.layout["places"]["dragon crag"][:2]))
        # (name, centre, floors, {floor: [(monster, count)]}, boss, chest, surface)
        self.area("Espgard catacombs", (tx - 8, ty - 30), [8, 9, 10, 11, 12],
                  {8: [("rat", 9), ("cave rat", 6)], 9: [("skeleton", 6), ("ghoul", 4)],
                   10: [("vampire", 3), ("necromancer", 3), ("ghost", 3)],
                   11: [("warlock", 2), ("monk", 4), ("priestess", 3)],
                   12: [("demon", 2), ("behemoth", 2), ("dragon lord", 2)]},
                  boss="archprelate malakor", chest=(113, "3366, 3043 Amount=2"),
                  entrance="ladder", chambers=11, radius=30, styles={10: "crypt", 11: "crypt"})
        self.area("Rat king's warren", (tx + 26, ty + 26), [8, 9],
                  {8: [("rat", 9), ("cave rat", 6), ("bug", 3)], 9: [("cave rat", 6), ("rotworm", 6)]},
                  boss="festerfang the rat king", chest=(101, "3411, 3286, 3031 Amount=50"),
                  entrance="grate", chambers=8, radius=20)
        self.area("Rookhaven cellars", p["rookhaven"], [8],
                  {8: [("rat", 6), ("bug", 6), ("spider", 3)]}, chest=(116, "3358, 3273"),
                  surface_monsters=[("rabbit", 6), ("sheep", 4), ("pig", 3), ("deer", 3)],
                  chambers=6, radius=16)
        self.area("Whispering caves", p["forest"], [8, 9],
                  {8: [("bear", 4), ("wolf", 6), ("spider", 6)], 9: [("poison spider", 6), ("troll", 6)]},
                  chest=(118, "3352, 3378"),
                  surface_monsters=[("wolf", 8), ("bear", 4), ("deer", 4), ("wasp", 4)])
        self.area("Frostpeak ice caves", p["frostpeak"], [8, 9],
                  {8: [("frost troll", 8), ("winter wolf", 6)], 9: [("yeti", 2), ("polar bear", 4)]},
                  chest=(120, "3284"),
                  surface_monsters=[("winter wolf", 6), ("polar bear", 4), ("frost troll", 4)])
        self.area("Orc fortress tunnels", p["orcs"], [8, 9, 10],
                  {8: [("orc", 8), ("orc spearman", 6)], 9: [("orc warrior", 6), ("orc shaman", 4)],
                   10: [("orc berserker", 4), ("orc leader", 3), ("orc warlord", 2)]},
                  boss="warlord grokka", chest=(126, "3305, 3369"),
                  surface_monsters=[("orc", 8), ("orc spearman", 4), ("orc rider", 2)])
        self.area("Dwarven border mines", p["west"], [8, 9, 10],
                  {8: [("dwarf", 8), ("rotworm", 6)], 9: [("dwarf soldier", 6), ("dwarf guard", 3)],
                   10: [("dwarf geomancer", 3), ("dwarf guard", 4)]},
                  chest=(135, "3305, 3092"), chambers=10,
                  surface_monsters=[("dwarf", 4), ("bear", 3)])
        self.area("Ghostlands crypt", p["graveyard"], [8, 9, 10],
                  {8: [("skeleton", 8), ("ghoul", 6)], 9: [("ghost", 4), ("mummy", 4), ("banshee", 2)],
                   10: [("lich", 2), ("vampire", 3), ("demon skeleton", 3)]},
                  chest=(136, "3567, 3043"),
                  surface_monsters=[("skeleton", 6), ("ghoul", 4)], styles={9: "crypt", 10: "crypt"})
        self.area("Mintwallin labyrinth", p["minotaurs"], [8, 9],
                  {8: [("minotaur", 9), ("minotaur archer", 4)],
                   9: [("minotaur guard", 6), ("minotaur mage", 4)]},
                  chest=(129, "3410, 3375"), chambers=12, radius=24,
                  surface_monsters=[("minotaur", 4)])
        self.area("Sunscorch tombs", p["oasis"], [8, 9, 10],
                  {8: [("larva", 8), ("scarab", 6)], 9: [("mummy", 6), ("ancient scarab", 3)],
                   10: [("mummy", 4), ("lich", 2)]},
                  boss="pharaoh khephren", chest=(131, "3433, 3043 Amount=3"),
                  surface_monsters=[("scarab", 4), ("hyena", 6), ("lion", 3), ("cobra", 3)],
                  styles={9: "tomb", 10: "tomb"})
        self.area("Green mire hollows", p["mire"], [8, 9],
                  {8: [("swamp troll", 8), ("slime", 4)], 9: [("giant spider", 2), ("tarantula", 4)]},
                  chest=(125, "3577, 3079"),
                  surface_monsters=[("swamp troll", 6), ("witch", 3), ("crocodile", 3)])
        self.area("Corsair smugglers' cave", p["corsair"], [8, 9],
                  {8: [("smuggler", 8), ("bandit", 6)], 9: [("wild warrior", 6), ("hunter", 4)]},
                  boss="dread captain vance", chest=(133, "3279, 3031 Amount=100"),
                  surface_monsters=[("bandit", 6), ("smuggler", 4)])
        self.area("Elven glade grottoes", p["elves"], [8],
                  {8: [("elf scout", 6), ("elf arcanist", 3), ("elf", 6)]}, chest=(123, "3350"),
                  surface_monsters=[("elf", 6), ("elf scout", 4)])
        self.area("Amazon camp cellars", p["amazons"], [8],
                  {8: [("amazon", 8), ("valkyrie", 6)]}, chest=(119, "3280"),
                  surface_monsters=[("amazon", 6), ("valkyrie", 4), ("witch", 2)])
        # the deep dragon pits under the western cliffs
        self.area("Dragon crag pits", (p["west"][0] + 12, p["west"][1] - 70), [9, 10, 11],
                  {9: [("dragon", 4), ("fire elemental", 3)], 10: [("dragon", 4), ("dragon lord", 2)],
                   11: [("dragon lord", 3), ("fire devil", 3)]},
                  boss="ignis the eternal", chest=(139, "3392, 3043 Amount=5"), entrance="hole")

    def place_transitions(self):
        wb = self.wb
        for (x, y) in self.sewer_grates:
            wb.link_sewer_grate(x, y, 7)
            self.layout["transitions"].append({"kind": "grate", "pos": [x, y, 7]})
        self.layout["places"]["sewer_grate"] = [self.sewer_grates[0][0], self.sewer_grates[0][1], 7]
        for (x, y), z, kind, name, top in self.cave_entrances:
            # an area whose first floor lies deeper than z8 is reached by a
            # shaft: on each floor in between a short passage leads from the
            # landing to the next hole down
            shaft = []
            land = top if kind == "hole" else (top[0], top[1] + 1)
            for zi in range(8, z):
                h = (land[0] + 3, land[1])
                self.carve_tunnel_render(zi, land, (h[0], h[1] + 1))
                self.carve_tunnel_render(zi, h, (h[0], h[1] + 1))
                shaft.append((h, zi))
                land = h
            # connect the surface spot (or the shaft's foot) with the first
            # chamber by a short tunnel
            self.carve_tunnel_render(z, land if shaft else top, (x, y))
            for h, zi in shaft:
                wb.link_cave_hole(h[0], h[1], zi)
                self.layout["transitions"].append({"kind": "hole", "area": name, "pos": [h[0], h[1], zi],
                                                   "below": [h[0], h[1], zi + 1]})
            if kind == "ladder" or kind == "grate":
                wb.link_sewer_grate(top[0], top[1] + 1, 7)
            else:
                wb.link_cave_hole(top[0], top[1], 7)
            self.layout["transitions"].append({"kind": kind, "area": name, "pos": [top[0], top[1], 7]})
        for upper, lower, z in self.cave_links:
            # rope spot under a hole one floor up
            if lower is not None:
                self.carve_tunnel_render(z, upper, lower)
            else:
                lower = upper
            wb.link_cave_hole(upper[0], upper[1], z - 1)
            self.layout["transitions"].append({"kind": "hole", "pos": [upper[0], upper[1], z - 1],
                                               "below": [lower[0], lower[1], z]})
        for (x, y), z, qid, contents in self.chests:
            wb.add_quest_chest(x, y, z, qid, contents)
            self.layout["quest_chests"].append({"id": qid, "pos": [x, y, z]})

    def carve_tunnel_render(self, z, a, b):
        """Tunnels added after rendering: carve and re-render the area."""
        grid = self.caves[z]
        before = dict(grid.cells)
        self.carve_tunnel(grid, a, b)
        grid.set(a[0], a[1], CAVE)
        touched = set()
        for (x, y), c in grid.cells.items():
            # every cell whose class changed (rock halo turned into tunnel
            # included) is redrawn together with its neighbourhood
            if c != ROCK and before.get((x, y), ROCK) != c:
                for dy in range(-3, 4):
                    for dx in range(-3, 4):
                        touched.add((x + dx, y + dy))
        for (x, y) in touched:
            if (x, y) not in grid.cells:
                grid.cells[(x, y)] = ROCK
            if (x, y) in self.wb.protected[z]:
                continue
            ground, items = self.rules.render(grid.cells[(x, y)], grid.neigh(x, y), x, y)
            self.wb.items[z].pop((x, y), None)
            if ground:
                self.wb.set_ground(x, y, z, ground)
            for i in items:
                self.wb.insert_border_item(x, y, z, i)

    def finish_walls(self):
        wb = self.wb
        # sewer walls and water on top of the rendered stone floor
        for (x, y) in self.sewer_water:
            if (x, y) not in wb.protected[8]:
                wb.set_ground(x, y, 8, 4608)
        for z, wall_dict in list(wb.walls.items()):
            conn = wb.wall_connect[z] | set(wall_dict.keys())
            for (x, y), base in wall_dict.items():
                mask = 0
                if (x, y - 1) in conn:
                    mask |= 1
                if (x + 1, y) in conn:
                    mask |= 2
                if (x, y + 1) in conn:
                    mask |= 4
                if (x - 1, y) in conn:
                    mask |= 8
                wb.insert_border_item(x, y, z, base + gw.WALL_MASK_OFFSET.get(mask, 0))
        for z, fset in list(wb.fences.items()):
            for (x, y) in fset:
                fmask = 0
                if (x, y - 1) in fset:
                    fmask |= 1
                if (x + 1, y) in fset:
                    fmask |= 2
                if (x, y + 1) in fset:
                    fmask |= 4
                if (x - 1, y) in fset:
                    fmask |= 8
                if fmask == 9:
                    fid = 2173
                elif fmask in (2, 8, 10):
                    fid = 2174
                elif fmask in (1, 4, 5):
                    fid = 2172
                else:
                    fid = 2171
                wb.add_item(x, y, z, fid, protect=True)

    def write(self):
        gw.write_sectors_and_monster_db(self.wb)
        self.layout["places"]["newbie_start"] = [TEMPLE_SPAWN[0], TEMPLE_SPAWN[1], 7]
        LAYOUT_PATH.write_text(json.dumps(self.layout, indent=1), encoding="utf-8")
        print("  [world2] layout manifest: %d NPC homes, %d houses, %d bosses, %d chests -> %s" % (
            len(self.layout["npcs"]), len(self.layout["houses"]), len(self.layout["bosses"]),
            len(self.layout["quest_chests"]), LAYOUT_PATH))


def main():
    World().build()


if __name__ == "__main__":
    main()
