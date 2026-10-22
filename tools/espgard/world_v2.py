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
import zlib
from collections import defaultdict, deque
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

# Dungeon styles learned by style_learn.py from the 7.7 map. Per style: the
# main floor class, other floor classes laid in noise patches with their
# share, and what fills the pools of dead-end leaves.
STYLE_FLOORS = {
    "rookcave": ("dirt floor", [("muddy floor", 0.30), ("stone floor", 0.06)], "water"),
    "mines": ("muddy floor", [("a stone tile", 0.28), ("dirt floor", 0.25)], None),
    "orc": ("dirt floor", [("rock soil", 0.28), ("muddy floor", 0.12)], None),
    "minotaur": ("dirt floor", [("dirt", 0.30), ("muddy floor", 0.12)], None),
    "dragon": ("dirt floor", [("muddy floor", 0.30)], "lava"),
    "frost": ("dirt floor", [("muddy floor", 0.35)], "ice"),
    "fire": ("dirt floor", [("stone floor", 0.22), ("black marble floor", 0.12)], "lava"),
    "smuggler": ("dirt floor", [("black marble floor", 0.30), ("muddy floor", 0.10)], "water"),
    "swamp": ("muddy floor", [("dirt floor", 0.35)], "swamp"),
    "tomb": ("muddy floor", [("sand", 0.38)], None),
    "crypt": ("muddy floor", [("a stone tile", 0.28), ("black marble floor", 0.12)], None),
    "cyclops": ("a stone tile", [("muddy floor", 0.12)], "lava"),
    "elf": ("dirt floor", [("muddy floor", 0.30)], "water"),
    "troll": ("dirt floor", [("muddy floor", 0.40)], "water"),
}

# which 7.7 dungeon each hunting area's caves take after (per floor or all)
AREA_STYLES = {
    "Tiquanda temple vaults": {8: "swamp", 9: "crypt"},
    "Crag magma vents": "fire",
    "Espgard catacombs": {8: "rookcave", 9: "crypt", 12: "dragon"},
    "Rat king's warren": "rookcave",
    "Rookhaven cellars": "rookcave",
    "Whispering caves": "troll",
    "Frostpeak ice caves": "frost",
    "Orc fortress tunnels": "orc",
    "Dwarven border mines": "mines",
    "Ghostlands crypt": {8: "crypt"},
    "Mintwallin labyrinth": "minotaur",
    "Sunscorch tombs": {8: "tomb"},
    "Green mire hollows": "swamp",
    "Corsair smugglers' cave": "smuggler",
    "Elven glade grottoes": "elf",
    "Amazon camp cellars": "elf",
    "Dragon crag pits": "dragon",
}

# Deepforge, the dwarven city in a great cavern four floors down
CITY = (31962, 32176)
CITY_Z = 11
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
        names = {i: t.name for i, t in load_objects(ROOT / "data" / "espgard" / "dat" / "objects.srv").items()}
        for cls, pairs in data["variants"].items():
            total = float(sum(n for _, n in pairs))
            # only grounds that really are common inside the terrain count as
            # plain variants; rare ones (a lone cave-wall ground inside rock)
            # must not wash out the learned edge grounds, and only those that
            # are the same ground (sand, not the sandstone floor of a tomb)
            main = names.get(pairs[0][0])
            pairs = [(g, n) for g, n in pairs if n / total >= 0.012 and names.get(g) == main]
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
        r = random.Random((x * 73856093) ^ (y * 19349663) ^ zlib.crc32(cls.encode()))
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
        self.caves = {z: Grid() for z in range(8, 15)}
        self.cave_style = {z: {} for z in range(8, 15)}
        self.area_nodes = []
        self.spawn_marks = set()         # reserved only to keep trees off spawn points
        self.stair_links = []            # (x, y, z_top): stairs down, stairs up below
        self.ramp_links = []             # (x, y): ramp up a plateau's south face at (x, y)
        self.area_hints = {}             # area name -> who lives on its first floor
        self.gate_roads = defaultdict(list)
        self.ladder_links = []           # (x, y, z_bot): ladder up, grate above
        style_path = Path(__file__).with_name("style_rules.json")
        self.style_rules = json.loads(style_path.read_text(encoding="utf-8")) if style_path.exists() else {}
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
                if e < sea + 0.025 and biome == SAND:
                    cls = SAND                                   # desert beaches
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
        self.shape_coast()
        # swamp never touches a mountain: the CipSoft map has no edge pieces
        # for that seam, so keep a grass margin between them
        for (x, y), cls in list(self.surface.cells.items()):
            if cls == SWAMP and any(self.surface.get(x + dx, y + dy) == MOUNTAIN
                                    for dx in range(-2, 3) for dy in range(-2, 3)):
                self.surface.set(x, y, GRASS)

    def shape_coast(self):
        """Smooth the sea's edge (lone teeth of land and notches of water
        make neighbourhoods CipSoft never drew, which render as hard
        squares) and give the sea a beach at least two tiles wide."""
        g = self.surface
        sea = set()
        queue = deque([(X_MIN, Y_MIN)])
        sea.add((X_MIN, Y_MIN))
        while queue:
            x, y = queue.popleft()
            for dx, dy in DIRS4:
                n = (x + dx, y + dy)
                if n not in sea and X_MIN <= n[0] <= X_MAX and Y_MIN <= n[1] <= Y_MAX and g.get(*n) == WATER:
                    sea.add(n)
                    queue.append(n)
        for _ in range(3):
            to_sea, to_land = [], []
            edge = set()
            for (x, y) in sea:
                for dx, dy in DIRS8:
                    n = (x + dx, y + dy)
                    if n not in sea and X_MIN < n[0] < X_MAX and Y_MIN < n[1] < Y_MAX:
                        edge.add(n)
                        edge.add((x, y))
            for p in edge:
                wet = sum(1 for dx, dy in DIRS8 if (p[0] + dx, p[1] + dy) in sea)
                if p not in sea and wet >= 5 and g.get(*p) != MOUNTAIN:
                    to_sea.append(p)
                elif p in sea and wet <= 3:
                    land = [g.get(p[0] + dx, p[1] + dy) for dx, dy in DIRS8 if (p[0] + dx, p[1] + dy) not in sea]
                    land = [c for c in land if c not in (MOUNTAIN, None)] or [SAND]
                    to_land.append((p, max(set(land), key=land.count)))
            for p in to_sea:
                g.set(p[0], p[1], WATER)
                sea.add(p)
            for p, cls in to_land:
                g.set(p[0], p[1], cls)
                sea.discard(p)
        # desert beaches at least two tiles wide (elsewhere grass meets the
        # sea with an earthy shore, as on Rookgaard)
        for (x, y) in list(g.cells):
            c = g.get(x, y)
            if c in (GRASS, SNOW) and self.biome.get((x, y)) == SAND and \
                    any((x + dx, y + dy) in sea for dx in range(-2, 3) for dy in range(-2, 3)):
                g.set(x, y, SAND)
        self.sea = sea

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
            if cls == DIRT and width > 1 and dist((x, y), TOWN) > 48:
                # (inside the town the road follows its streets as they are)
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
                    if (tx, ty) != (x, y):
                        continue                # only the road itself bridges water
                    self.bridges.add((tx, ty))
                elif c != MOUNTAIN and (tx, ty) not in self.reserved and \
                        priority.get(c, 0) < priority[cls] and not (c == SAND and cls == DIRT):
                    # (desert tracks stay sand: no dirt road crosses a desert)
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
        # a door onto a cobbled street gets a cobbled step, not a dirt one
        cls = COBBLE if self.surface.get(gx, gy) == COBBLE else DIRT
        steps = 0
        while (x, y) != (gx, gy) and steps < 30:
            if (x, y) not in self.reserved and self.surface.get(x, y) in (GRASS, SAND, SNOW):
                self.surface.set(x, y, cls)
            if x != gx and (abs(gx - x) >= abs(gy - y) or y == gy):
                x += 1 if gx > x else -1
            else:
                y += 1 if gy > y else -1
            steps += 1

    UPPER_FLOOR_ROLES = ("tavern", "knight_guild", "paladin_guild", "sorcerer_guild", "druid_guild",
                         "archive", "bank")

    def build_house(self, lot, wall, floor, roof, role):
        wb = self.wb
        x1, y1, x2, y2, side = lot
        door = self.door_pos(lot)
        door_item = 1633 if side in ("N", "S") else 1630
        upper = role in self.UPPER_FLOOR_ROLES and y2 - y1 >= 4 and x2 - x1 >= 4
        wb.build_room(x1, y1, x2, y2, 7, wall_base=wall, floor_id=floor,
                      doors=[(door[0], door[1], door_item)], windows=True, roof=None if upper else roof)
        out = self.outside_of(lot, door)
        self.path_to_street(out)
        self.furnish(lot, role)
        if upper:
            self.upper_floor(lot, wall, floor, roof, role)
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

    def upper_floor(self, lot, wall, floor, roof, role):
        """A second storey on z6 under its own roof, reached by stairs in the
        corner away from the door: guest rooms over the tavern, libraries
        over the guilds and the archive, the strongroom over the bank."""
        wb = self.wb
        x1, y1, x2, y2, side = lot
        wb.build_room(x1, y1, x2, y2, 6, wall_base=wall, floor_id=floor, doors=None,
                      windows=True, roof=roof)
        # stairs up at (sx, sy) on z7 lead to (sx, sy - 1) on z6
        # (east/west doors: the middle column, clear of the NPC and the doorway)
        sx = x2 - 1 if side in ("N", "S") else (x1 + x2) // 2
        sy = y2 - 2 if side == "N" else y1 + 2
        self.stair_links.append((sx, sy, 6))
        keep = {(sx, sy + d) for d in (-1, 0, 1)}
        inner = [(x, y) for y in range(y1 + 1, y2) for x in range(x1 + 1, x2)
                 if all((x + dx, y + dy) not in keep for dx in (-1, 0, 1) for dy in (-1, 0, 1))]
        north = [(x, y) for (x, y) in inner if y == y1 + 1]
        if role == "tavern":
            for (x, y) in north[::2]:
                if (x, y + 1) in inner:
                    self.later_items.append((x, y, 6, 2487))
                    self.later_items.append((x, y + 1, 6, 2488))
        elif role == "bank":
            for (x, y) in north[::2]:
                self.later_items.append((x, y, 6, 2431))
        else:
            for k, (x, y) in enumerate(north):
                self.later_items.append((x, y, 6, (2435, 2436, 2437)[k % 3]))
            mid = ((x1 + x2) // 2, (y1 + y2) // 2 + 1)
            if mid in inner:
                self.later_items.append((mid[0], mid[1], 6, 2322))
        self.layout.setdefault("landmarks", {})["upstairs %s" % role] = [sx, sy - 1, 6]

    def furnish(self, lot, role, z=7):
        wb, rng = self.wb, self.rng
        x1, y1, x2, y2, side = lot
        inner = [(x, y) for y in range(y1 + 1, y2) for x in range(x1 + 1, x2)]
        door = self.door_pos(lot)
        keep_clear = {(door[0] + dx, door[1] + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)}

        def put(x, y, item):
            if (x, y) in keep_clear:
                return False
            wb.add_item(x, y, z, item, protect=True)
            keep_clear.add((x, y))
            return True

        far_wall_y = y1 + 1 if side == "S" else y2 - 1
        if role == "depot":
            # a row of lockers against the far wall, one per cubicle
            ly = y1 + 1 if side != "N" else y2 - 1
            for x in range(x1 + 1, x2, 2):
                if (x, ly) not in keep_clear:
                    wb.add_item(x, ly, z, 3499 if side != "N" else 3497, protect=True)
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

    def apply_style(self, z, cells, style):
        """Lay a learned dungeon style's floor mix on freshly carved cells."""
        base, mix, _pool = STYLE_FLOORS[style]
        grid = self.caves[z]
        for (x, y) in cells:
            if grid.cells.get((x, y)) not in (CAVE, MUD):
                continue
            cls = base
            for k, (other, share) in enumerate(mix):
                if self.noise.value(x / 5.0 + 37 * k + z * 11, y / 5.0 + 19 * k + z * 3) < share:
                    cls = other
                    break
            grid.cells[(x, y)] = cls
            self.cave_style[z][(x, y)] = style

    def cave_network(self, z, center, radius, chambers, rng=None, mud=0.15, pools=0,
                     extra_loops=0.3, dead_ends=4, style=None):
        """Chambers spread around center, joined by a spanning tree of
        winding tunnels plus a few loops and dead-end side passages.
        Returns the chamber centres (first one nearest to center)."""
        rng = rng or self.rng
        grid = self.caves[z]
        before = set(p for p, c in grid.cells.items() if c != ROCK)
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
        # the style's floor mix (or muddy patches) and the odd pool
        pool_cls = WATER
        if style:
            self.apply_style(z, [p for p, c in grid.cells.items() if c != ROCK and p not in before], style)
            pool_cls = STYLE_FLOORS[style][2]
        else:
            for (x, y), c in list(grid.cells.items()):
                if c == CAVE and self.noise.value(x / 4.0 + z * 7, y / 4.0) < mud:
                    grid.cells[(x, y)] = MUD
        # pools only in dead-end leaves (never on a through passage, and
        # never the first one, which holds the area's chest)
        for p in ends[1:1 + pools] if pool_cls else ():
            self.carve_blob(grid, p[0], p[1], 3)
            for y in range(p[1] - 2, p[1] + 3):
                for x in range(p[0] - 2, p[0] + 3):
                    if dist((x, y), p) < 1.3 + self.noise.value(x / 1.7 + 11, y / 1.7) * 0.9:
                        grid.set(x, y, pool_cls)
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

    def flood_reachable(self, quiet=False):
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
        if not quiet:
            print("    reachable surface: %d tiles" % len(seen))

    def open_valleys(self, min_size=10):
        """Land walled in by mountain ridges gets a canyon cut through the
        rock to the rest of the world. The canyon is three tiles wide: the
        tiles next to a mountain carry its unpassable edge pieces, so only
        the middle lane is walkable - a proper mountain pass."""
        g = self.surface
        self.flood_reachable(quiet=True)
        reach = self.reachable
        passable = {GRASS, SAND, SNOW, DIRT, COBBLE, SOIL, "rock soil"}
        seen, pockets = set(reach), []
        fences = self.wb.fences[7]
        for p, c in g.cells.items():
            if p in seen or c not in passable or p in self.reserved or self.near_mountain(p) or p in fences:
                continue
            comp, queue = [], [p]
            seen.add(p)
            while queue:
                x, y = queue.pop()
                comp.append((x, y))
                for dx, dy in DIRS4:
                    n = (x + dx, y + dy)
                    if n not in seen and g.get(*n) in passable and n not in self.reserved and \
                            not self.near_mountain(n) and n not in fences:
                        seen.add(n)
                        queue.append(n)
            if len(comp) >= min_size:
                pockets.append(comp)
        cut = 0
        for comp in pockets:
            # breadth-first through rock and land until the reachable world
            came = {p: None for p in comp}
            queue = deque(comp)
            goal = None
            while queue and goal is None:
                x, y = queue.popleft()
                for dx, dy in DIRS4:
                    n = (x + dx, y + dy)
                    if n in came or not (X_MIN + 3 <= n[0] <= X_MAX - 3 and Y_MIN + 3 <= n[1] <= Y_MAX - 3):
                        continue
                    # (fences and palisades are walls too: go round, not through)
                    if g.get(*n) not in passable and g.get(*n) != MOUNTAIN or n in self.reserved or \
                            n in self.wb.fences[7]:
                        continue
                    came[n] = (x, y)
                    if n in reach:
                        goal = n
                        break
                    queue.append(n)
            if goal is None:
                continue
            path = []
            p = goal
            while p is not None:
                path.append(p)
                p = came[p]
            for (x, y) in path:
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        c = (x + dx, y + dy)
                        if g.get(*c) == MOUNTAIN and c not in self.reserved:
                            g.set(c[0], c[1], "rock soil")
            cut += 1
        print("    valleys: %d walled-in pockets, %d mountain passes cut" % (len(pockets), cut))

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
            # road tiles a trail can actually step onto, nearest first
            candidates = sorted((r for r in self.roads if abs(r[0] - top[0]) + abs(r[1] - top[1]) < 90
                                 and self.road_cost(*r) is not None),
                                key=lambda r: abs(r[0] - top[0]) + abs(r[1] - top[1]))
            goals = candidates[:1] + candidates[8:9] + candidates[30:31]
        else:
            goals = [goal]
        path = None
        for goal in goals:
            path = astar(top, goal, self.road_cost, limit=40000)
            if path:
                break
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
                elif c in (GRASS, SNOW, "rock soil"):
                    self.surface.set(x, y, DIRT)
                elif c not in (DIRT, COBBLE, SAND):
                    continue
                self.roads.add((x, y))

    def area(self, name, center, z_levels, monsters, boss=None, chest=None, surface_monsters=None,
             entrance="hole", chambers=9, radius=26, pools=1, link_to=None, styles=None,
             cave_style=None):
        """A hunting area: surface spawns plus a cave network on each floor
        of z_levels, linked downwards. monsters[z] -> [(name, count)]."""
        rng = self.rng
        if cave_style is None:
            cave_style = AREA_STYLES.get(name)
        self.area_hints[name] = [m for m, _ in monsters.get(z_levels[0], [])][:3]
        info = {"name": name, "center": list(center), "floors": list(z_levels)}
        if surface_monsters:
            for mname, count in surface_monsters:
                self.spawn_near(mname, center, 7, count, spread=20)
        prev_link = None
        for depth, z in enumerate(z_levels):
            c = (center[0] + rng.randint(-6, 6), center[1] + rng.randint(-6, 6))
            style = (styles or {}).get(z)
            cs = cave_style.get(z) if isinstance(cave_style, dict) else cave_style
            if style and depth > 0:
                pts, ends = self.built_dungeon(z, c, prev_link, max(5, chambers - depth), style)
            else:
                pts, ends = self.cave_network(z, c, radius - depth * 3, max(4, chambers - depth * 2),
                                              pools=pools if depth == 0 or cs in ("fire", "dragon") else 0,
                                              style=cs)
            self.area_nodes.append({"name": name, "z": z, "pts": pts, "style": cs or "rookcave",
                                    "islet": bool(self.islet_at(*center)),
                                    "built": bool(style and depth > 0)})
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
                    self.spawn_marks.add((x, y))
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
        for (x, y), gid in list(wb.grounds[7].items()):
            if gid == 622:
                wb.set_ground(x, y, 7, rules.variant(WATER, x, y) or 4608)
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

    def build_plateaus(self, count=7):
        """Some mountains get a walkable top, as on Rookgaard: rock soil on
        z6 over the whole mountain, the rocky rim pieces kept, the tall peak
        pieces dropped, and a ramp cut into the south face (two for long
        ridges). The edge of the plateau is simply where its tiles end."""
        g, wb, rng = self.surface, self.wb, self.rng
        seen, comps = set(), []
        for p, c in g.cells.items():
            if c != MOUNTAIN or p in seen:
                continue
            comp, queue = [], [p]
            seen.add(p)
            while queue:
                x, y = queue.pop()
                comp.append((x, y))
                for dx, dy in DIRS4:
                    n = (x + dx, y + dy)
                    if n not in seen and g.get(*n) == MOUNTAIN:
                        seen.add(n)
                        queue.append(n)
            comps.append(comp)
        land = (GRASS, SAND, SNOW, DIRT, "rock soil")

        def ramp_sites(comp):
            cells = set(comp)
            sites = []
            for (x, y) in comp:
                if (x, y + 1) in cells or (x, y - 1) not in cells or (x, y - 2) not in cells:
                    continue
                if (x - 1, y) not in cells or (x + 1, y) not in cells:
                    continue
                front = [(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (1, 2)] + [(x, y + 3)]
                if all(g.get(*f) in land and f not in self.reserved and f not in wb.fences[7]
                       and (f[0], f[1]) not in wb.walls[7] for f in front) and (x, y + 2) in self.reachable:
                    sites.append((x, y))
            return sites

        candidates = [c for c in comps if 30 <= len(c) <= 900 and not self.islet_at(*c[0])
                      and min(dist(p, TOWN) for p in c[::5]) > 50]
        rng.shuffle(candidates)
        made = 0
        top_cls = "rock soil"
        for comp in candidates:
            if made >= count:
                break
            sites = ramp_sites(comp)
            if not sites:
                continue
            first = rng.choice(sites)
            chosen = [first]
            far = max(sites, key=lambda s: dist(s, first))
            if len(comp) > 160 and dist(far, first) > 20:
                chosen.append(far)
            for (x, y) in comp:
                rim = [i for i in wb.items[6].get((x, y), [])
                       if "Clip" in getattr(self.objects.get(int(str(i).split()[0])), "flags", ())]
                wb.items[6][(x, y)] = rim
                wb.set_ground(x, y, 6, self.rules.variant(top_cls, x, y) or gw.G_ROCK_SOIL)
            for (x, y) in chosen:
                self.ramp_links.append((x, y))
                self.reserved.update((x + dx, y + dy) for dx in (-1, 0, 1) for dy in (1, 2, 3))
            # something up there: a lookout fire, stones, and whoever lives on the heights
            # (never on or next to where a ramp lands)
            top = [p for p in comp if all((p[0] + dx, p[1] + dy) in set(comp) for dx, dy in DIRS8)
                   and all(dist(p, (rx, ry - 1)) > 2.5 for rx, ry in chosen)]
            if top:
                cx, cy = rng.choice(top)
                self.later_items.append((cx, cy, 6, 1998))
                for p in rng.sample(top, min(len(top), 6)):
                    if p != (cx, cy):
                        self.later_items.append((p[0], p[1], 6, rng.choice([1772, 1773, 1791, 3698])))
                biome = self.biome.get((cx, cy), GRASS)
                mname = {SNOW: "frost troll", SAND: "scorpion", SWAMP: "troll"}.get(biome, rng.choice(
                    ["stone golem", "troll", "wolf", "orc spearman"]))
                wb.add_spawn(self.race(mname), cx, cy, 6, radius=4, count=2, regen=rng.randint(120, 240))
                self.layout["landmarks"]["plateau %d" % (made + 1)] = [cx, cy, 6]
            made += 1
        print("    plateaus: %d mountains with a walkable top, %d ramps" % (made, len(self.ramp_links)))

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
        # caves: each style's own scenery (learned from its 7.7 dungeons),
        # stalagmites and stones elsewhere; blocking pieces only in quiet
        # corners, never in a passage
        cave_mix = rules.decor.get(CAVE)
        sets = [tuple(s) for s, _ in cave_mix["sets"]] if cave_mix else [(388,), (389,)]
        weights = [n for _, n in cave_mix["sets"]] if cave_mix else [1, 1]
        styled = {}
        for name, sr in self.style_rules.items():
            if sr["decor"]:
                styled[name] = ([tuple(s) for s, _ in sr["decor"]], [n for _, n in sr["decor"]],
                                min(0.12, sr["decor_rate"] * 1.6), sr["wall"], min(0.18, sr["wall_rate"] * 2.0))
        open_floor = lambda c: c not in (ROCK, WATER, LAVA, SWAMP, ICE, "built", None)
        walls_done = set()
        for z, grid in self.caves.items():
            for (x, y), cls in grid.cells.items():
                if not open_floor(cls) or (x, y) in wb.protected[z] or wb.items[z].get((x, y)) or \
                        (x, y) in wb.transitions[z]:
                    continue
                style = self.cave_style[z].get((x, y))
                if style == "city":
                    continue
                quiet = sum(1 for n in grid.neigh(x, y) if open_floor(n)) >= 7
                mix = styled.get(style)
                if mix:
                    s_sets, s_weights, rate, wall_rules, wall_rate = mix
                    # what hangs on or leans against the rock next to us
                    for dx, dy in DIRS4:
                        w = (x + dx, y + dy)
                        if w in walls_done or grid.cells.get(w, ROCK) != ROCK or wb.items[z].get(w):
                            continue
                        walls_done.add(w)
                        options = wall_rules.get(str(wb.get_ground(w[0], w[1], z)))
                        if options and rng.random() < wall_rate:
                            chosen = rng.choices([tuple(s) for s, _ in options], [n for _, n in options])[0]
                            for i in chosen:
                                wb.add_item(w[0], w[1], z, i)
                    if rng.random() >= rate:
                        continue
                    chosen = rng.choices(s_sets, s_weights)[0]
                else:
                    if not quiet or rng.random() >= 0.035:
                        continue
                    chosen = rng.choices(sets, weights)[0]
                if any(i in self.big_items for i in chosen):
                    continue
                blocks = any("Unpass" in self.objects[i].flags or "CollisionEvent" in self.objects[i].flags
                             for i in chosen if i in self.objects)
                if blocks and not quiet:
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
        # the elves live in green woods, not on the edge of the snow
        places["elves"] = self.land_point((32130, 32150), want=(GRASS,))
        self.places = places
        print("  [world2] rivers & roads ...")
        for start in ((31975, 32080), (31915, 32235)):
            self.carve_river(start, rng)
        for gate, target in (("north", "forest"), ("north", "frostpeak"), ("west", "graveyard"),
                             ("west", "west"), ("south", "rookhaven"), ("south", "oasis"),
                             ("south", "minotaurs"), ("east", "harbour"), ("east", "mire"),
                             ("north", "elves"), ("west", "orcs"), ("west", "corsair")):
            self.lay_road(self.gates[gate], places[target], width=2)
            self.gate_roads[gate].append(target)
        print("  [world2] buildings ...")
        self.build_town()
        self.build_landmarks()
        print("  [world2] underground ...")
        self.open_valleys()
        self.flood_reachable()
        self.build_sewers()
        self.build_areas()
        self.build_underground()
        self.fill_empty_land()
        # points of interest may have closed a gap: open any new pocket
        self.open_valleys()
        self.flood_reachable(quiet=True)
        print("  [world2] rendering ...")
        self.render_surface()
        self.build_plateaus()
        self.render_caves()
        self.place_transitions()
        self.scatter_decor()
        for x, y, z, item in self.later_items:
            self.wb.add_item(x, y, z, item, protect=True)
        self.clear_decor_pockets()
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
                self.later_items.append((t[0], t[1], 7, (1791, 1772, 1773)[k % 3]))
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
        self.layout.setdefault("landmarks", {}).update(landmarks)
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
                    # broken stone tiles lie on the terrain (they are not a
                    # ground of their own: alone they would show black)
                    self.later_items.append((x, y, 7, rng.choice([573, 574, 575, 576])))

    def build_islet_life(self):
        rng = self.rng
        (jx, jy), jr, _ = ISLETS[0]
        # dense jungle: jungle grass, palms and banana trees
        for y in range(jy - jr, jy + jr + 1):
            for x in range(jx - jr, jx + jr + 1):
                if self.surface.get(x, y) == GRASS and (x, y) not in self.reserved and rng.random() < 0.22:
                    self.later_items.append((x, y, 7, rng.choice([3696, 3696, 3639, 2547, 3640])))
                    self.reserved.add((x, y))

    # ------------------------------------------------------------ points of interest

    TREES = [3614, 3617, 3616, 3621, 3619, 3615, 3622, 3620, 3618, 3626]
    FLOWERS = [3654, 3657, 3656, 3654, 3699]
    STONES = [1772, 1773, 1774, 1775, 1776, 1777, 1791]
    CACTI = [3637, 3638, 3641, 3642, 3643, 3644, 3697]
    REEDS = [3688, 3689, 3690, 3693, 3685]

    def emptiness(self):
        """Chebyshev distance of every open land tile to the nearest thing
        of interest: a structure, road, fence, shore, mountain or POI."""
        land = (GRASS, SAND, SNOW)
        far = {}
        queue = deque()
        for p, cls in self.surface.cells.items():
            if cls not in land or (p in self.reserved and p not in self.spawn_marks) or \
                    p in self.roads or p in self.wb.fences[7]:
                far[p] = 0
                queue.append(p)
            else:
                far[p] = 10 ** 6
        self._relax(far, queue)
        return far

    def _relax(self, far, queue):
        while queue:
            x, y = queue.popleft()
            d = far[(x, y)] + 1
            for dx, dy in DIRS8:
                n = (x + dx, y + dy)
                if far.get(n, 0) > d:
                    far[n] = d
                    queue.append(n)

    def fill_empty_land(self, radius=7, max_pois=160):
        """Wide stretches of bare land get something to find: groves,
        ponds, boulders, camps, wells, knolls, graves and meadows on grass;
        cactus fields, ruins and bones in the desert; snowy groves and frozen
        ponds in the north. The emptiest spot is filled first until no open
        disc wider than about two screens is left - some open plain stays."""
        rng = self.rng
        far = self.emptiness()
        land = [d for d in far.values() if 0 < d < 10 ** 6]
        print("    emptiness before: widest open disc radius %d, %d tiles farther than %d" % (
            max(land), sum(1 for d in land if d > radius), radius))
        counts = defaultdict(int)
        landmarks = self.layout.setdefault("landmarks", {})
        for _ in range(max_pois):
            p, d = max(far.items(), key=lambda kv: kv[1] if kv[1] < 10 ** 6 else -1)
            if d <= radius:
                break
            biome = self.biome.get(p, GRASS)
            cls = self.surface.get(*p)
            if cls == SAND:
                kinds = ["cactus field", "sandstone ruin", "bone field", "oasis pond"]
            elif cls == SNOW:
                kinds = ["snowy grove", "frozen pond", "boulders", "frost camp"]
            elif biome == SWAMP:
                kinds = ["pond", "grove", "boulders", "witch hut"]
            else:
                kinds = ["grove", "pond", "boulders", "stone circle", "camp", "well", "knoll",
                         "graves", "meadow", "wolf den", "grove", "meadow"]
            kind = rng.choice(kinds)
            cells = self.place_poi(kind, p)
            if not cells:
                cells = {p}
            counts[kind] += 1
            landmarks["%s %d" % (kind, counts[kind])] = [p[0], p[1], 7]
            queue = deque()
            for c in cells:
                self.reserved.add(c)
                if far.get(c, 0) != 0:
                    far[c] = 0
                    queue.append(c)
            self._relax(far, queue)
        land = [d for d in far.values() if 0 < d < 10 ** 6]
        print("    points of interest: %s; widest open disc now radius %d" % (
            ", ".join("%d %s" % (n, k) for k, n in sorted(counts.items())), max(land) if land else 0))

    def place_poi(self, kind, p):
        """Lay out one point of interest around p; returns the tiles it
        took. Items go in after rendering (later_items)."""
        rng, later = self.rng, self.later_items
        x0, y0 = p
        took = set()

        def free(c):
            return self.surface.get(*c) in (GRASS, SAND, SNOW) and c not in self.reserved and \
                c not in self.roads and c not in took

        def put(c, item):
            if free(c):
                later.append((c[0], c[1], 7, item))
                took.add(c)
                return True
            return False

        def ring(r):
            return [(x0 + dx, y0 + dy) for dy in range(-r, r + 1) for dx in range(-r, r + 1)
                    if dist((x0 + dx, y0 + dy), p) <= r + 0.3]

        def spawn(name, count, r=4):
            self.wb.add_spawn(self.race(name), x0, y0, 7, radius=r, count=count, regen=rng.randint(90, 200))

        if kind in ("grove", "snowy grove"):
            trees = [3609, 3609, 3608, 3682] if kind == "snowy grove" else self.TREES
            for c in ring(4):
                if rng.random() < 0.38 and all(free(n) for n in ((c[0] - 1, c[1]), (c[0], c[1] - 1))):
                    put(c, rng.choice(trees))
                elif rng.random() < 0.12:
                    put(c, rng.choice([3681, 3699] if kind == "grove" else [3682]))
        elif kind in ("pond", "frozen pond", "oasis pond"):
            water = ICE if kind == "frozen pond" else WATER
            r = rng.randint(2, 3)
            for c in ring(r + 1):
                if not free(c):
                    continue
                if dist(c, p) <= r - 0.2 + self.noise.value(c[0] / 2.0, c[1] / 2.0):
                    self.surface.set(c[0], c[1], water)
                    took.add(c)
            for c in ring(r + 2):
                if free(c) and any(self.surface.get(c[0] + dx, c[1] + dy) == water for dx, dy in DIRS4):
                    if kind == "oasis pond" and rng.random() < 0.3:
                        put(c, rng.choice([3639, 3640, 2547]))
                    elif kind == "pond" and rng.random() < 0.3:
                        put(c, rng.choice(self.REEDS))
        elif kind == "boulders":
            for c in ring(3):
                if rng.random() < 0.3:
                    put(c, rng.choice(self.STONES))
            put((x0 + 1, y0 + 1), 3623)
        elif kind == "stone circle":
            for k in range(8):
                ang = k * math.pi / 4
                put((int(round(x0 + math.cos(ang) * 3)), int(round(y0 + math.sin(ang) * 3))), (1791, 1772, 1773)[k % 3])
            put(p, 2031)
        elif kind in ("camp", "frost camp"):
            put(p, 1998)
            for dx, dy in ((-2, 0), (2, 0), (0, -2), (0, 2)):
                put((x0 + dx, y0 + dy), rng.choice(self.STONES))
            put((x0 + 2, y0 + 2), 2563)
            if kind == "camp":
                spawn(rng.choice(["bandit", "smuggler", "wild warrior", "hunter"]), 3)
            else:
                spawn("frost troll", 3)
        elif kind == "well":
            put(p, 1931)
            put((x0 + 2, y0), 2524)
            for c in ring(3):
                if rng.random() < 0.15:
                    put(c, rng.choice(self.FLOWERS))
        elif kind == "knoll":
            # a little rocky hill, rendered with the learned mountain edges;
            # it keeps its distance from ridges so it never seals a gap
            if any(self.surface.get(x0 + dx, y0 + dy) == MOUNTAIN for dx in range(-8, 9) for dy in range(-8, 9)):
                return self.place_poi("boulders", p)
            for c in ring(5):
                if free(c) and dist(c, p) <= 2.2 + self.noise.value(c[0] / 2.5 + 9, c[1] / 2.5) * 2.2:
                    self.surface.set(c[0], c[1], MOUNTAIN)
                    took.add(c)
            for c in ring(7):
                if free(c) and not self.near_mountain(c) and rng.random() < 0.08:
                    put(c, rng.choice(self.STONES))
        elif kind == "graves":
            for k in range(rng.randint(3, 5)):
                put((x0 - 2 + 2 * (k % 3), y0 - 1 + 2 * (k // 3)), 1988 if k % 2 else 1989)
            put((x0 + 3, y0 - 2), 3623)
        elif kind == "meadow":
            for c in ring(4):
                if rng.random() < 0.28:
                    put(c, rng.choice(self.FLOWERS))
        elif kind == "wolf den":
            for c in ring(2):
                if c != p and rng.random() < 0.35:
                    put(c, rng.choice(self.STONES + [2563]))
            spawn(rng.choice(["wolf", "wolf", "bear", "war wolf"]), 3)
        elif kind == "witch hut":
            lot = self.hut(p, 5, 4, gw.W_FRAME, gw.G_WOOD, "tiled", search=6)
            if lot:
                took.update((x, y) for y in range(lot[1] - 1, lot[3] + 2) for x in range(lot[0] - 1, lot[2] + 2))
                spawn("witch", 2)
        elif kind == "cactus field":
            for c in ring(4):
                if rng.random() < 0.22:
                    put(c, rng.choice(self.CACTI))
            spawn(rng.choice(["scorpion", "cobra", "hyena"]), 2)
        elif kind == "sandstone ruin":
            for c in ring(3):
                if rng.random() < 0.25:
                    put(c, rng.choice([2188, 2190, 1796, 1796, 2563]))
        elif kind == "bone field":
            for c in ring(3):
                if rng.random() < 0.2:
                    put(c, rng.choice([2563, 3698, 1772]))
            spawn(rng.choice(["scorpion", "larva"]), 3)
        return took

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
                self.spawn_marks.add((x, y))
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

    # ------------------------------------------------------------ the deep

    def tunnel_cost(self, z):
        grid = self.caves[z]
        walls, protected = self.wb.walls[z], self.wb.protected[z]
        halo = set()
        if z == 8:
            for (x, y) in getattr(self, "sewer_tiles", ()):
                for dy in range(-3, 4):
                    for dx in range(-3, 4):
                        halo.add((x + dx, y + dy))

        def cost(x, y):
            if not (X_MIN + 4 <= x <= X_MAX - 4 and Y_MIN + 4 <= y <= Y_MAX - 4):
                return None
            c = grid.cells.get((x, y), ROCK)
            if c == "built" or (x, y) in walls or (x, y) in halo or (c == ROCK and (x, y) in protected):
                return None
            if c in (WATER, LAVA, SWAMP, ICE):
                return 6.0
            if c != ROCK:
                return 0.5                        # reuse passages that exist
            return 1.0 + self.noise.value(x / 7.0 + z * 13, y / 7.0 + z * 5) * 2.5
        return cost

    def dig(self, z, cells, cost):
        grid = self.caves[z]
        for p in cells:
            if grid.cells.get(p, ROCK) == ROCK and cost(*p) is not None:
                grid.set(p[0], p[1], CAVE)

    def blob_cells(self, cx, cy, r):
        out = []
        for y in range(cy - r - 1, cy + r + 2):
            for x in range(cx - r - 1, cx + r + 2):
                if dist((x, y), (cx, cy)) <= r + (self.noise.value(x / 2.3 + cx, y / 2.3 + cy) - 0.5) * r * 0.9:
                    out.append((x, y))
        return out

    def tunnel_net(self, z, nodes, max_len, extra=2, style="rookcave", spawns=()):
        """Join the cave networks on floor z with long winding tunnels: a
        spanning tree over the nodes (shortest gaps first) plus a few loops.
        Nodes farther apart than max_len stay on their own - not every
        place is connected. nodes: [(name, [points])]."""
        rng = self.rng
        grid = self.caves[z]
        pairs = []
        for i in range(len(nodes)):
            for j in range(i + 1, len(nodes)):
                p, q = min(((p, q) for p in nodes[i][1] for q in nodes[j][1]), key=lambda pq: dist(*pq))
                pairs.append((dist(p, q), i, j, p, q))
        pairs.sort()
        parent = list(range(len(nodes)))

        def find(i):
            while parent[i] != i:
                parent[i] = parent[parent[i]]
                i = parent[i]
            return i
        chosen, spare = [], []
        for d, i, j, p, q in pairs:
            if d > max_len:
                continue
            if find(i) != find(j):
                parent[find(i)] = find(j)
                chosen.append((i, j, p, q))
            else:
                spare.append((i, j, p, q))
        chosen += spare[:extra]
        cost = self.tunnel_cost(z)
        for i, j, p, q in chosen:
            path = astar(p, q, cost, limit=200000)
            if not path:
                print("    z%d tunnel %s -> %s: no route" % (z, nodes[i][0], nodes[j][0]))
                continue
            before = set(pp for pp, c in grid.cells.items() if c != ROCK)
            since, gap = 0, rng.randint(16, 28)
            for k, (x, y) in enumerate(path):
                cells = [(x, y)]
                if rng.random() < 0.22:
                    ox, oy = rng.choice(DIRS4)
                    cells.append((x + ox, y + oy))
                self.dig(z, cells, cost)
                since += 1
                if since >= gap and 6 < k < len(path) - 6:
                    since, gap = 0, rng.randint(16, 28)
                    # a cavern on the way, sometimes with a side pocket
                    self.dig(z, self.blob_cells(x, y, rng.randint(1, 3)), cost)
                    if spawns and rng.random() < 0.55:
                        mname, count = rng.choice(spawns)
                        self.wb.add_spawn(self.race(mname), x, y, z, radius=3, count=count,
                                          regen=rng.randint(90, 240))
                    if rng.random() < 0.35:
                        ang = rng.uniform(0, 2 * math.pi)
                        e = (int(x + math.cos(ang) * rng.randint(5, 9)), int(y + math.sin(ang) * rng.randint(5, 9)))
                        side = astar((x, y), e, cost, limit=4000)
                        if side:
                            self.dig(z, side, cost)
                            self.dig(z, self.blob_cells(e[0], e[1], 1), cost)
            self.apply_style(z, [pp for pp, c in grid.cells.items() if c != ROCK and pp not in before], style)
            self.layout.setdefault("tunnels", []).append(
                {"z": z, "from": nodes[i][0], "to": nodes[j][0], "length": len(path)})
            print("    z%d tunnel %s -> %s: %d tiles" % (z, nodes[i][0], nodes[j][0], len(path)))

    def descend(self, upper, z_bot, kind="hole", pocket=4):
        """A way from (upper, z_bot - 1) down into a small cave on z_bot;
        returns the cave's points for the tunnel nets."""
        grid_top, grid = self.caves[z_bot - 1], self.caves[z_bot]
        x, y = upper
        for p in ((x, y), (x, y + 1)):
            if grid_top.cells.get(p, ROCK) == ROCK:
                grid_top.set(p[0], p[1], CAVE)
        for p in self.blob_cells(x + 1, y + 2, 2) + [(x, y), (x, y + 1)]:
            if grid.cells.get(p, ROCK) == ROCK:
                grid.set(p[0], p[1], CAVE)
        if kind == "ladder":
            self.ladder_links.append((x, y, z_bot))
        else:
            self.cave_links.append(((x, y), (x + 1, y + 2), z_bot))
        return [(x + 1, y + 2)]

    def build_deepforge(self):
        """Deepforge: a dwarven city in a great cavern on z11, crossed by a
        lava channel, reached by the Great Stair from a gatehouse in the
        wilds and by the deep roads; below it the Abyss goes down to z14."""
        wb, rng = self.wb, self.rng
        z, (cx, cy) = CITY_Z, CITY
        grid = self.caves[z]
        cavern = []
        for y in range(cy - 22, cy + 23):
            for x in range(cx - 32, cx + 33):
                rx = 27 + (self.noise.value(x / 6.0 + 50, y / 6.0) - 0.5) * 6
                ry = 17 + (self.noise.value(x / 6.0, y / 6.0 + 50) - 0.5) * 4
                if ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1.0:
                    cavern.append((x, y))
        cav = set(cavern)
        for (x, y) in cavern:
            rim = any((x + dx, y + dy) not in cav for dx in range(-2, 3) for dy in range(-2, 3))
            if rim:
                # a natural rock rim: the edges CipSoft draws best, torches
                # and debris on the walls from the mines style
                grid.cells[(x, y)] = CAVE
                self.cave_style[z][(x, y)] = "mines"
            else:
                grid.cells[(x, y)] = "a stone tile" if self.noise.value(x / 5.0 + 70, y / 5.0) < 0.6 else "stone floor"
                self.cave_style[z][(x, y)] = "city"
        # a lava channel runs north-south through the west of the cavern,
        # crossed by two stone causeways
        lava_x = cx - 7
        for y in range(cy - 22, cy + 23):
            off = int(round(math.sin(y / 4.0) * 1.5))
            for x in (lava_x + off, lava_x + off + 1):
                if (x, y) in cav and not (cy - 5 <= y <= cy - 3 or cy + 6 <= y <= cy + 7):
                    grid.cells[(x, y)] = LAVA
        # buildings: (role, lot)
        lots = [("forge", (cx + 1, cy - 13, cx + 9, cy - 7, "S")),
                ("supplies", (cx + 11, cy - 12, cx + 17, cy - 7, "S")),
                ("hall", (cx + 1, cy + 6, cx + 10, cy + 12, "N")),
                ("house", (cx + 12, cy + 6, cx + 18, cy + 11, "N")),
                ("house", (cx - 19, cy - 10, cx - 13, cy - 5, "S")),
                ("shrine", (cx - 19, cy + 4, cx - 13, cy + 9, "N"))]
        house_id = 3001
        for role, lot in lots:
            x1, y1, x2, y2, side = lot
            for yy in range(y1 - 1, y2 + 2):
                for xx in range(x1 - 1, x2 + 2):
                    inner = x1 <= xx <= x2 and y1 <= yy <= y2
                    grid.cells[(xx, yy)] = "built" if inner else "a stone tile"
                    self.cave_style[z][(xx, yy)] = "city"
            door = self.door_pos(lot)
            wb.build_room(x1, y1, x2, y2, z, wall_base=gw.W_STONE, floor_id=gw.G_STONE_FLOOR,
                          doors=[(door[0], door[1], 1633 if side in "NS" else 1630)], windows=False, roof=None)
            for yy in range(y1, y2 + 1):
                for xx in range(x1, x2 + 1):
                    wb.protected[z].add((xx, yy))
            out = self.outside_of(lot, door)
            grid.cells[out] = "a stone tile"
            inside = self.inside(lot)
            if role == "forge":
                self.furnish(lot, "smith", z)
                for k in range(3):
                    wb.add_item(x1 + 1 + 2 * k, y2 - 1 if side == "N" else y1 + 1, z, 3458, protect=True)
                wb.add_item(x2 - 1, y1 + 1, z, 2115, protect=True)
                self.layout["npcs"]["durin"] = [inside[0], inside[1], z]
            elif role == "supplies":
                self.furnish(lot, "tools", z)
                self.layout["npcs"]["helga"] = [inside[0], inside[1], z]
            elif role == "hall":
                self.furnish(lot, "archive", z)
                self.layout["npcs"]["magnus"] = [inside[0], inside[1], z]
            elif role == "shrine":
                mx = (x1 + x2) // 2
                wb.add_item(mx, y2 - 1, z, 3515, protect=True)
                wb.add_item(mx - 1, y2 - 1, z, 3516, protect=True)
                for yy in (y1 + 1, y2 - 1):
                    wb.add_item(x1 + 1, yy, z, 2115, protect=True)
            else:
                self.furnish(lot, "home", z)
                self.layout["houses"].append({
                    "id": house_id, "name": "Deepforge Hall %d" % (house_id - 3000),
                    "door": [door[0], door[1], z], "exit": [out[0], out[1], z],
                    "rect": [x1, y1, x2, y2, z], "rent": 900})
                house_id += 1
            wb.items[z].pop(tuple(inside), None)
        # the plaza: a monument, coal basins and street lamps
        px, py = cx + 9, cy
        paved = ("a stone tile", "stone floor")
        later = self.later_items
        later.append((px, py - 1, z, 2028))
        for dx, dy in ((-4, -3), (4, -3), (-4, 3), (4, 3)):
            later.append((px + dx, py + dy, z, 2115))
        for x in range(cx - 2, cx + 22, 6):
            for y in (cy - 5, cy + 4):
                if grid.cells.get((x, y)) in paved:
                    later.append((x, y, z, 2109))
        # stone pillars carry the cavern roof along the avenue west of the lava
        for x in range(cx - 24, cx - 9, 4):
            for y in (cy - 2, cy + 2):
                if grid.cells.get((x, y)) in paved:
                    later.append((x, y, z, 2152))
        # a hero of old watches the west causeway, mushrooms grow by the rim
        later.append((cx - 11, cy - 7, z, 2027))
        garden = [(x, y) for (x, y) in cavern if grid.cells.get((x, y)) == CAVE and y > cy + 8 and x < cx - 4]
        for (x, y) in garden[::3]:
            later.append((x, y, z, 3918 if (x + y) % 2 else 3919))
        self.layout["places"]["deepforge"] = [px, py + 1, z]
        self.layout["spawn_areas"].append({"name": "Deepforge", "center": [cx, cy], "floors": [z]})

        def edge(dx, dy):
            best = max((p for p in cavern if grid.cells.get(p) in ("a stone tile", "stone floor")),
                       key=lambda p: (p[0] - cx) * dx + (p[1] - cy) * dy * 1.5)
            return best
        gates = [edge(-1, 0), edge(0, -1), edge(1, 0), edge(0, 1)]

        # the Great Stair: a gatehouse in the wilds, a stairwell down to z11
        lot = self.hut((cx - 34, cy - 4), 6, 5, gw.W_STONE, gw.G_STONE_FLOOR, "flat", search=24)
        stair_nodes = []
        if lot:
            x1, y1, x2, y2, side = lot
            s = (x1 + 2, y1 + 2)
            out = self.outside_of(lot, self.door_pos(lot))
            self.connect_trail(out)
            self.layout["landmarks"]["deepforge gatehouse"] = [s[0], s[1], 7]
            self.layout["transitions"].append({"kind": "stairs", "area": "Deepforge", "pos": [s[0], s[1], 7]})
            self.stair_links.append((s[0], s[1], 7))
            for zz in (8, 9, 10):
                nxt = (s[0] + 3, s[1] + (1 if zz % 2 else -1))
                g = self.caves[zz]
                for p in self.blob_cells((s[0] + nxt[0]) // 2, (s[1] + nxt[1]) // 2, 2) + \
                        [(s[0], s[1] + d) for d in (-1, 0, 1)] + [(nxt[0], nxt[1] + d) for d in (-1, 0, 1)]:
                    if g.cells.get(p, ROCK) == ROCK:
                        g.set(p[0], p[1], CAVE)
                        self.cave_style[zz][p] = "mines"
                self.stair_links.append((nxt[0], nxt[1], zz))
                s = nxt
            for p in [(s[0], s[1] + d) for d in (-1, 0, 1)] + self.blob_cells(s[0], s[1] + 2, 2):
                if grid.cells.get(p, ROCK) == ROCK:
                    grid.set(p[0], p[1], CAVE)
                    self.cave_style[z][p] = "mines"
            stair_nodes = [("Great Stair", [(s[0], s[1] + 2)])]
        else:
            print("    deepforge: no room for the gatehouse")

        # the Abyss: three floors of fire and demons under the city
        prev = edge(-0.3, 1)
        for depth, (zz, mons, style) in enumerate((
                (12, [("dragon lord", 3), ("fire devil", 4), ("behemoth", 2)], "fire"),
                (13, [("behemoth", 3), ("demon", 2), ("fire elemental", 4)], "dragon"),
                (14, [("demon", 3), ("behemoth", 2)], "fire"))):
            c = (cx - 6 + rng.randint(-6, 6), cy + 14 + depth * 4)
            pts, ends = self.cave_network(zz, c, 18 - depth * 2, 7 - depth, pools=2, style=style)
            entry = pts[0]
            self.cave_links.append((prev, entry, zz))
            for mname, count in mons:
                for _ in range(max(1, count // 2)):
                    p = rng.choice(pts)
                    self.wb.add_spawn(self.race(mname), p[0], p[1], zz, radius=3, count=min(3, count),
                                      regen=rng.randint(120, 300))
            self.area_nodes.append({"name": "The Abyss", "z": zz, "pts": pts, "style": style,
                                    "islet": False, "built": False})
            prev = pts[-1]
            if zz == 14:
                far = max(pts, key=lambda p: dist(p, entry))
                self.carve_blob(self.caves[zz], far[0], far[1], 4)
                self.wb.add_spawn(self.race("azgoroth the abyssal"), far[0], far[1], zz, radius=2,
                                  count=1, regen=2400)
                self.layout["bosses"].append({"name": "azgoroth the abyssal", "pos": [far[0], far[1], zz]})
                if ends:
                    spot = self.alcove(self.caves[zz], ends[0])
                    self.chests.append((spot, zz, 140, "3360, 3043 Amount=10"))
        self.layout["spawn_areas"].append({"name": "The Abyss", "center": [cx - 6, cy + 18], "floors": [12, 13, 14]})
        return [("Deepforge", gates)] + stair_nodes

    def build_underground(self):
        """Tunnel nets: winding passages join neighbouring hunting areas on
        z8; deeper down, the deep roads tie Deepforge to the dragon pits, the
        orc and dwarf tunnels (by new shafts from their lowest floors) and,
        on z12, the Abyss to the catacombs."""
        print("  [world2] underground city and tunnel nets ...")
        deep = self.build_deepforge()
        nodes8 = [(n["name"], n["pts"]) for n in self.area_nodes
                  if n["z"] == 8 and not n["islet"] and not n["built"]]
        self.tunnel_net(8, nodes8, max_len=70, extra=3, style="rookcave",
                        spawns=[("rotworm", 2), ("cave rat", 3), ("bug", 2), ("spider", 2), ("poison spider", 1)])
        by_name = {(n["name"], n["z"]): n for n in self.area_nodes}
        nodes11 = list(deep)
        for name, kind in (("Orc fortress tunnels", "hole"), ("Dwarven border mines", "ladder")):
            n = by_name.get((name, 10))
            if n:
                nodes11.append((name, self.descend(n["pts"][-1], 11, kind)))
        n = by_name.get(("Dragon crag pits", 11))
        if n:
            nodes11.append(("Dragon crag pits", n["pts"]))
        self.tunnel_net(11, nodes11, max_len=130, extra=1, style="mines",
                        spawns=[("dwarf guard", 2), ("stone golem", 2), ("giant spider", 1), ("dwarf geomancer", 1)])
        nodes12 = [(n["name"], n["pts"]) for n in self.area_nodes
                   if n["z"] == 12 and n["name"] in ("The Abyss", "Espgard catacombs")]
        self.tunnel_net(12, nodes12, max_len=170, extra=0, style="dragon",
                        spawns=[("behemoth", 1), ("dragon lord", 1), ("demon skeleton", 2)])

    PLACE_NAMES = {
        "forest": "the Whispering Woods", "frostpeak": "Frostpeak", "graveyard": "the Ghostlands",
        "west": "the Western Outpost", "rookhaven": "Rookhaven", "oasis": "the Sunscorch Oasis",
        "minotaurs": "Mintwallin", "harbour": "the Harbour", "mire": "the Green Mire",
        "elves": "the Elven Glade", "orcs": "the Orc Camp", "corsair": "Corsair Cove",
    }

    def sign_near(self, p, text, reach=3):
        """A sign on free land beside p, never on a road or in a doorway."""
        wb = self.wb
        for r in range(2, reach + 1):
            for dx, dy in ((r, 0), (-r, 0), (r, -1), (-r, -1), (0, -r), (r, 1), (-r, 1), (0, r)):
                c = (p[0] + dx, p[1] + dy)
                if self.surface.get(*c) in (GRASS, SAND, SNOW, "rock soil") and c not in self.roads and \
                        c not in self.reserved and c not in self.bridges and not wb.items[7].get(c) and \
                        not self.near_mountain(c) and c not in wb.fences[7]:
                    wb.add_sign(c[0], c[1], 7, text)
                    self.reserved.add(c)
                    return c
        return None

    def place_signs(self):
        signs = 0
        for (x, y), z, kind, name, top in self.cave_entrances:
            hint = self.area_hints.get(name)
            text = name + "." + (" Beware: %s." % ", ".join(hint) if hint else "")
            signs += self.sign_near(top, text) is not None
        for gate, targets in self.gate_roads.items():
            names = [self.PLACE_NAMES.get(t, t) for t in targets]
            text = "%s gate. This way to %s." % (gate.capitalize(), ", ".join(names))
            signs += self.sign_near(self.gates[gate], text) is not None
        gate_house = self.layout.get("landmarks", {}).get("deepforge gatehouse")
        if gate_house:
            signs += self.sign_near(tuple(gate_house[:2]), "The Great Stair. Deepforge lies four floors below.",
                                    reach=5) is not None
        print("    signs: %d" % signs)

    def place_transitions(self):
        wb = self.wb
        self.place_signs()
        for (x, y) in self.ramp_links:
            # the event ramp on the mountain's edge tile, the visual ramp in
            # front of it, the way down (451) on the plateau above
            wb.set_ground(x, y, 7, self.rules.variant("rock soil", x, y) or gw.G_ROCK_SOIL)
            wb.link_mountain_ramp(x, y + 1, 7, "N", grassy_top=False)
            self.layout["transitions"].append({"kind": "ramp", "pos": [x, y, 7], "below": [x, y - 1, 6]})
        for (x, y, z) in self.stair_links:
            wb.link_stairs(x, y, z, top_floor=gw.G_STONE_FLOOR, bot_floor=gw.G_STONE_FLOOR)
            self.layout["transitions"].append({"kind": "stairs", "pos": [x, y, z], "below": [x, y, z + 1]})
        for (x, y, z) in self.ladder_links:
            wb.link_ladder_up(x, y, z)
            self.layout["transitions"].append({"kind": "ladder", "pos": [x, y, z - 1], "below": [x, y, z]})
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

    def walkable(self, x, y, z):
        wb = self.wb
        ground = wb.get_ground(x, y, z)
        if not ground or (x, y) in wb.walls[z]:
            return False
        for i in [ground] + [int(str(t).split()[0]) for t in wb.items[z].get((x, y), [])]:
            o = self.objects.get(i)
            if o and ("Unpass" in o.flags or "CollisionEvent" in o.flags):
                return False
        return True

    def clear_decor_pockets(self, min_size=6):
        """Scattered trees and stones can wall in a patch of open ground.
        Flood the surface tile by tile as a player walks and cut a trail
        through the scenery (never through structures, walls, water or rock)
        from every sealed pocket to the rest of the world."""
        wb = self.wb
        z = 7
        starts = [TEMPLE_SPAWN] + [tuple(p[:2]) for p in self.layout["places"].values() if p[2] == 7]
        tiles = set(wb.grounds[z])

        def blocking(c):
            return [t for t in wb.items[z].get(c, []) if self.objects.get(int(str(t).split()[0])) and
                    ("Unpass" in self.objects[int(str(t).split()[0])].flags)]

        def clearable(c):
            # open terrain under scenery the scatter pass put there
            return c in tiles and c not in wb.protected[z] and c not in wb.walls[z] and \
                self.surface.get(*c) in (GRASS, SAND, SNOW, DIRT, "rock soil", SOIL) and \
                not self.near_mountain(c) and self.walkable_ground(c)

        reach = set(s for s in starts if self.walkable(s[0], s[1], z))
        queue = deque(reach)
        while queue:
            x, y = queue.popleft()
            for dx, dy in DIRS8:
                n = (x + dx, y + dy)
                if n not in reach and self.walkable(n[0], n[1], z):
                    reach.add(n)
                    queue.append(n)
        seen = set(reach)
        cut = 0
        for p in list(tiles):
            if p in seen or not self.walkable(p[0], p[1], z):
                continue
            comp, queue = [p], deque([p])
            seen.add(p)
            while queue:
                x, y = queue.popleft()
                for dx, dy in DIRS8:
                    n = (x + dx, y + dy)
                    if n not in seen and self.walkable(n[0], n[1], z):
                        seen.add(n)
                        comp.append(n)
                        queue.append(n)
            if len(comp) < min_size:
                continue
            came = {c: None for c in comp}
            queue = deque(comp)
            goal = None
            while queue and goal is None:
                c = queue.popleft()
                for dx, dy in DIRS4:
                    n = (c[0] + dx, c[1] + dy)
                    if n in came or not (n in reach or self.walkable(n[0], n[1], z) or clearable(n)):
                        continue
                    came[n] = c
                    if n in reach:
                        goal = n
                        break
                    queue.append(n)
            if goal is None:
                continue
            c = goal
            while c is not None:
                for t in blocking(c):
                    if c not in wb.protected[z]:
                        wb.items[z][c].remove(t)
                c = came[c]
            cut += 1
            reach.update(comp)
        print("    trails cut through scenery into sealed pockets: %d" % cut)

    def walkable_ground(self, c):
        o = self.objects.get(self.wb.get_ground(c[0], c[1], 7))
        return o is not None and "Unpass" not in o.flags

    def settle_spawn_homes(self):
        """A spawn home whose centre ended up under scenery or a wall moves
        to the nearest walkable tile."""
        moved = 0
        for k, (race, x, y, z, radius, count, regen) in enumerate(self.wb.spawns):
            if self.walkable(x, y, z):
                continue
            # on the surface preferably where people can walk to (no pocket in
            # the rock); failing that any walkable tile, so the home spawns at all
            for need_reach in ((True, False) if z == 7 else (False,)):
                spot = None
                for r in range(1, 9):
                    ring = [(x + dx, y + dy) for dy in range(-r, r + 1) for dx in range(-r, r + 1)
                            if max(abs(dx), abs(dy)) == r]
                    spot = next((p for p in ring if self.walkable(p[0], p[1], z)
                                 and (not need_reach or p in self.reachable)), None)
                    if spot:
                        break
                if spot:
                    self.wb.spawns[k] = (race, spot[0], spot[1], z, radius, count, regen)
                    moved += 1
                    break
        print("    spawn homes moved off blocked tiles: %d" % moved)

    def write(self):
        self.settle_spawn_homes()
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
