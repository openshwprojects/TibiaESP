#!/usr/bin/env python3
"""Procedural + Hand-Crafted World & Dungeon Generator for Espgard.

Generates:
  - 16x16 surface sectors (512x512 tiles = 262,144 surface sqm, Z=7)
  - 3D Building Roofs, Second Floors, Watchtowers, Pyramids & Mountain Plateaus (Z=6, 5)
  - 5-layer deep underground dungeon network (Z=8..12) beneath Espgard City
    and beneath all four cardinal regions
  - 60 distinct hunting grounds with authentic Tibia 7.70 / RealOTS terrain:
      * Exact 12-tile Grass-to-Water Shorelines (4633..4644)
      * Exact 12-tile Sandy Beach Shorelines (4621..4632)
      * Exact 12-tile Swamp Ponds & Borders (4680..4695 + 4702..4713)
      * Exact 12-tile Grass Borders (4531..4542) & Dirt-to-Cobble Borders (4656..4667)
      * Exact 3D Mountain Outcrops (1099 + 1081/1082/1085 + 4394..4410 + 4457..4468 + Z=6 1127)
      * Authentic CipSoft Gabled Tiled Roofs (1157..1166) & Flat Eave Roofs (1152..1155, 5048..5054)
      * Authentic CipSoft Royal Galleon Ship Hull & Deck (4882..4969)
      * Proper Isometric Wall-to-Floor Alignment (interior floors only inside (x1+1..x2, y1+1..y2))
  - data/espgard/dat/monster.db with 1,450+ monster spawn homes
"""

import math
import random
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ESPGARD_DIR = ROOT / "data" / "espgard"
MAP_DIR = ESPGARD_DIR / "map"
DAT_DIR = ESPGARD_DIR / "dat"

# World sector bounds: sx = 995..1010 (16), sy = 998..1013 (16)
# X = 31840..32351 (512), Y = 31936..32447 (512)
SX_MIN, SX_MAX = 995, 1010
SY_MIN, SY_MAX = 998, 1013
X_MIN, X_MAX = SX_MIN * 32, (SX_MAX + 1) * 32 - 1
Y_MIN, Y_MAX = SY_MIN * 32, (SY_MAX + 1) * 32 - 1

# Ground IDs (Tibia 7.70)
G_EARTH = 101
G_DIRT = 103
G_SAND = 231
G_CAVE_DIRT = 351
G_CAVE_MUD = 354
G_WOOD = 408
G_MARBLE_WHITE = 409
G_MARBLE_BLACK = 410
G_SANDSTONE = 415
G_STONE_FLOOR = 429
G_POLISHED_STONE = 436
G_WATER_DEEP = 4599       # Always use authentic 4597..4602 surface water
G_LAVA = 727              # Authentic 727..730 molten lava ground
G_SWAMP = 4680            # Authentic 4680..4695 swamp ground
G_SNOW = 799
G_ICE = 800
G_COBBLE = 870
G_PLAZA = 923
G_SOIL = 952
G_JUNGLE = 1019
G_MOUNTAIN = 1099
G_MOUNTAIN_TOP = 1127
G_ROOF = 1152
G_BRIDGE_WOOD = 1771
G_ROCK_SOIL = 4394
G_GRASS_BASE = 4515
G_WATER_SHALLOW = 4597

# Wall base IDs (N=1, E=2, S=4, W=8 neighbor mask)
W_BRICK = 1270
W_FRAME = 1281
W_STONE = 1294
W_SANDSTONE = 1305
W_BAMBOO = 1512

# Wall offset table by 4-bit neighbor mask (N=1, E=2, S=4, W=8):
# +0: N/S vertical, +1: E/W horizontal, +2: NW corner (E+S), +3: NE corner (S+W),
# +4: SE corner (N+W), +5: SW corner (N+E), +6: T-West (N+S+W), +7: T-East (N+E+S),
# +8: T-North (N+E+W), +9: T-South (E+S+W), +10: Cross (N+E+S+W)
WALL_MASK_OFFSET = {
    0: 0,
    1: 0, 4: 0, 5: 0,          # Vertical (N, S, N+S)
    2: 1, 8: 1, 10: 1,         # Horizontal (E, W, E+W)
    6: 2,                      # E+S -> NW corner
    12: 3,                     # S+W -> NE corner
    9: 4,                      # N+W -> SE corner
    3: 5,                      # N+E -> SW corner
    13: 6,                     # N+S+W -> T-West
    7: 7,                      # N+E+S -> T-East
    11: 8,                     # N+E+W -> T-North
    14: 9,                     # E+S+W -> T-South
    15: 10,                    # N+E+S+W -> Cross
}

# Authentic Tibia 7.70 window IDs per wall family: (horizontal_window_id, vertical_window_id)
WALL_WINDOWS = {
    W_FRAME: (1734, 1735),
    W_BRICK: (1736, 1737),
    W_STONE: (1738, 1739),
    W_SANDSTONE: (1744, 1745),
    W_BAMBOO: (1740, 1741),
}


def southern_river_y(x: int) -> int:
    """Return the exact center Y coordinate of the Southern Winding River at column x."""
    return 32258 + int(round(5.0 * math.sin((x - 32097) / 36.0)))


def cave_dirt_var(x: int, y: int) -> int:
    """Return an authentic non-striped cave dirt ground ID (351..355) using a 2D spatial hash."""
    h = ((x * 73856093) ^ (y * 19349663) ^ ((x + y) * 83492791)) & 0xFFFF
    r = h % 100
    if r < 72:
        return 351
    if r < 84:
        return 352
    if r < 92:
        return 353
    if r < 97:
        return 354
    return 355


def grass_var_at(x: int, y: int) -> int:
    """Return an organic 2D-hashed grass ground ID (4515..4530)."""
    h = ((x * 73856093) ^ (y * 19349663)) & 0xFFFF
    r = h % 24
    return G_GRASS_BASE if r < 10 else (G_GRASS_BASE + (r % 16))


class WorldBuilder:
    def __init__(self):
        # grounds[z][(x, y)] = ground_id
        self.grounds = defaultdict(dict)
        # items[z][(x, y)] = list of item strings
        self.items = defaultdict(lambda: defaultdict(list))
        # walls[z][(x, y)] = wall_base_id (resolved by autotiler)
        self.walls = defaultdict(dict)
        self.wall_style_at = defaultdict(dict)
        # wall_connect[z] = set of (x, y) containing doors/windows/archways that walls connect to
        self.wall_connect = defaultdict(set)
        # fences[z] = set of (x, y) containing wooden fences (2171..2174) resolved by autotiler
        self.fences = defaultdict(set)
        # protected[z] = set of (x, y) that must not be overwritten by random trees/rocks
        self.protected = defaultdict(set)
        # transitions[z] = set of (x, y) containing ladders, sewer grates, stairs, ramps, or cave holes/rope spots
        self.transitions = defaultdict(set)
        # indoor[z] = set of (x, y) inside built rooms/houses so outdoor terrain borders never bleed indoors
        self.indoor = defaultdict(set)
        # monster spawns: list of (race, x, y, z, radius, count, regen)
        self.spawns = []

    def set_ground(self, x, y, z, ground_id):
        if X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX:
            self.grounds[z][(x, y)] = ground_id

    def get_ground(self, x, y, z, default=0):
        return self.grounds[z].get((x, y), default)

    def add_item(self, x, y, z, item_str, protect=False):
        if X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX:
            s = str(item_str)
            base_tok = s.split()[0]
            # If mounting a wall hanging/lamp on a wall tile that had a window placed by build_room,
            # convert the window back to a solid wall so hangings never float over windows!
            if base_tok in {"2597", "2602", "2644", "2647", "2650", "2656", "2659", "2660", "2910"}:
                if (x, y) in self.wall_style_at[z]:
                    win_ids = {"1734", "1735", "1736", "1737", "1738", "1739", "1740", "1741", "1744", "1745"}
                    self.items[z][(x, y)] = [it for it in self.items[z][(x, y)] if it not in win_ids]
                    self.walls[z][(x, y)] = self.wall_style_at[z][(x, y)]
            self.items[z][(x, y)].append(s)
            if protect:
                self.protected[z].add((x, y))

    def add_pointed_boulder(self, x, y, z, protect=True):
        """Place a complete 2x2 pointed boulder sprite (1791) at (x, y).
        In Tibia.dat, 1791 is already a w=2, h=2 sprite extending to (x-1, y), (x, y-1), (x-1, y-1),
        so it must be placed standalone after verifying all 4 footprint tiles are clear land/cave floor!
        """
        footprint = ((x, y), (x - 1, y), (x, y - 1), (x - 1, y - 1))
        for bx, by in footprint:
            if not (X_MIN <= bx <= X_MAX and Y_MIN <= by <= Y_MAX):
                return False
            if (bx, by) in self.transitions[z] or (bx, by) in self.walls[z] or (bx, by) in self.fences[z]:
                return False
            g = self.get_ground(bx, by, z)
            if g in (0, G_EARTH, G_MOUNTAIN, G_BRIDGE_WOOD) or (727 <= g <= 730) or (4597 <= g <= 4632) or (4680 <= g <= 4701):
                return False
            if self.items[z].get((bx, by)):
                return False
        self.add_item(x, y, z, 1791, protect=protect)
        if protect:
            for bx, by in footprint:
                self.protected[z].add((bx, by))
        return True

    def add_flat_stone_pair(self, x, y, z, protect=True):
        """Place a complete 2x1 horizontal flat stone pair: (x, y)=1792, (x+1, y)=1793."""
        for bx, by in ((x, y), (x + 1, y)):
            if not (X_MIN <= bx <= X_MAX and Y_MIN <= by <= Y_MAX):
                return False
            if (bx, by) in self.transitions[z] or (bx, by) in self.walls[z] or (bx, by) in self.fences[z]:
                return False
            g = self.get_ground(bx, by, z)
            if g in (0, G_EARTH, G_MOUNTAIN, G_BRIDGE_WOOD) or (727 <= g <= 730) or (4597 <= g <= 4632) or (4680 <= g <= 4701):
                return False
            if self.items[z].get((bx, by)):
                return False
        self.add_item(x, y, z, 1792, protect=protect)
        self.add_item(x + 1, y, z, 1793, protect=protect)
        return True

    def add_boulder_2x2(self, x, y, z, protect=True):
        """Place a complete 4-tile giant boulder group in authentic RealOTS quadrant order:
        (x,y)=1776 (NW), (x+1,y)=1775 (NE), (x,y+1)=1774 (SW), (x+1,y+1)=1773 (SE).
        """
        for bx, by in ((x, y), (x + 1, y), (x, y + 1), (x + 1, y + 1)):
            if not (X_MIN <= bx <= X_MAX and Y_MIN <= by <= Y_MAX):
                return False
            if (bx, by) in self.transitions[z] or (bx, by) in self.walls[z] or (bx, by) in self.fences[z]:
                return False
            g = self.get_ground(bx, by, z)
            if g in (0, G_EARTH, G_MOUNTAIN, G_BRIDGE_WOOD) or (727 <= g <= 730) or (4597 <= g <= 4632) or (4680 <= g <= 4701):
                return False
            if self.items[z].get((bx, by)):
                return False
        self.add_item(x, y, z, 1776, protect=protect)
        self.add_item(x + 1, y, z, 1775, protect=protect)
        self.add_item(x, y + 1, z, 1774, protect=protect)
        self.add_item(x + 1, y + 1, z, 1773, protect=protect)
        return True

    def insert_border_item(self, x, y, z, border_id):
        """Insert a Clip border item at the beginning of the tile's item list (right after ground)."""
        if X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX:
            s = str(border_id)
            if s not in self.items[z][(x, y)]:
                self.items[z][(x, y)].insert(0, s)

    def clear_tile_items(self, x, y, z, protect=True):
        if X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX:
            self.items[z].pop((x, y), None)
            self.walls[z].pop((x, y), None)
            self.wall_style_at[z].pop((x, y), None)
            self.wall_connect[z].discard((x, y))
            self.fences[z].discard((x, y))
            if protect:
                self.protected[z].add((x, y))

    def set_wall(self, x, y, z, wall_base):
        if X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX:
            win_ids = {"1734", "1735", "1736", "1737", "1738", "1739", "1740", "1741", "1744", "1745"}
            if (x, y) in self.items[z]:
                self.items[z][(x, y)] = [it for it in self.items[z][(x, y)] if it not in win_ids]
            self.walls[z][(x, y)] = wall_base
            self.wall_style_at[z][(x, y)] = wall_base
            self.wall_connect[z].add((x, y))
            self.protected[z].add((x, y))

    def set_fence(self, x, y, z=7):
        if X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX:
            self.fences[z].add((x, y))
            self.protected[z].add((x, y))

    def build_fence_rect(self, x1, y1, x2, y2, z=7, openings=None):
        """Build a wooden garden/pasture fence perimeter with optional gate/walkway openings."""
        open_set = set(openings or [])
        for x in range(x1, x2 + 1):
            if (x, y1) not in open_set:
                self.set_fence(x, y1, z)
            if (x, y2) not in open_set:
                self.set_fence(x, y2, z)
        for y in range(y1, y2 + 1):
            if (x1, y) not in open_set:
                self.set_fence(x1, y, z)
            if (x2, y) not in open_set:
                self.set_fence(x2, y, z)

    def fill_rect_ground(self, x1, y1, x2, y2, z, ground_id, protect=False):
        for y in range(min(y1, y2), max(y1, y2) + 1):
            for x in range(min(x1, x2), max(x1, x2) + 1):
                self.set_ground(x, y, z, ground_id)
                if protect:
                    self.protected[z].add((x, y))

    def fill_disc_ground(self, cx, cy, r, z, ground_id, protect=False):
        r2 = r * r
        for y in range(cy - r, cy + r + 1):
            for x in range(cx - r, cx + r + 1):
                if (x - cx) ** 2 + (y - cy) ** 2 < r2:
                    self.set_ground(x, y, z, ground_id)
                    if protect:
                        self.protected[z].add((x, y))

    def _draw_ortho_segment(self, x1, y1, x2, y2, z, width, ground_id, protect, wobble=False):
        steps = max(abs(x2 - x1), abs(y2 - y1), 1)
        is_horiz = abs(x2 - x1) >= abs(y2 - y1)
        for i in range(steps + 1):
            t = i / steps
            cx = int(round(x1 + (x2 - x1) * t))
            cy = int(round(y1 + (y2 - y1) * t))
            if wobble and 3 < i < steps - 3:
                # Subtle 1-tile organic meander every ~8 tiles for dirt trails (Rookgaard feel)
                wob = int(round(math.sin(i / 4.5)))
                if is_horiz:
                    cy += wob
                else:
                    cx += wob
            # For narrow trails (width == 0), make a 1-to-2 tile path instead of a 3-tile highway
            r_lo = 0 if width == 0 else -width
            r_hi = 1 if width == 0 else width
            for dy in range(r_lo, r_hi + 1):
                for dx in range(r_lo, r_hi + 1):
                    px, py = cx + dx, cy + dy
                    cur = self.get_ground(px, py, z)
                    if (4597 <= cur <= 4632) or cur in (G_BRIDGE_WOOD, G_MOUNTAIN):
                        continue
                    self.set_ground(px, py, z, ground_id)
                    if protect:
                        self.protected[z].add((px, py))

    def draw_road(self, x1, y1, x2, y2, z, width=1, ground_id=G_COBBLE, protect=True):
        """Draw a road or trail between (x1, y1) and (x2, y2).
        Dirt trails (G_DIRT) default to intimate 1-to-2 tile Rookgaard-style meandering paths.
        """
        eff_width = 0 if (ground_id == G_DIRT and width == 1) else width
        wobble = (ground_id == G_DIRT)
        if x1 != x2 and y1 != y2:
            xm = (x1 + x2) // 2
            self._draw_ortho_segment(x1, y1, xm, y1, z, eff_width, ground_id, protect, wobble=wobble)
            self._draw_ortho_segment(xm, y1, xm, y2, z, eff_width, ground_id, protect, wobble=wobble)
            self._draw_ortho_segment(xm, y2, x2, y2, z, eff_width, ground_id, protect, wobble=wobble)
        else:
            self._draw_ortho_segment(x1, y1, x2, y2, z, eff_width, ground_id, protect, wobble=wobble)

    def build_roof(self, x1, y1, x2, y2, z_roof, style="tiled"):
        """Build an authentic CipSoft 3D roof on floor z_roof over a building spanning (x1, y1)..(x2, y2).
        Styles extracted directly from Thais (1010-1007-06.sec) and Rookgaard (1003-1006-05.sec):
          - 'tiled': Gabled Red Tiled Roof (1157..1166) spanning x1..x2+1, y1..y2
          - 'flat':  Flat Stone Eave Roof (1152..1155, 5048..5054) spanning x1..x2+1, y1..y2+1
          - 'terrace': Stone Battlement Terrace (429 + 2162/2164 stone railings)
        """
        if not style or z_roof < 0:
            return
        x1, x2 = min(x1, x2), max(x1, x2)
        y1, y2 = min(y1, y2), max(y1, y2)

        if style == "tiled":
            rx2 = x2 + 1
            xm = (x1 + rx2) // 2
            for x in range(x1, rx2 + 1):
                if (x, y1) in self.walls[z_roof] or self.items[z_roof].get((x, y1)) or self.get_ground(x, y1, z_roof) != 0:
                    continue
                if x == x1:
                    self.add_item(x, y1, z_roof, 1162, protect=True)
                elif x < xm:
                    self.add_item(x, y1, z_roof, 1163, protect=True)
                elif x == xm:
                    self.add_item(x, y1, z_roof, 1166, protect=True)
                elif x < rx2:
                    self.add_item(x, y1, z_roof, 1164, protect=True)
                else:
                    self.add_item(x, y1, z_roof, 1165, protect=True)
            for y in range(y1 + 1, y2 + 1):
                for x in range(x1, rx2 + 1):
                    if (x, y) in self.walls[z_roof] or self.items[z_roof].get((x, y)) or self.get_ground(x, y, z_roof) != 0:
                        continue
                    if x == x1:
                        self.add_item(x, y, z_roof, 1157, protect=True)
                    elif x < xm:
                        self.set_ground(x, y, z_roof, 1158)
                        self.protected[z_roof].add((x, y))
                    elif x == xm:
                        self.set_ground(x, y, z_roof, 1161)
                        self.protected[z_roof].add((x, y))
                    elif x < rx2:
                        self.set_ground(x, y, z_roof, 1159)
                        self.protected[z_roof].add((x, y))
                    else:
                        self.add_item(x, y, z_roof, 1160, protect=True)

        elif style == "flat":
            rx2 = x2 + 1
            ry2 = y2 + 1
            for y in range(y1, ry2 + 1):
                for x in range(x1, rx2 + 1):
                    if (x, y) in self.walls[z_roof] or self.items[z_roof].get((x, y)) or self.get_ground(x, y, z_roof) != 0:
                        continue
                    if y == y1:
                        if x == x1:
                            self.add_item(x, y, z_roof, 1155, protect=True)
                        elif x == rx2:
                            self.add_item(x, y, z_roof, 5048, protect=True)
                        else:
                            self.add_item(x, y, z_roof, 1153, protect=True)
                    elif y == ry2:
                        if x == x1:
                            self.add_item(x, y, z_roof, 5054, protect=True)
                        elif x == rx2:
                            self.add_item(x, y, z_roof, 5050, protect=True)
                        else:
                            self.add_item(x, y, z_roof, 5052, protect=True)
                    else:
                        if x == x1:
                            self.add_item(x, y, z_roof, 1154, protect=True)
                        elif x == rx2:
                            self.add_item(x, y, z_roof, 5049, protect=True)
                        else:
                            self.set_ground(x, y, z_roof, 1152)
                            self.protected[z_roof].add((x, y))

        elif style == "terrace":
            for y in range(y1 + 1, y2 + 1):
                for x in range(x1 + 1, x2 + 1):
                    if self.get_ground(x, y, z_roof) == 0:
                        self.set_ground(x, y, z_roof, G_STONE_FLOOR)
                    self.protected[z_roof].add((x, y))
            for x in range(x1 + 1, x2 + 1):
                if not self.items[z_roof].get((x, y2)):
                    self.add_item(x, y2, z_roof, 2162, protect=True)
            for y in range(y1 + 1, y2 + 1):
                if not self.items[z_roof].get((x2, y)):
                    self.add_item(x2, y, z_roof, 2164, protect=True)

    def build_room(self, x1, y1, x2, y2, z, wall_base=W_BRICK, floor_id=G_WOOD,
                   doors=None, windows=True, roof=None):
        """Build a walled room with authentic Tibia 7.70 isometric floor & wall alignment."""
        x1, x2 = min(x1, x2), max(x1, x2)
        y1, y2 = min(y1, y2), max(y1, y2)

        if z >= 7:
            default_ext = G_COBBLE if z == 7 else G_STONE_FLOOR
            for x in range(x1, x2 + 1):
                if self.get_ground(x, y1, z) in (0, G_EARTH):
                    self.set_ground(x, y1, z, default_ext)
                self.clear_tile_items(x, y1, z, protect=True)
            for y in range(y1, y2 + 1):
                if self.get_ground(x1, y, z) in (0, G_EARTH):
                    self.set_ground(x1, y, z, default_ext)
                self.clear_tile_items(x1, y, z, protect=True)
        else:
            for x in range(x1, x2 + 1):
                self.clear_tile_items(x, y1, z, protect=True)
            for y in range(y1, y2 + 1):
                self.clear_tile_items(x1, y, z, protect=True)

        for y in range(y1 + 1, y2 + 1):
            for x in range(x1 + 1, x2 + 1):
                self.set_ground(x, y, z, floor_id)
                self.clear_tile_items(x, y, z, protect=True)
                self.indoor[z].add((x, y))

        for x in range(x1, x2 + 1):
            self.set_wall(x, y1, z, wall_base)
            self.set_wall(x, y2, z, wall_base)
            self.indoor[z].add((x, y1))
            self.indoor[z].add((x, y2))
        for y in range(y1, y2 + 1):
            self.set_wall(x1, y, z, wall_base)
            self.set_wall(x2, y, z, wall_base)
            self.indoor[z].add((x1, y))
            self.indoor[z].add((x2, y))

        door_coords = set()
        if doors:
            for dx, dy, did in doors:
                is_horiz = (dy == y1 or dy == y2)
                if did == "ARCH":
                    if is_horiz and dx + 1 < x2:
                        for ax, aid in ((dx, 1634), (dx + 1, 1635)):
                            door_coords.add((ax, dy))
                            self.walls[z].pop((ax, dy), None)
                            self.wall_connect[z].add((ax, dy))
                            self.set_ground(ax, dy, z, floor_id)
                            self.add_item(ax, dy, z, aid, protect=True)
                    elif not is_horiz and dy + 1 < y2:
                        for ay, aid in ((dy, 1636), (dy + 1, 1637)):
                            door_coords.add((dx, ay))
                            self.walls[z].pop((dx, ay), None)
                            self.wall_connect[z].add((dx, ay))
                            self.set_ground(dx, ay, z, floor_id)
                            self.add_item(dx, ay, z, aid, protect=True)
                    else:
                        did = None
                if did != "ARCH":
                    door_coords.add((dx, dy))
                    self.walls[z].pop((dx, dy), None)
                    self.wall_connect[z].add((dx, dy))
                    self.set_ground(dx, dy, z, floor_id)
                    if did is not None:
                        self.add_item(dx, dy, z, did, protect=True)
                    else:
                        open_door_id = 1633 if is_horiz else 1630
                        self.add_item(dx, dy, z, open_door_id, protect=True)

        if windows and wall_base in WALL_WINDOWS:
            win_h, win_v = WALL_WINDOWS[wall_base]
            for x in range(x1 + 2, x2 - 1, 3):
                for wy in (y1, y2):
                    if (x, wy) not in door_coords and (x - 1, wy) not in door_coords and (x + 1, wy) not in door_coords:
                        self.walls[z].pop((x, wy), None)
                        self.wall_connect[z].add((x, wy))
                        self.add_item(x, wy, z, win_h, protect=True)
            for y in range(y1 + 2, y2 - 1, 3):
                for wx in (x1, x2):
                    if (wx, y) not in door_coords and (wx, y - 1) not in door_coords and (wx, y + 1) not in door_coords:
                        self.walls[z].pop((wx, y), None)
                        self.wall_connect[z].add((wx, y))
                        self.add_item(wx, y, z, win_v, protect=True)

        if roof:
            self.build_roof(x1, y1, x2, y2, z - 1, style=roof)

    def partition_h(self, x1, x2, y, z, wall_base=W_FRAME, door_x=None, door_id=1633):
        """Add an internal horizontal partition wall from x1 to x2 at row y, with optional doorway at door_x."""
        for x in range(min(x1, x2), max(x1, x2) + 1):
            if door_x is not None and x == door_x:
                self.walls[z].pop((x, y), None)
                self.wall_connect[z].add((x, y))
                if door_id is not None:
                    self.add_item(x, y, z, door_id, protect=True)
            else:
                self.set_wall(x, y, z, wall_base)

    def partition_v(self, x, y1, y2, z, wall_base=W_FRAME, door_y=None, door_id=1630):
        """Add an internal vertical partition wall from y1 to y2 at col x, with optional doorway at door_y."""
        for y in range(min(y1, y2), max(y1, y2) + 1):
            if door_y is not None and y == door_y:
                self.walls[z].pop((x, y), None)
                self.wall_connect[z].add((x, y))
                if door_id is not None:
                    self.add_item(x, y, z, door_id, protect=True)
            else:
                self.set_wall(x, y, z, wall_base)

    def link_mountain_ramp(self, x, y, z_base=7, direction="S", grassy_top=True):
        """Build an authentic Rookgaard 2-tile stone mountain ramp climbing from z_base to z_base-1.
        direction='S': player walks South onto (x, y-1) -> (x, y) [1955] -> (x, y+1) [1954] and lands on z_base-1!
        direction='N': player walks North onto (x, y+1) [1957] -> (x, y) [1956] and lands on z_base-1!
        direction='W': player walks West onto (x+1, y) [1953] -> (x, y) [1952] and lands on z_base-1!
        direction='E': player walks East onto (x-1, y) [1951] -> (x, y) [1950] and lands on z_base-1!
        """
        z_top = z_base - 1

        def top_surface_at(tx, ty):
            return grass_var_at(tx, ty) if grassy_top else (G_ROCK_SOIL + ((tx * 7 + ty * 13) % 12))

        if direction == "S":
            for ry in (y - 1, y, y + 1):
                self.clear_tile_items(x, ry, z_base, protect=True)
                self.transitions[z_base].add((x, ry))
            if self.get_ground(x, y - 1, z_base) in (0, G_MOUNTAIN):
                self.set_ground(x, y - 1, z_base, top_surface_at(x, y - 1))
            self.add_item(x, y - 1, z_base, 613, protect=True)
            if self.get_ground(x, y, z_base) in (0, G_MOUNTAIN):
                self.set_ground(x, y, z_base, top_surface_at(x, y))
            self.add_item(x, y, z_base, 1955, protect=True)
            if self.get_ground(x, y + 1, z_base) not in (G_SAND, G_SNOW):
                self.set_ground(x, y + 1, z_base, G_ROCK_SOIL + ((x + y) % 12))
            self.add_item(x, y + 1, z_base, 1954, protect=True)
            self.clear_tile_items(x, y + 1, z_top, protect=True)
            self.set_ground(x, y + 1, z_top, 465)
            self.transitions[z_top].add((x, y + 1))
            if self.get_ground(x, y + 2, z_top) == 0:
                self.set_ground(x, y + 2, z_top, top_surface_at(x, y + 2))
            self.clear_tile_items(x, y + 2, z_top, protect=True)
            self.transitions[z_top].add((x, y + 2))

        elif direction == "N":
            for ry in (y - 1, y, y + 1):
                self.clear_tile_items(x, ry, z_base, protect=True)
                self.transitions[z_base].add((x, ry))
            if self.get_ground(x, y - 1, z_base) not in (G_SAND, G_SNOW):
                self.set_ground(x, y - 1, z_base, G_ROCK_SOIL + ((x + y) % 12))
            self.add_item(x, y - 1, z_base, 1956, protect=True)
            if self.get_ground(x, y, z_base) in (0, G_MOUNTAIN):
                self.set_ground(x, y, z_base, top_surface_at(x, y))
            self.add_item(x, y, z_base, 1957, protect=True)
            if self.get_ground(x, y + 1, z_base) in (0, G_MOUNTAIN):
                self.set_ground(x, y + 1, z_base, top_surface_at(x, y + 1))
            self.add_item(x, y + 1, z_base, 612, protect=True)
            self.clear_tile_items(x, y - 1, z_top, protect=True)
            self.set_ground(x, y - 1, z_top, 451)
            self.transitions[z_top].add((x, y - 1))
            if self.get_ground(x, y - 2, z_top) == 0:
                self.set_ground(x, y - 2, z_top, top_surface_at(x, y - 2))
            self.clear_tile_items(x, y - 2, z_top, protect=True)
            self.transitions[z_top].add((x, y - 2))

        elif direction == "W":
            for rx in (x - 1, x, x + 1):
                self.clear_tile_items(rx, y, z_base, protect=True)
                self.transitions[z_base].add((rx, y))
            if self.get_ground(x - 1, y, z_base) not in (G_SAND, G_SNOW):
                self.set_ground(x - 1, y, z_base, G_ROCK_SOIL + ((x + y) % 12))
            self.add_item(x - 1, y, z_base, 1952, protect=True)
            if self.get_ground(x, y, z_base) in (0, G_MOUNTAIN):
                self.set_ground(x, y, z_base, top_surface_at(x, y))
            self.add_item(x, y, z_base, 1953, protect=True)
            if self.get_ground(x + 1, y, z_base) in (0, G_MOUNTAIN):
                self.set_ground(x + 1, y, z_base, top_surface_at(x + 1, y))
            self.add_item(x + 1, y, z_base, 603, protect=True)
            self.clear_tile_items(x - 1, y, z_top, protect=True)
            self.set_ground(x - 1, y, z_top, 467)
            self.transitions[z_top].add((x - 1, y))
            if self.get_ground(x - 2, y, z_top) == 0:
                self.set_ground(x - 2, y, z_top, top_surface_at(x - 2, y))
            self.clear_tile_items(x - 2, y, z_top, protect=True)
            self.transitions[z_top].add((x - 2, y))

        elif direction == "E":
            for rx in (x - 1, x, x + 1):
                self.clear_tile_items(rx, y, z_base, protect=True)
                self.transitions[z_base].add((rx, y))
            if self.get_ground(x - 1, y, z_base) in (0, G_MOUNTAIN):
                self.set_ground(x - 1, y, z_base, top_surface_at(x - 1, y))
            self.add_item(x - 1, y, z_base, 602, protect=True)
            if self.get_ground(x, y, z_base) in (0, G_MOUNTAIN):
                self.set_ground(x, y, z_base, top_surface_at(x, y))
            self.add_item(x, y, z_base, 1951, protect=True)
            if self.get_ground(x + 1, y, z_base) not in (G_SAND, G_SNOW):
                self.set_ground(x + 1, y, z_base, G_ROCK_SOIL + ((x + y) % 12))
            self.add_item(x + 1, y, z_base, 1950, protect=True)
            self.clear_tile_items(x + 1, y, z_top, protect=True)
            self.set_ground(x + 1, y, z_top, 466)
            self.transitions[z_top].add((x + 1, y))
            if self.get_ground(x + 2, y, z_top) == 0:
                self.set_ground(x + 2, y, z_top, top_surface_at(x + 2, y))
            self.clear_tile_items(x + 2, y, z_top, protect=True)
            self.transitions[z_top].add((x + 2, y))

    def build_mountain_outcrop(self, cx, cy, rx, ry, z=7, ramp_dir=None, grassy_top=None):
        """Build an authentic 3D Rookgaard/Sternum hill or mountain outcrop:
          - 1099 core on floor z
          - 4394..4405 rock soil foothill apron around the base on floor z
          - Grassy (4515..4530) or rocky (4394..4405) plateau on floor z-1 (autotiled with 1100..1111 edges!)
          - Optional walkable stone ramp (ramp_dir='S'|'N'|'W'|'E') so players can climb up onto z-1!
        """
        if grassy_top is None:
            center_g = self.get_ground(cx, cy, z)
            if (center_g in (G_SAND, G_SNOW, G_DIRT)
                    or (G_ROCK_SOIL <= center_g <= G_ROCK_SOIL + 16)
                    or cy - 32206 > 85
                    or (cx - 32097 < -100 and cy - 32206 > 30)
                    or (cx - 32097 < -110 and cy - 32206 < -15)
                    or cy - 32206 < -150):
                grassy_top = False
            else:
                grassy_top = True

        core_coords = set()
        for y in range(cy - ry - 1, cy + ry + 2):
            for x in range(cx - rx - 1, cx + rx + 2):
                if not (X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX):
                    continue
                if (x, y) in self.protected[z] or (x, y) in self.transitions[z]:
                    continue
                cur = self.get_ground(x, y, z)
                if (4597 <= cur <= 4632) or (4680 <= cur <= 4701) or cur in (G_COBBLE, G_WOOD, G_BRIDGE_WOOD):
                    continue
                # Quantize slightly to 2x2 steps so mountain edges form clean straight cliff segments
                qx = ((x - cx) // 2) * 2
                qy = ((y - cy) // 2) * 2
                norm = (qx / max(rx, 1)) ** 2 + (qy / max(ry, 1)) ** 2
                if norm <= 0.78:
                    self.set_ground(x, y, z, G_MOUNTAIN)
                    self.protected[z].add((x, y))
                    core_coords.add((x, y))
                    if z - 1 >= 0 and not self.items[z - 1].get((x, y)) and (x, y) not in self.walls[z - 1]:
                        top_gid = grass_var_at(x, y) if grassy_top else (G_ROCK_SOIL + ((x * 7 + y * 13) % 12))
                        self.set_ground(x, y, z - 1, top_gid)
                        self.protected[z - 1].add((x, y))
                elif norm <= 1.25 and cur not in (G_MOUNTAIN, G_SAND, G_SNOW):
                    self.set_ground(x, y, z, G_ROCK_SOIL + ((x * 7 + y * 13) % 12))

        # Ensure every 1099 tile has at least a 1-tile ring of G_ROCK_SOIL around it on floor z
        for (x, y) in list(core_coords):
            for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1),
                           (x - 1, y - 1), (x + 1, y - 1), (x - 1, y + 1), (x + 1, y + 1)):
                if (nx, ny) in core_coords or (nx, ny) in self.protected[z]:
                    continue
                ng = self.get_ground(nx, ny, z)
                if G_GRASS_BASE <= ng <= G_GRASS_BASE + 15:
                    self.set_ground(nx, ny, z, G_ROCK_SOIL + ((nx * 7 + ny * 13) % 12))

        # Scatter authentic complete rocks/bushes on the z-1 plateau interior
        for (x, y) in core_coords:
            if all((x + dx, y + dy) in core_coords for dx in (-1, 0, 1) for dy in (-1, 0, 1)):
                h = ((x * 73856093) ^ (y * 19349663)) & 0xFFFF
                if h % 17 == 0:
                    self.add_pointed_boulder(x, y, z - 1, protect=True)
                elif h % 19 == 0:
                    self.add_item(x, y, z - 1, 1772, protect=True)
                elif grassy_top and h % 13 == 0:
                    self.add_item(x, y, z - 1, 3681 + (h % 2), protect=True)
                elif h % 23 == 0:
                    self.add_item(x, y, z - 1, 1796, protect=True)

        # Optionally attach a walkable Rookgaard stone ramp on the foothill tiles outside the 1099 core!
        if ramp_dir == "S":
            ys = [y for (x, y) in core_coords if x == cx]
            if ys:
                ymin = min(ys)
                self.link_mountain_ramp(cx, ymin - 2, z_base=z, direction="S", grassy_top=grassy_top)
        elif ramp_dir == "N":
            ys = [y for (x, y) in core_coords if x == cx]
            if ys:
                ymax = max(ys)
                self.link_mountain_ramp(cx, ymax + 2, z_base=z, direction="N", grassy_top=grassy_top)
        elif ramp_dir == "W":
            xs = [x for (x, y) in core_coords if y == cy]
            if xs:
                xmax = max(xs)
                self.link_mountain_ramp(xmax + 2, cy, z_base=z, direction="W", grassy_top=grassy_top)
        elif ramp_dir == "E":
            xs = [x for (x, y) in core_coords if y == cy]
            if xs:
                xmin = min(xs)
                self.link_mountain_ramp(xmin - 2, cy, z_base=z, direction="E", grassy_top=grassy_top)

    def link_sewer_grate(self, x, y, z_top=7):
        """Place Sewer Grate (435) at (x, y, z_top) and Ladder (1948) at (x, y-1, z_top+1)."""
        z_bot = z_top + 1
        self.clear_tile_items(x, y, z_top, protect=True)
        if self.get_ground(x, y, z_top) == 0:
            self.set_ground(x, y, z_top, G_COBBLE)
        self.add_item(x, y, z_top, 435, protect=True)
        self.transitions[z_top].add((x, y))

        for ly in (y - 1, y, y + 1):
            if self.get_ground(x, ly, z_bot) in (0, G_EARTH):
                self.set_ground(x, ly, z_bot, cave_dirt_var(x, ly))
            self.clear_tile_items(x, ly, z_bot, protect=True)
        self.add_item(x, y - 1, z_bot, 1948, protect=True)
        self.transitions[z_bot].add((x, y - 1))
        self.transitions[z_bot].add((x, y))

    def link_cave_hole(self, x, y, z_top):
        """Place biome-matched Cave Hole ground (385 dirt, 594 grass, 607 desert sand, 609 snow)
        at (x, y, z_top) and Rope Spot (386) at (x, y, z_top+1).
        """
        z_bot = z_top + 1
        cur = self.get_ground(x, y, z_top)
        if z_top == 7:
            if cur == G_SAND or (4621 <= cur <= 4632) or (y - 32206 > 95 and -45 < x - 32097 < 125):
                hole_id = 607
                surround_ground = G_SAND
            elif cur == G_SNOW or (y - 32206 < -160 and -95 < x - 32097 < 58):
                hole_id = 609
                surround_ground = G_SNOW
            elif (G_GRASS_BASE <= cur <= G_GRASS_BASE + 15) or cur == G_JUNGLE:
                hole_id = 594
                surround_ground = None
            else:
                hole_id = 385
                surround_ground = G_DIRT
        else:
            hole_id = 385
            surround_ground = None

        for ty in (y, y + 1):
            tcur = self.get_ground(x, ty, z_top)
            if surround_ground is not None and ty == y + 1 and hole_id in (607, 609):
                self.set_ground(x, ty, z_top, surround_ground)
            elif tcur in (0, G_EARTH, G_MOUNTAIN, G_LAVA) or (4597 <= tcur <= 4632) or (4680 <= tcur <= 4701):
                self.set_ground(x, ty, z_top, (surround_ground or G_DIRT) if z_top <= 7 else cave_dirt_var(x, ty))
            self.clear_tile_items(x, ty, z_top, protect=True)
        self.set_ground(x, y, z_top, hole_id)
        self.protected[z_top].add((x, y))
        self.transitions[z_top].add((x, y))

        for by in (y - 1, y, y + 1):
            if self.get_ground(x, by, z_bot) in (0, G_EARTH):
                self.set_ground(x, by, z_bot, cave_dirt_var(x, by))
            self.clear_tile_items(x, by, z_bot, protect=True)
        self.add_item(x, y, z_bot, 386, protect=True)
        self.transitions[z_bot].add((x, y))

    def link_ladder_up(self, x, y, z_bot, top_floor=G_DIRT, bot_floor=None):
        """Place a Ladder (1948) at (x, y, z_bot) climbing UP to (x, y+1, z_bot-1) for down-up-down 3D passages!"""
        z_top = z_bot - 1
        for by in (y, y + 1):
            if self.get_ground(x, by, z_bot) in (0, G_EARTH):
                self.set_ground(x, by, z_bot, bot_floor if bot_floor is not None else cave_dirt_var(x, by))
            self.clear_tile_items(x, by, z_bot, protect=True)
            self.transitions[z_bot].add((x, by))
        self.add_item(x, y, z_bot, 1948, protect=True)

        for ty in (y, y + 1):
            cur = self.get_ground(x, ty, z_top)
            if cur in (0, G_EARTH, G_MOUNTAIN, G_LAVA) or (4597 <= cur <= 4632) or (4680 <= cur <= 4701):
                self.set_ground(x, ty, z_top, top_floor)
            self.clear_tile_items(x, ty, z_top, protect=True)
            self.transitions[z_top].add((x, ty))
        self.add_item(x, y, z_top, 435, protect=True)

    def link_stairs(self, x, y, z_top, down_id=428, up_id=1947, top_floor=G_MARBLE_WHITE, bot_floor=G_STONE_FLOOR):
        """Place Stairs Down at (x, y, z_top) and Stairs Up at (x, y, z_top+1)."""
        z_bot = z_top + 1
        for ty in (y - 1, y, y + 1):
            cur = self.get_ground(x, ty, z_top)
            if cur in (0, G_EARTH, G_MOUNTAIN) or (4597 <= cur <= 4632):
                self.set_ground(x, ty, z_top, top_floor)
            self.clear_tile_items(x, ty, z_top, protect=True)
        self.set_ground(x, y, z_top, down_id)
        self.transitions[z_top].add((x, y))

        for by in (y - 1, y, y + 1):
            cur = self.get_ground(x, by, z_bot)
            if cur in (0, G_EARTH, G_MOUNTAIN) or (4597 <= cur <= 4632):
                self.set_ground(x, by, z_bot, bot_floor)
            self.clear_tile_items(x, by, z_bot, protect=True)
        self.add_item(x, y, z_bot, up_id, protect=True)
        self.transitions[z_bot].add((x, y))

    def add_sign(self, x, y, z, text, sign_id=2014):
        self.clear_tile_items(x, y, z, protect=True)
        safe = text.replace('"', "'")
        self.add_item(x, y, z, f'{sign_id} String="{safe}"', protect=True)

    def add_quest_chest(self, x, y, z, quest_id, contents_str):
        """Place a quest reward chest at (x, y, z) with ChestQuestNumber."""
        if self.get_ground(x, y, z) in (0, G_EARTH):
            self.set_ground(x, y, z, G_STONE_FLOOR)
        self.clear_tile_items(x, y, z, protect=True)
        self.add_item(x, y, z, f"2472 ChestQuestNumber={quest_id} Content={{{contents_str}}}", protect=True)
        for nx, ny in ((x, y + 1), (x, y - 1), (x - 1, y), (x + 1, y)):
            if self.get_ground(nx, ny, z) in (0, G_EARTH):
                self.set_ground(nx, ny, z, cave_dirt_var(nx, ny))
            self.clear_tile_items(nx, ny, z, protect=True)

    def add_spawn(self, race, x, y, z, radius=4, count=1, regen=60):
        """Register a monster spawn home and ensure its tile is walkable without overwriting surface water/mountains."""
        def is_bad_surface_tile(tx, ty):
            fl = self.get_ground(tx, ty, z)
            if fl in (0, G_EARTH, G_MOUNTAIN, G_LAVA) or (4597 <= fl <= 4632) or (4680 <= fl <= 4701):
                return True
            if (tx, ty) in self.walls[z] or (tx, ty) in self.fences[z] or (tx, ty) in self.transitions[z]:
                return True
            return False

        if z <= 7 and is_bad_surface_tile(x, y):
            found = False
            for r in range(1, 9):
                for dy in range(-r, r + 1):
                    for dx in range(-r, r + 1):
                        if abs(dx) != r and abs(dy) != r:
                            continue
                        nx, ny = x + dx, y + dy
                        if not is_bad_surface_tile(nx, ny):
                            x, y = nx, ny
                            found = True
                            break
                    if found:
                        break
                if found:
                    break
            if not found and self.get_ground(x, y, z) == 0:
                self.set_ground(x, y, z, grass_var_at(x, y))
        elif z > 7:
            floor = self.get_ground(x, y, z)
            if floor in (0, G_EARTH, G_MOUNTAIN, G_LAVA) or (4597 <= floor <= 4632) or (4680 <= floor <= 4701):
                self.set_ground(x, y, z, cave_dirt_var(x, y))
            self.clear_tile_items(x, y, z, protect=True)
        self.spawns.append((race, x, y, z, radius, count, regen))

    def _set_cave_floor_tile(self, x, y, z, floor_id):
        if not (X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX):
            return
        if floor_id in (G_CAVE_DIRT, G_CAVE_MUD):
            self.set_ground(x, y, z, cave_dirt_var(x, y))
        else:
            self.set_ground(x, y, z, floor_id)

    def carve_cave_chamber(self, cx, cy, rx, ry, z, floor_id=G_CAVE_DIRT, decorate=True):
        """Carve an authentic Rookgaard / Kazordoon style interconnected web of narrow 1-to-3 tile passages
        wrapping around solid 101 earth pillars instead of a giant empty oval!
        Guarantees all standard spawn/chest offsets and central stairs/rope spots are carved and connected.
        """
        # 1. Initialize surrounding bounding box with solid unexcavated earth (101) where unset
        for y in range(cy - ry - 5, cy + ry + 6):
            for x in range(cx - rx - 5, cx + rx + 6):
                if X_MIN <= x <= X_MAX and Y_MIN <= y <= Y_MAX:
                    if self.get_ground(x, y, z) == 0:
                        self.set_ground(x, y, z, G_EARTH)

        # 2. Carve an intimate central hub around (cx, cy) for stairs/ladders/rope spots (radius 2..3)
        for dy in range(-3, 4):
            for dx in range(-3, 4):
                if abs(dx) + abs(dy) <= 4:
                    self._set_cave_floor_tile(cx + dx, cy + dy, z, floor_id)

        # 3. Key waypoint nodes inside the dungeon web (matching all spawn & quest chest offsets)
        ring_nodes = [
            (cx - 10, cy - 7), (cx - 4, cy - 8), (cx, cy - 11), (cx + 4, cy - 8), (cx + 10, cy - 7),
            (cx + 10, cy), (cx + 10, cy + 7), (cx + 5, cy + 8), (cx, cy + 10),
            (cx - 5, cy + 8), (cx - 10, cy + 7), (cx - 10, cy),
        ]
        # Carve small 3x3 alcoves at each node and connect consecutive ring nodes with narrow 1-2 tile passages
        for idx, (nx, ny) in enumerate(ring_nodes):
            for dy in range(-1, 2):
                for dx in range(-1, 2):
                    self._set_cave_floor_tile(nx + dx, ny + dy, z, floor_id)
            nnx, nny = ring_nodes[(idx + 1) % len(ring_nodes)]
            self.carve_cave_tunnel(nx, ny, nnx, nny, z, radius=1, floor_id=floor_id)

        # 4. Carve 4 winding 1-to-2 tile spokes from the central hub to the ring (leaving solid 101 rock pillars between spokes!)
        spoke_targets = [
            (cx, cy - 11), (cx, cy + 10), (cx - 10, cy), (cx + 10, cy),
            (cx - 8, cy - 7), (cx + 8, cy + 7),
        ]
        for tx, ty in spoke_targets:
            self.carve_cave_tunnel(cx, cy, tx, ty, z, radius=1, floor_id=floor_id)

        # 5. Add architectural flavour inside selected underground webs (like Rookgaard's Z=8 pond or cellars!)
        flavor_hash = ((cx * 31) ^ (cy * 17) ^ (z * 13)) & 0xFF
        if decorate and floor_id in (G_CAVE_DIRT, G_CAVE_MUD) and flavor_hash % 4 == 0:
            # Small underground water pool in one quadrant with a 1-tile stone bridge!
            px, py = cx + 5, cy - 4
            for dy in range(-1, 2):
                for dx in range(-1, 2):
                    if (px + dx, py + dy) not in self.protected[z] and (px + dx, py + dy) not in self.transitions[z]:
                        self.set_ground(px + dx, py + dy, z, G_WATER_SHALLOW + ((dx + dy) % 6))
            # Ensure a walkable plank bridge across the pool
            self.set_ground(px, py, z, G_BRIDGE_WOOD)

        # 6. Decorate cave/crypt floors with biome-matched details
        if decorate:
            is_natural_cave = floor_id in (G_CAVE_DIRT, G_CAVE_MUD)
            for y in range(cy - ry - 2, cy + ry + 3):
                for x in range(cx - rx - 2, cx + rx + 3):
                    g = self.get_ground(x, y, z)
                    if g in (0, G_EARTH) or (4597 <= g <= 4632) or (x, y) in self.protected[z] or (x, y) in self.transitions[z]:
                        continue
                    if abs(x - cx) <= 3 and abs(y - cy) <= 3:
                        continue
                    h = ((x * 73856093) ^ (y * 19349663)) & 0xFFFF
                    if is_natural_cave:
                        if h % 53 == 0:
                            self.add_pointed_boulder(x, y, z, protect=False)
                        elif h % 67 == 0:
                            self.add_flat_stone_pair(x, y, z, protect=False)
                        elif h % 59 == 0:
                            self.add_item(x, y, z, 3723 + (h % 4))  # Cave mushrooms
                        elif h % 73 == 0:
                            self.add_item(x, y, z, 388 + (h % 2))   # Stalagmite
                        elif h % 83 == 0:
                            self.add_item(x, y, z, 1772 if h % 2 else 1780)  # Complete 1x1 stone/boulder
                        elif h % 97 == 0:
                            self.add_item(x, y, z, 1810 if h % 2 else 1796)  # Cave rubble patch
                    else:
                        # Paved underground crypt / catacomb / sandstone tomb decoration (no outdoor boulders or mushrooms!)
                        if h % 79 == 0:
                            self.add_item(x, y, z, 4171)            # Pile of bones
                        elif h % 97 == 0:
                            self.add_item(x, y, z, 1796)            # Cracked stone debris
                        elif h % 113 == 0:
                            self.add_item(x, y, z, 2110)            # Lit crypt coal basin

    def _carve_ortho_tunnel(self, x1, y1, x2, y2, z, radius, floor_id):
        steps = max(abs(x2 - x1), abs(y2 - y1), 1)
        is_horiz = abs(x2 - x1) >= abs(y2 - y1)
        for i in range(steps + 1):
            t = i / steps
            cx = int(round(x1 + (x2 - x1) * t))
            cy = int(round(y1 + (y2 - y1) * t))
            # Add authentic Kazordoon/Rookgaard 1-tile step meander along longer tunnels
            if steps >= 8 and 2 < i < steps - 2:
                wob = int(round(math.sin((i + (x1 ^ y1)) / 3.0)))
                if is_horiz:
                    cy += wob
                else:
                    cx += wob
            # Ensure unexcavated earth (101) around the tunnel
            for dy in range(-radius - 3, radius + 4):
                for dx in range(-radius - 3, radius + 4):
                    px, py = cx + dx, cy + dy
                    if not (X_MIN <= px <= X_MAX and Y_MIN <= py <= Y_MAX):
                        continue
                    if self.get_ground(px, py, z) == 0:
                        self.set_ground(px, py, z, G_EARTH)
            # For radius == 1, carve a compact 2-tile-wide passage (with occasional 1-tile choke points!)
            r_lo = 0 if radius <= 1 else -(radius - 1)
            r_hi = 1 if radius <= 1 else (radius - 1)
            for dy in range(r_lo, r_hi + 1):
                for dx in range(r_lo, r_hi + 1):
                    self._set_cave_floor_tile(cx + dx, cy + dy, z, floor_id)

    def carve_cave_tunnel(self, x1, y1, x2, y2, z, radius=1, floor_id=G_CAVE_DIRT):
        """Carve an organic, stepped 1-to-2 tile wide underground passage between (x1, y1) and (x2, y2)."""
        if x1 != x2 and y1 != y2:
            xm = (x1 + x2) // 2
            self._carve_ortho_tunnel(x1, y1, xm, y1, z, radius, floor_id)
            self._carve_ortho_tunnel(xm, y1, xm, y2, z, radius, floor_id)
            self._carve_ortho_tunnel(xm, y2, x2, y2, z, radius, floor_id)
        else:
            self._carve_ortho_tunnel(x1, y1, x2, y2, z, radius, floor_id)


def generate_surface_biomes(wb: WorldBuilder, rng: random.Random):
    """Populate the 512x512 surface (Z=7) across all 256 sectors with coherent, authentic Tibia 7.70 terrain."""
    print("  [world] Generating 512x512 surface terrain across 256 Z=7 sectors...")
    city_cx, city_cy = 32097, 32206

    for y in range(Y_MIN, Y_MAX + 1):
        for x in range(X_MIN, X_MAX + 1):
            dx = x - city_cx
            dy = y - city_cy
            water_var = G_WATER_SHALLOW + ((x * 3 + y * 5) % 6)
            grass_var = G_GRASS_BASE + ((x * 3 + y * 5) % 16)

            # 1. Smooth Far-Eastern Ocean Coastline (X >= 32338 so all Eastern Hunting Grounds X <= 32330 are on solid land!)
            coast_x = int(round(32338.0 + 4.0 * math.sin(y / 28.0)))
            if x >= coast_x:
                wb.set_ground(x, y, 7, water_var)
                continue
            # Sandy beach strip along the far-eastern ocean shore (6 tiles wide so sand never touches grass & water on the same tile)
            if x >= coast_x - 6:
                wb.set_ground(x, y, 7, G_SAND)
                continue

            # 2. Smooth Southern Winding River (flowing West to East around Y=32258)
            ry = southern_river_y(x)
            if abs(y - ry) <= 3:
                wb.set_ground(x, y, 7, water_var)
                continue

            # 3. Sheltered Espgard Royal Harbor Basin (X=32136..32162, Y=32215..32230) & Estuary Channel south to the River
            if (32136 <= x <= 32162 and 32215 <= y <= 32230) or (32145 <= x <= 32156 and 32230 <= y <= ry):
                wb.set_ground(x, y, 7, water_var)
                continue

            # 4. Southern River Ferry Canal (branching North from the river at X=32060..32065 up to Finnick's Dock at Y=32231)
            if 32060 <= x <= 32065 and 32231 <= y <= ry:
                wb.set_ground(x, y, 7, water_var)
                continue

            # 5. Rookhaven Novice Island Organic Moat (South-West: centered at 32020, 32242)
            rook_dist = math.hypot(x - 32020, y - 32242)
            rook_angle = math.atan2(y - 32242, x - 32020)
            rook_rad = 24.0 + 1.5 * math.sin(3.0 * rook_angle) + 1.0 * math.cos(5.0 * rook_angle)
            if abs(rook_dist - rook_rad) <= 2.1:
                wb.set_ground(x, y, 7, water_var)
                continue

            # 6. Coherent Regional Biomes (check NW Brimstone Dragon Crags BEFORE Far North Snow!)
            border_noise = int(round(4.0 * math.sin(x / 18.0) + 4.0 * math.cos(y / 18.0)))
            if dx + border_noise < -115 and dy + border_noise < -20:
                # North-West: Brimstone Dragon Crags & Volcano (scorched volcanic rock soil 4394..4405)
                wb.set_ground(x, y, 7, G_ROCK_SOIL + ((x + y) % 12))
            elif dy + border_noise < -160 and -95 < dx + border_noise < 58:
                # Far North-Central: Frostpeak Glacier & Snowfields (#25, #26, #27 & Frostpeak Port)
                wb.set_ground(x, y, 7, G_SNOW)
            elif dy + border_noise > 95 and -45 < dx < 125:
                # South: Sunscorch Desert
                wb.set_ground(x, y, 7, G_SAND)
            elif dx + border_noise > 105 and dy + border_noise > 25:
                # South-East: Tiquanda Jungle
                wb.set_ground(x, y, 7, G_JUNGLE)
            elif dx + border_noise < -105 and dy + border_noise > 35:
                # South-West: Cursed Ghostlands
                wb.set_ground(x, y, 7, G_DIRT)
            else:
                # Temperate Grasslands, Whispering Woods, Mount Sternum Highlands & Green Mire
                wb.set_ground(x, y, 7, grass_var)

    # Carve organic multi-tile Swamp Ponds using Rookgaard's exact swamp grounds (4680..4690 + 4738..4744) and reed clusters (3685..3694)
    swamp_grounds = [4680, 4680, 4680, 4681, 4682, 4683, 4684, 4685, 4686, 4687, 4688, 4689, 4690, 4738, 4744]
    swamp_ponds = [
        (32195, 32221, 5), (32206, 32229, 6), (32215, 32219, 5),
        (32214, 32236, 5), (32248, 32224, 6), (32266, 32240, 7),
        (32216, 32246, 5), (32278, 32256, 6), (32244, 32214, 5),
    ]
    for sx, sy, sr in swamp_ponds:
        for y in range(sy - sr - 2, sy + sr + 3):
            for x in range(sx - sr - 2, sx + sr + 3):
                r_eff = sr + 1.1 * math.sin(x / 2.3) + 1.1 * math.cos(y / 2.7)
                d2 = (x - sx) ** 2 + (y - sy) ** 2
                h = ((x * 73856093) ^ (y * 19349663)) & 0xFFFF
                if d2 <= r_eff * r_eff:
                    wb.set_ground(x, y, 7, swamp_grounds[h % len(swamp_grounds)])
                    # Rookgaard places swamp reeds (3685..3694) along the shallow outer rim of the swamp!
                    if d2 >= (r_eff - 1.3) ** 2 and h % 3 == 0:
                        wb.add_item(x, y, 7, 3685 + (h % 10), protect=True)
                elif d2 <= (r_eff + 1.8) ** 2:
                    if h % 3 == 0:
                        wb.add_item(x, y, 7, 3685 + (h % 10), protect=True)  # Dense swamp reeds & cattails around shore

    # Carve glowing Molten Lava Pools (727..730) in Brimstone Dragon Crags (North-West)
    lava_pools = [
        (31932, 32108, 4), (31948, 32114, 5), (31908, 32056, 5),
        (31892, 32064, 4), (31884, 32012, 5), (31898, 32004, 4),
    ]
    for lx, ly, lr in lava_pools:
        for y in range(ly - lr - 1, ly + lr + 2):
            for x in range(lx - lr - 1, lx + lr + 2):
                r_eff = lr + 0.8 * math.sin(x / 2.1) + 0.8 * math.cos(y / 2.3)
                if (x - lx) ** 2 + (y - ly) ** 2 <= r_eff * r_eff:
                    wb.set_ground(x, y, 7, G_LAVA + ((x + y) % 4))
                    wb.clear_tile_items(x, y, 7, protect=True)


def build_royal_galleon(wb: WorldBuilder):
    """Build the authentic CipSoft 7.70 Royal Galleon 'The Star of Espgard' in Espgard Harbor.
    Captain Thorne stands at (32148, 32222, 7).
    """
    # Ensure harbor basin around the pier & ship is deep water (4597..4602)
    for y in range(32215, 32230):
        for x in range(32136, 32162):
            wb.set_ground(x, y, 7, G_WATER_SHALLOW + ((x * 3 + y * 5) % 6))
            wb.clear_tile_items(x, y, 7, protect=True)

    # Stone Harbor Quay along X=32135, Y=32216..32228
    for y in range(32216, 32229):
        wb.set_ground(32135, y, 7, G_COBBLE)
        wb.clear_tile_items(32135, y, 7, protect=True)
        if not (32220 <= y <= 32224):
            wb.add_item(32136, y, 7, 442, protect=True)  # Stone quay embankment facing East water

    # Wooden Harbor Pier (X=32136..32144, Y=32220..32224) + Gangplank (X=32145, Y=32221..32223)
    for y in range(32220, 32225):
        for x in range(32136, 32145):
            wb.set_ground(x, y, 7, G_WOOD)
            wb.clear_tile_items(x, y, 7, protect=True)
    # Mooring bollards, barrels, crates, streetlamps & harbor sign on the pier
    wb.add_item(32137, 32220, 7, 2109, protect=True)
    wb.add_item(32143, 32220, 7, 2109, protect=True)
    wb.add_item(32138, 32224, 7, 2523, protect=True)
    wb.add_item(32139, 32224, 7, 2471, protect=True)
    wb.add_sign(32140, 32220, 7, "Espgard Royal Harbor - Captain Thorne's Galleon 'The Star of Espgard'")

    # Gangplank bridges (1771) at X=32145, Y=32221..32223
    for y in (32221, 32222, 32223):
        wb.set_ground(32145, y, 7, G_BRIDGE_WOOD)
        wb.clear_tile_items(32145, y, 7, protect=True)

    # Authentic CipSoft Ship Hull & Deck (X=32146..32156, Y=32219..32225)
    # North Hull Edge (Y=32219): water ground + 4901 (NW bow), 4884 (North hull), 4902 (NE stern)
    wb.add_item(32146, 32219, 7, 4901, protect=True)
    for x in range(32147, 32155):
        wb.add_item(x, 32219, 7, 4884, protect=True)
    wb.add_item(32155, 32219, 7, 4902, protect=True)

    # South Hull Edge (Y=32225): water ground + 4893 (SW bow), 4883 (South hull), 4894 (SE stern)
    wb.add_item(32146, 32225, 7, 4893, protect=True)
    for x in range(32147, 32155):
        wb.add_item(x, 32225, 7, 4883, protect=True)
    wb.add_item(32155, 32225, 7, 4894, protect=True)

    # Stern Edge (X=32155, Y=32220..32224) + Rudder at (32156, 32222)
    wb.add_item(32155, 32220, 7, 4903, protect=True)
    for y in (32221, 32222, 32223, 32224):
        wb.add_item(32155, y, 7, 4882, protect=True)
    wb.add_item(32156, 32222, 7, 4969, protect=True)

    # Main Wooden Ship Deck (X=32146..32154, Y=32220..32224)
    for y in range(32220, 32225):
        for x in range(32146, 32155):
            wb.set_ground(x, y, 7, G_WOOD)
            wb.clear_tile_items(x, y, 7, protect=True)

    # Bow railings on X=32146 (leaving Y=32221..32223 open for the gangplank!)
    wb.add_item(32146, 32220, 7, 4900, protect=True)
    wb.add_item(32146, 32224, 7, 4896, protect=True)

    # Ship Masts (4940), Steering Wheel (1751), Crates (2471), Barrels (2523) & Cannon/Chest
    wb.add_item(32149, 32222, 7, 4940, protect=True)  # Foremast
    wb.add_item(32152, 32222, 7, 4940, protect=True)  # Mainmast
    wb.add_item(32154, 32222, 7, 1751, protect=True)  # Ship's Helm / Wheel
    wb.add_item(32151, 32220, 7, 2523, protect=True)  # Water barrel
    wb.add_item(32153, 32220, 7, 2471, protect=True)  # Cargo crate
    wb.add_item(32151, 32224, 7, 2473, protect=True)  # Supply box
    wb.add_item(32153, 32224, 7, 2525, protect=True)  # Rum cask


def build_espgard_city(wb: WorldBuilder):
    """Build Espgard City (X=32054..32148, Y=32165..32245, Z=7, 6, 5) with intimate RealOTS proportions,
    fenced gardens, market stalls, multi-room interiors, showcase items, and 3D roofs.
    """
    print("  [world] Building Espgard City, Grand Sanctuary, Bazaar, Citadel, Academy, Harbor, and Houses...")

    # 1. City Street Network (3-tile cobblestone avenues)
    wb.draw_road(32097, 32165, 32097, 32245, 7, width=1, ground_id=G_COBBLE)  # North-South Royal Avenue
    wb.draw_road(32054, 32206, 32139, 32206, 7, width=1, ground_id=G_COBBLE)  # East-West Grand Boulevard
    wb.draw_road(32066, 32189, 32132, 32189, 7, width=1, ground_id=G_COBBLE)  # Northern Scholar & Craft Lane
    wb.draw_road(32066, 32220, 32136, 32220, 7, width=1, ground_id=G_COBBLE)  # Tavern & Harbor Walk
    wb.draw_road(32068, 32232, 32134, 32232, 7, width=1, ground_id=G_COBBLE)  # Southern Residential Lane
    wb.draw_road(32068, 32189, 32068, 32232, 7, width=1, ground_id=G_COBBLE)  # Western Cross Street
    wb.draw_road(32089, 32175, 32089, 32232, 7, width=1, ground_id=G_COBBLE)  # West Sanctuary Walk
    wb.draw_road(32105, 32175, 32105, 32232, 7, width=1, ground_id=G_COBBLE)  # East Sanctuary Walk
    wb.draw_road(32132, 32189, 32132, 32232, 7, width=1, ground_id=G_COBBLE)  # Eastern Harbor Connector

    # 2. Arrival Courtyard & Town Square (X=32090..32104, Y=32209..32220, Z=7)
    # Keep NewbieStart (32097, 32219, 7) on white-edged plaza stone, framed by a cozy central Town Well & Garden!
    wb.fill_rect_ground(32091, 32209, 32103, 32220, 7, G_COBBLE, protect=True)
    wb.fill_rect_ground(32094, 32211, 32100, 32219, 7, G_PLAZA, protect=True)
    for y in range(32209, 32221):
        for x in range(32090, 32105):
            wb.clear_tile_items(x, y, 7, protect=True)

    # Central Fenced Garden & Draw Well (32095..32099, 32214..32216) - leaves 32097,32219 spawn & paths wide open!
    wb.fill_rect_ground(32095, 32214, 32099, 32216, 7, G_GRASS_BASE, protect=True)
    wb.add_item(32096, 32215, 7, 1930, protect=True)  # Draw well West half
    wb.add_item(32097, 32215, 7, 1931, protect=True)  # Draw well East half
    wb.add_item(32098, 32215, 7, 3676, protect=True)  # Red rosebush
    wb.add_item(32095, 32214, 7, 3654, protect=True)  # Moon flowers
    wb.add_item(32099, 32214, 7, 3667, protect=True)  # Sunflower
    wb.add_item(32095, 32216, 7, 3663, protect=True)  # Royal blossom
    wb.add_item(32099, 32216, 7, 3656, protect=True)  # White flower
    wb.add_item(32093, 32215, 7, 2372, protect=True)  # Park bench West (North half)
    wb.add_item(32093, 32216, 7, 2373, protect=True)  # Park bench West (South half)
    wb.add_item(32101, 32215, 7, 2372, protect=True)  # Park bench East (North half)
    wb.add_item(32101, 32216, 7, 2373, protect=True)  # Park bench East (South half)
    wb.add_item(32092, 32210, 7, 2109, protect=True)  # Courtyard streetlamp NW
    wb.add_item(32102, 32210, 7, 2109, protect=True)  # Courtyard streetlamp NE
    wb.add_item(32092, 32218, 7, 2109, protect=True)  # Courtyard streetlamp SW
    wb.add_item(32102, 32218, 7, 2109, protect=True)  # Courtyard streetlamp SE
    wb.add_sign(
        32099, 32218, 7,
        "Welcome to Espgard! North: Grand Sanctuary & Oracle | West: Bank, Post & Tavern | East: Bazaar & Harbor | Sewers below!"
    )

    # Sewer grates in the square leading down to Hunting Place #1 (Central Rat Sewers, Z=8)
    wb.link_sewer_grate(32094, 32212, 7)
    wb.link_sewer_grate(32097, 32220, 7)
    wb.link_sewer_grate(32102, 32212, 7)

    # 3. Defensive Stone City Wall & 2-Story Gatehouse Towers (N, E, S, W Gates)
    for x in range(32054, 32141):
        if not (32095 <= x <= 32099):
            wb.set_wall(x, 32165, 7, W_STONE)
            wb.set_wall(x, 32245, 7, W_STONE)
    for y in range(32165, 32246):
        if not (32204 <= y <= 32208) and not (32219 <= y <= 32225):
            wb.set_wall(32140, y, 7, W_STONE)
        if not (32204 <= y <= 32208):
            wb.set_wall(32054, y, 7, W_STONE)

    # Gatehouse Watchtowers flanking the 4 gates (with Z=6 battlements!)
    gate_towers = [
        (32091, 32163, 32094, 32166), (32100, 32163, 32103, 32166),  # North Gate Towers
        (32091, 32244, 32094, 32247), (32100, 32244, 32103, 32247),  # South Gate Towers
        (32052, 32200, 32055, 32203), (32052, 32209, 32055, 32212),  # West Gate Towers
        (32139, 32200, 32142, 32203), (32139, 32209, 32142, 32212),  # East Gate Towers
    ]
    for tx1, ty1, tx2, ty2 in gate_towers:
        wb.build_room(tx1, ty1, tx2, ty2, 7, wall_base=W_STONE, floor_id=G_STONE_FLOOR, roof="terrace")
        wb.add_item(tx1 + 1, ty1 + 1, 6, 2110, protect=True)  # Lit coal basin on tower battlement

    wb.add_sign(32095, 32166, 7, "North Gate -> Whispering Woods, Goblin Hills, Mount Sternum & Frostpeak Glacier")
    wb.add_sign(32139, 32204, 7, "East Gate -> Royal Harbor, Elven Glade, Green Mire Swamp, Orc Fortress & Tiquanda")
    wb.add_sign(32095, 32244, 7, "South Gate -> Southern River Bridge, Minotaur Labyrinth, Sunscorch Desert & Oasis")
    wb.add_sign(32055, 32204, 7, "West Gate -> Windmill Farmlands, Rookhaven Island, Dwarven Mines, Ghostlands & Dragon Crags")

    # 4. Grand Sanctuary of Espgard (High Priestess Seraphina: 32097, 32204, 7 | VeteranStart: 32097, 32205, 7)
    wb.build_room(
        32091, 32196, 32103, 32208, 7,
        wall_base=W_STONE, floor_id=G_MARBLE_WHITE,
        doors=[(32097, 32208, None), (32091, 32202, None), (32103, 32202, None)],
    )
    # Red carpet runner up the central nave + checkered black marble sanctuary floor
    for y in range(32198, 32208):
        wb.add_item(32097, y, 7, 2576, protect=True)  # Red carpet
        if y in (32199, 32202, 32205):
            wb.add_item(32093, y, 7, 2153, protect=True)  # Marble pillar W
            wb.add_item(32101, y, 7, 2153, protect=True)  # Marble pillar E
    wb.add_item(32097, 32198, 7, 2112, protect=True)      # Sacred coal altar
    wb.add_item(32095, 32198, 7, 2031, protect=True)      # Angel statue W
    wb.add_item(32099, 32198, 7, 2031, protect=True)      # Angel statue E
    wb.add_item(32095, 32196, 7, 2659, protect=True)      # Blue royal tapestry
    wb.add_item(32099, 32196, 7, 2659, protect=True)      # Blue royal tapestry
    wb.add_item(32093, 32196, 7, 2910, protect=True)      # Lit wall lamp
    wb.add_item(32101, 32196, 7, 2910, protect=True)      # Lit wall lamp
    wb.add_item(32097, 32200, 7, 1949, protect=True)      # Citizenship magic forcefield portal

    # Upper Sanctuary (Z=6) for The Astral Oracle (32097, 32203, 6) + Z=5 Roof!
    wb.build_room(32091, 32196, 32103, 32208, 6, wall_base=W_STONE, floor_id=G_MARBLE_WHITE, roof="flat")
    wb.link_stairs(32093, 32200, 6, down_id=428, up_id=1947, top_floor=G_MARBLE_WHITE, bot_floor=G_MARBLE_WHITE)
    for y in range(32198, 32207):
        wb.add_item(32097, y, 6, 2576, protect=True)
    wb.add_item(32095, 32202, 6, 2110, protect=True)
    wb.add_item(32099, 32202, 6, 2110, protect=True)
    wb.add_item(32097, 32198, 6, 2031, protect=True)

    # Sanctuary Streetlamps flanking West & East of the Temple (X=32090 & X=32104)
    for gx in (32090, 32104):
        for gy in (32198, 32206):
            wb.add_item(gx, gy, 7, 2109, protect=True)

    # 5. Royal Vault & Depot (Master Banker Aurelius: 32083, 32203, 7)
    # And Royal Post Office (Postmistress Lyra: 32074, 32203, 7)
    wb.build_room(
        32080, 32196, 32088, 32205, 7,
        wall_base=W_BRICK, floor_id=G_MARBLE_WHITE,
        doors=[(32084, 32205, None), (32088, 32201, None)],
        roof="flat",
    )
    # Banker counter & secure gold vault display in NW corner (32081..32083, 32201..32202)
    wb.add_item(32081, 32202, 7, 2326, protect=True)
    wb.add_item(32082, 32202, 7, 2327, protect=True)
    wb.add_item(32083, 32202, 7, 2343, protect=True)
    wb.add_item(32081, 32201, 7, "2478 Content={3031 Amount=100, 3035 Amount=50}", protect=True)  # Treasure chest
    wb.add_item(32082, 32196, 7, 2656, protect=True)  # Red tapestry
    wb.add_item(32085, 32196, 7, 2910, protect=True)  # Lit wall lamp
    # Depot lockers along North & East walls separated by counter tables (2318)
    for lx in (32082, 32084, 32086):
        wb.add_item(lx, 32197, 7, "3499 DepotId=0", protect=True)
        wb.add_item(lx + 1, 32197, 7, 2318, protect=True)
    wb.add_item(32087, 32199, 7, 2526, protect=True)  # Dustbin

    # Post Office (Postmistress Lyra: 32074, 32203, 7)
    wb.build_room(
        32070, 32196, 32078, 32205, 7,
        wall_base=W_BRICK, floor_id=G_WOOD,
        doors=[(32074, 32205, None)],
        roof="tiled",
    )
    wb.add_item(32072, 32201, 7, 3501, protect=True)  # Royal Mailbox
    wb.add_item(32073, 32202, 7, 2326, protect=True)  # Post counter W
    wb.add_item(32074, 32202, 7, 2323, protect=True)  # Post counter M
    wb.add_item(32075, 32202, 7, 2327, protect=True)  # Post counter E
    # Backroom parcel & letter sorting shelves
    wb.add_item(32071, 32197, 7, 2435, protect=True)
    wb.add_item(32072, 32197, 7, 2471, protect=True)
    wb.add_item(32076, 32197, 7, 2473, protect=True)
    wb.add_item(32074, 32196, 7, 2660, protect=True)  # Cuckoo clock on North wall
    wb.add_item(32076, 32196, 7, 2910, protect=True)  # Lit wall lamp

    # 6. Eastern Bazaar Quarter:
    # Ironhand Forge (Thargrim Ironhand: 32114, 32202, 7)
    wb.build_room(
        32110, 32196, 32118, 32205, 7,
        wall_base=W_BRICK, floor_id=G_STONE_FLOOR,
        doors=[(32114, 32205, None)],
        roof="tiled",
    )
    wb.add_item(32112, 32201, 7, 2326, protect=True)
    wb.add_item(32113, 32201, 7, 2327, protect=True)
    wb.add_item(32115, 32201, 7, 3458, protect=True)  # Anvil
    wb.add_item(32116, 32199, 7, 2110, protect=True)  # Glowing forge coal basin
    wb.add_item(32117, 32199, 7, 2520, protect=True)  # Quenching water cask
    # Weapon showcase table behind counter (visible swords/axes/hammers!)
    wb.add_item(32111, 32198, 7, 2315, protect=True)
    wb.add_item(32111, 32198, 7, 3265, protect=True)  # Two-handed sword on display
    wb.add_item(32113, 32198, 7, 2315, protect=True)
    wb.add_item(32113, 32198, 7, 3275, protect=True)  # Double axe on display
    wb.add_item(32114, 32196, 7, 2910, protect=True)  # Lit wall lamp
    wb.add_sign(32115, 32206, 7, "Ironhand Forge - Weapons & Blades", sign_id=2012)

    # Hunter's Lodge (Fletcher Vaelen: 32125, 32202, 7)
    wb.build_room(
        32121, 32196, 32129, 32205, 7,
        wall_base=W_FRAME, floor_id=G_WOOD,
        doors=[(32125, 32205, None)],
        roof="tiled",
    )
    wb.add_item(32123, 32201, 7, 2326, protect=True)
    wb.add_item(32124, 32201, 7, 2327, protect=True)
    wb.add_item(32122, 32198, 7, 2315, protect=True)
    wb.add_item(32122, 32198, 7, 3350, protect=True)  # Bow on display
    wb.add_item(32124, 32198, 7, 2315, protect=True)
    wb.add_item(32124, 32198, 7, 3349, protect=True)  # Crossbow on display
    wb.add_item(32127, 32198, 7, 2471, protect=True)  # Arrow crate
    wb.add_item(32125, 32196, 7, 2647, protect=True)  # Green ranger tapestry
    wb.add_item(32127, 32196, 7, 2910, protect=True)

    # Steelweaver Armory (Brynhild Steelweaver: 32114, 32211, 7)
    wb.build_room(
        32110, 32208, 32118, 32217, 7,
        wall_base=W_BRICK, floor_id=G_STONE_FLOOR,
        doors=[(32114, 32208, None)],
        roof="tiled",
    )
    wb.add_item(32112, 32212, 7, 2326, protect=True)
    wb.add_item(32113, 32212, 7, 2323, protect=True)
    wb.add_item(32115, 32212, 7, 2327, protect=True)
    # Armor & shield display tables behind counter
    wb.add_item(32111, 32215, 7, 2315, protect=True)
    wb.add_item(32111, 32215, 7, 3357, protect=True)  # Plate armor on display
    wb.add_item(32113, 32215, 7, 2315, protect=True)
    wb.add_item(32113, 32215, 7, 3425, protect=True)  # Dwarven shield on display
    wb.add_item(32116, 32215, 7, 2315, protect=True)
    wb.add_item(32116, 32215, 7, 3351, protect=True)  # Steel helmet on display
    wb.add_item(32112, 32208, 7, 2656, protect=True)
    wb.add_sign(32115, 32207, 7, "Steelweaver Armory - Armor, Helmets & Shields", sign_id=2013)

    # Adventurer's Gear Shop (Prospector Diggory: 32125, 32211, 7)
    wb.build_room(
        32121, 32208, 32129, 32217, 7,
        wall_base=W_FRAME, floor_id=G_WOOD,
        doors=[(32125, 32208, None)],
        roof="tiled",
    )
    wb.add_item(32123, 32212, 7, 2326, protect=True)
    wb.add_item(32124, 32212, 7, 2327, protect=True)
    wb.add_item(32122, 32215, 7, 2315, protect=True)
    wb.add_item(32122, 32215, 7, 3003, protect=True)  # Rope on display
    wb.add_item(32124, 32215, 7, 2315, protect=True)
    wb.add_item(32124, 32215, 7, 3457, protect=True)  # Shovel on display
    wb.add_item(32127, 32215, 7, 2523, protect=True)
    wb.add_item(32127, 32213, 7, 2471, protect=True)

    # 7. Magic & Alchemy Quarter:
    # Botanical Conservatory (Alchemist Sylvara: 32074, 32187, 7)
    wb.build_room(
        32070, 32183, 32078, 32191, 7,
        wall_base=W_STONE, floor_id=G_MARBLE_WHITE,
        doors=[(32074, 32191, None)],
        roof="flat",
    )
    wb.add_item(32072, 32186, 7, 2326, protect=True)
    wb.add_item(32073, 32186, 7, 2327, protect=True)
    wb.add_item(32071, 32184, 7, 2435, protect=True)  # Alchemy bookcase
    wb.add_item(32073, 32184, 7, 2315, protect=True)
    wb.add_item(32073, 32184, 7, 2874, protect=True)  # Vial on alchemy table
    wb.add_item(32076, 32184, 7, 1926, protect=True)  # Alchemy water basin
    wb.add_item(32077, 32186, 7, 3675, protect=True)  # Exotic orchid specimen
    wb.add_item(32075, 32183, 7, 2644, protect=True)  # Purple tapestry

    # Arcane Sanctum (Archmage Zephyra: 32083, 32187, 7)
    wb.build_room(
        32080, 32183, 32088, 32191, 7,
        wall_base=W_STONE, floor_id=G_MARBLE_BLACK,
        doors=[(32083, 32191, None)],
        roof="flat",
    )
    wb.add_item(32081, 32186, 7, 2326, protect=True)
    wb.add_item(32082, 32186, 7, 2327, protect=True)
    wb.add_item(32081, 32184, 7, 2435, protect=True)
    wb.add_item(32083, 32184, 7, 2315, protect=True)
    wb.add_item(32083, 32184, 7, 3155, protect=True)  # Sudden death rune on display
    wb.add_item(32085, 32184, 7, 2315, protect=True)
    wb.add_item(32085, 32184, 7, 3071, protect=True)  # Wand of inferno on display
    wb.add_item(32087, 32185, 7, 2110, protect=True)  # Arcane coal basin
    wb.add_item(32084, 32183, 7, 2644, protect=True)

    # 8. Luxury & Craft Row:
    # Royal Lapidary (Jeweler Cassian: 32114, 32187, 7)
    wb.build_room(
        32110, 32183, 32118, 32191, 7,
        wall_base=W_BRICK, floor_id=G_MARBLE_WHITE,
        doors=[(32114, 32191, None)],
        roof="flat",
    )
    wb.add_item(32112, 32186, 7, 2326, protect=True)
    wb.add_item(32113, 32186, 7, 2323, protect=True)
    wb.add_item(32115, 32186, 7, 2327, protect=True)
    wb.add_item(32112, 32184, 7, 2315, protect=True)
    wb.add_item(32112, 32184, 7, 3029, protect=True)  # Small sapphire display
    wb.add_item(32114, 32184, 7, 2315, protect=True)
    wb.add_item(32114, 32184, 7, 3030, protect=True)  # Small ruby display
    wb.add_item(32116, 32184, 7, 2315, protect=True)
    wb.add_item(32116, 32184, 7, 3006, protect=True)  # Ring of the skies display
    wb.add_item(32113, 32183, 7, 2650, protect=True)  # Yellow gold tapestry

    # Oakwright Furnishings (Isolde Oakwright: 32125, 32187, 7)
    wb.build_room(
        32121, 32183, 32129, 32191, 7,
        wall_base=W_FRAME, floor_id=G_WOOD,
        doors=[(32125, 32191, None)],
        roof="tiled",
    )
    wb.add_item(32122, 32185, 7, 2315, protect=True)
    wb.add_item(32123, 32185, 7, 2374, protect=True)  # Red cushioned chair
    wb.add_item(32127, 32185, 7, 2431, protect=True)  # Fine drawers
    wb.add_item(32128, 32185, 7, 2445, protect=True)  # Pendulum clock
    wb.add_item(32127, 32188, 7, 5086, protect=True)  # Furniture kit

    # 9. The Golden Gryphon Tavern (Innkeeper Barnabas: 32079, 32215, 7)
    # Partitioned into cozy common room + kitchen/pantry on the West side + Z=6 Tiled Roof!
    wb.build_room(
        32073, 32211, 32086, 32218, 7,
        wall_base=W_FRAME, floor_id=G_WOOD,
        doors=[(32079, 32218, None), (32086, 32215, None)],
        roof="tiled",
    )
    # Internal partition separating kitchen/storage (X=32073..32076) from common room (X=32077..32086)
    wb.partition_v(32076, 32211, 32218, 7, wall_base=W_FRAME, door_y=32215, door_id=1630)
    # Kitchen (X=32074..32075)
    wb.add_item(32074, 32212, 7, 2525, protect=True)  # Beer cask
    wb.add_item(32075, 32212, 7, 2522, protect=True)  # Wine cask
    wb.add_item(32074, 32214, 7, 2319, protect=True)  # Prep table
    wb.add_item(32074, 32214, 7, 3582, protect=True)  # Fresh ham on prep table
    wb.add_item(32074, 32217, 7, 2523, protect=True)  # Flour barrel
    # Common room bar counter around Barnabas (32079, 32215, 7)
    wb.add_item(32077, 32214, 7, 2326, protect=True)
    wb.add_item(32078, 32214, 7, 2323, protect=True)
    wb.add_item(32079, 32214, 7, 2323, protect=True)
    wb.add_item(32079, 32214, 7, 2880, protect=True)  # Mug on bar
    wb.add_item(32080, 32214, 7, 2327, protect=True)
    # Tavern dining tables & chairs
    for tx, ty in [(32082, 32213), (32084, 32213), (32083, 32216)]:
        wb.add_item(tx, ty, 7, 2319, protect=True)
        wb.add_item(tx, ty, 7, 2918, protect=True)    # Lit candlestick on table
        wb.add_item(tx - 1, ty, 7, 2359, protect=True)
        wb.add_item(tx + 1, ty, 7, 2358, protect=True)
    wb.add_item(32078, 32211, 7, 2597, protect=True)  # Tavern menu blackboard (horizontal wall)
    wb.add_item(32081, 32211, 7, 2910, protect=True)  # Lit wall lamp
    wb.add_item(32084, 32211, 7, 2656, protect=True)  # Red tapestry
    wb.add_sign(32080, 32219, 7, "The Golden Gryphon Tavern - Innkeeper Barnabas (Hot Food, Ale & Rumors)", sign_id=2015)

    # 10. Western Windmill, Bakery & Fenced Wheat Fields (Mira Harvestsong: 32062, 32215, 7)
    wb.build_room(
        32058, 32211, 32066, 32218, 7,
        wall_base=W_FRAME, floor_id=G_WOOD,
        doors=[(32062, 32218, None), (32066, 32215, None)],
        roof="tiled",
    )
    wb.add_item(32060, 32213, 7, 1943, protect=True)  # Millstone NW
    wb.add_item(32061, 32213, 7, 1944, protect=True)  # Millstone NE
    wb.add_item(32060, 32214, 7, 1945, protect=True)  # Millstone SW
    wb.add_item(32061, 32214, 7, 1946, protect=True)  # Millstone SE
    wb.add_item(32064, 32213, 7, 2319, protect=True)  # Bakery table
    wb.add_item(32064, 32213, 7, 3600, protect=True)  # Fresh loaf of bread
    wb.add_item(32065, 32213, 7, 2524, protect=True)  # Water trough
    # Fenced Golden Wheat Patch south-west of Windmill (32055..32057, 32212..32218)
    wb.fill_rect_ground(32055, 32212, 32057, 32218, 7, G_SOIL, protect=True)
    for wy in range(32213, 32218):
        for wx in (32056, 32057):
            wb.add_item(wx, wy, 7, 3653, protect=True)  # Tall golden wheat
    wb.build_fence_rect(32055, 32212, 32057, 32218, 7, openings=[(32057, 32215)])

    # 11. Western Tannery & Novice Outfitter (Garrett: 32062, 32203, 7)
    wb.build_room(
        32058, 32198, 32066, 32205, 7,
        wall_base=W_FRAME, floor_id=G_WOOD,
        doors=[(32062, 32205, None), (32066, 32202, None)],
        roof="tiled",
    )
    wb.add_item(32060, 32201, 7, 2326, protect=True)
    wb.add_item(32061, 32201, 7, 2327, protect=True)
    wb.add_item(32064, 32200, 7, 2520, protect=True)  # Tanning vat
    wb.add_item(32065, 32200, 7, 2523, protect=True)  # Hide barrel
    wb.add_item(32060, 32199, 7, 2315, protect=True)
    wb.add_item(32060, 32199, 7, 3361, protect=True)  # Leather armor on display

    # 12. Espgard Citadel (Grandmaster Valerius: 32114, 32175, 7 | Captain Elowen: 32125, 32175, 7)
    # Partitioned into Knight Warhall (West) & Paladin Archery Hall (East) + Z=6 Battlement Terrace!
    wb.build_room(
        32110, 32170, 32129, 32179, 7,
        wall_base=W_STONE, floor_id=G_STONE_FLOOR,
        doors=[(32114, 32179, None), (32125, 32179, None)],
        roof="terrace",
    )
    wb.partition_v(32119, 32170, 32179, 7, wall_base=W_STONE, door_y=32175, door_id=1630)
    wb.add_item(32112, 32173, 7, 2027, protect=True)  # Hero statue in Knight hall
    wb.add_item(32116, 32173, 7, 2110, protect=True)  # Lit coal basin
    wb.add_item(32123, 32173, 7, 2106, protect=True)  # Huntress statue in Paladin hall
    wb.add_item(32127, 32173, 7, 2110, protect=True)  # Lit coal basin
    wb.add_item(32114, 32170, 7, 2656, protect=True)  # Red war banner
    wb.add_item(32125, 32170, 7, 2647, protect=True)  # Green ranger banner

    # 13. Academy of Lore (Magister Solarius: 32074, 32175, 7 | Archdruid Thalindra: 32083, 32175, 7 | Cornelius: 32078, 32175, 6)
    wb.build_room(
        32070, 32170, 32088, 32179, 7,
        wall_base=W_STONE, floor_id=G_MARBLE_WHITE,
        doors=[(32074, 32179, None), (32083, 32179, None)],
    )
    wb.partition_v(32079, 32170, 32179, 7, wall_base=W_STONE, door_y=32175, door_id=1630)
    # Sorcerer wing (West) & Druid wing (East)
    for bx in (32072, 32076, 32081, 32085):
        wb.add_item(bx, 32172, 7, 2435, protect=True)  # Arcane bookcases
    wb.add_item(32073, 32174, 7, 2110, protect=True)  # Sorcerer brazier
    wb.add_item(32084, 32174, 7, 1926, protect=True)  # Druid spring basin
    wb.add_item(32086, 32174, 7, 3657, protect=True)  # Heaven blossom

    # Academy 2nd Floor Archive (Z=6) for Chronicler Cornelius (32078, 32175, 6) + Z=5 Tiled Roof!
    wb.build_room(32070, 32170, 32088, 32179, 6, wall_base=W_STONE, floor_id=G_WOOD, roof="tiled")
    wb.link_stairs(32078, 32172, 6, down_id=428, up_id=1947, top_floor=G_WOOD, bot_floor=G_MARBLE_WHITE)
    for bx in (32072, 32074, 32082, 32084, 32086):
        wb.add_item(bx, 32172, 6, 2435, protect=True)
    wb.add_item(32075, 32175, 6, 2319, protect=True)
    wb.add_item(32075, 32175, 6, 2912, protect=True)  # Lit candelabrum on scholar desk
    wb.add_item(32076, 32175, 6, 2359, protect=True)

    # 14. All 15 Buyable Player Houses & Guildhalls (matching houses.dat exactly, with varied Thais/Rookgaard architecture!)
    houses = [
        (2001, (32072, 32221, 32077, 32225), (32074, 32221), W_FRAME, "tiled"),
        (2002, (32079, 32221, 32084, 32225), (32081, 32221), W_BRICK, "tiled"),
        (2003, (32086, 32221, 32091, 32225), (32088, 32221), W_STONE, "terrace"),
        (2004, (32104, 32221, 32109, 32225), (32106, 32221), W_STONE, "terrace"),
        (2005, (32111, 32221, 32116, 32225), (32113, 32221), W_BRICK, "tiled"),
        (2006, (32118, 32221, 32123, 32225), (32120, 32221), W_FRAME, "tiled"),
        (2007, (32072, 32233, 32078, 32238), (32075, 32233), W_BRICK, "tiled"),
        (2008, (32080, 32233, 32086, 32238), (32083, 32233), W_FRAME, "flat"),
        (2009, (32088, 32233, 32094, 32238), (32091, 32233), W_BRICK, "tiled"),
        (2010, (32104, 32233, 32110, 32238), (32107, 32233), W_BRICK, "tiled"),
        (2011, (32112, 32233, 32118, 32238), (32115, 32233), W_FRAME, "flat"),
        (2012, (32120, 32233, 32127, 32239), (32123, 32233), W_STONE, "terrace"),
        (2013, (32058, 32221, 32066, 32226), (32062, 32221), W_STONE, "terrace"),
        (2014, (32128, 32221, 32134, 32226), (32131, 32221), W_STONE, "terrace"),
        (2015, (32129, 32233, 32135, 32238), (32132, 32233), W_FRAME, "tiled"),
    ]
    for hid, (hx1, hy1, hx2, hy2), (dx, dy), wstyle, rstyle in houses:
        is_horiz_door = (dy == hy1 or dy == hy2)
        door_id = 1640 if is_horiz_door else 1638
        fl_id = G_STONE_FLOOR if wstyle == W_STONE else G_WOOD
        wb.build_room(hx1, hy1, hx2, hy2, 7, wall_base=wstyle, floor_id=fl_id,
                      doors=[(dx, dy, door_id)], roof=rstyle)
        # Furnish each house with a bed (2487+2488), carpet (2585), table+candlestick, chair, drawers & tapestry
        wb.add_item(dx, dy + 1, 7, 2585, protect=True)         # Welcome carpet inside door
        wb.add_item(hx2 - 1, hy2 - 2, 7, 2487, protect=True)   # Bed head
        wb.add_item(hx2 - 1, hy2 - 1, 7, 2488, protect=True)   # Bed foot
        wb.add_item(hx1 + 1, hy2 - 1, 7, 2319, protect=True)   # Small table
        wb.add_item(hx1 + 1, hy2 - 1, 7, 2918, protect=True)   # Lit candlestick
        wb.add_item(hx1 + 2, hy2 - 1, 7, 2359, protect=True)   # Wooden chair
        wb.add_item(hx1 + 1, hy1 + 1, 7, 2431, protect=True)   # Drawers
        wb.add_item(hx2 - 1, hy1, 7, 2656 if hid % 2 else 2647, protect=True)
        # On terrace-roofed stone townhouses, add a cozy rooftop brazier / garden flower box on Z=6!
        if rstyle == "terrace":
            wb.add_item(hx1 + 2, hy1 + 2, 6, 2110 if hid % 2 else 2981, protect=True)

    # Cozy flower & tree alleys, narrow 1-tile dirt footpaths, and fenced backyards between residential houses
    wb.draw_road(32072, 32228, 32126, 32228, 7, width=0, ground_id=G_DIRT)  # Narrow 1-tile backyard garden trail
    wb.draw_road(32078, 32220, 32078, 32232, 7, width=0, ground_id=G_DIRT)  # Narrow 1-tile North-South alley W
    wb.draw_road(32110, 32220, 32110, 32232, 7, width=0, ground_id=G_DIRT)  # Narrow 1-tile North-South alley E
    wb.build_fence_rect(32071, 32226, 32092, 32230, 7, openings=[(32074, 32226), (32078, 32226), (32078, 32230), (32081, 32226), (32088, 32226), (32092, 32228)])
    wb.build_fence_rect(32103, 32226, 32124, 32230, 7, openings=[(32103, 32228), (32106, 32226), (32110, 32226), (32110, 32230), (32113, 32226), (32120, 32226)])
    for ax in (32085, 32117, 32079, 32087, 32111, 32119, 32128):
        for ay in (32222, 32224, 32227, 32229, 32235, 32237):
            if wb.get_ground(ax, ay, 7) >= G_GRASS_BASE and not wb.items[7].get((ax, ay)):
                wb.add_item(ax, ay, 7, 3654 if (ax + ay) % 2 == 0 else 3618, protect=True)

    # Fenced Herb Garden behind Botanical Conservatory (32070..32078, 32180..32182)
    wb.fill_rect_ground(32071, 32180, 32077, 32182, 7, G_SOIL, protect=True)
    wb.build_fence_rect(32070, 32180, 32078, 32182, 7, openings=[(32074, 32180)])
    for hx in (32072, 32074, 32076):
        wb.add_item(hx, 32181, 7, 3654 if hx % 4 == 0 else 3667, protect=True)

    # Fenced Blacksmith Yard behind Ironhand Forge (32110..32118, 32192..32195)
    wb.fill_rect_ground(32111, 32192, 32117, 32195, 7, G_ROCK_SOIL, protect=True)
    wb.build_fence_rect(32110, 32192, 32118, 32195, 7, openings=[(32114, 32192)])
    wb.add_pointed_boulder(32112, 32194, 7, protect=True)
    wb.add_item(32116, 32193, 7, 2471, protect=True)
    wb.add_item(32117, 32193, 7, 2523, protect=True)

    # Rookgaard-style 3D Rocky Hills with Walkable Stone Ramps right inside Espgard City!
    wb.build_mountain_outcrop(32061, 32175, 3, 2, 7, ramp_dir="S")
    wb.add_item(32061, 32174, 6, 2109, protect=True)  # Lookout streetlamp on NW city hill (Z=6)
    wb.build_mountain_outcrop(32135, 32175, 2, 2, 7, ramp_dir="S")
    wb.add_item(32135, 32174, 6, 2110, protect=True)  # Watch brazier on NE city hill (Z=6)
    wb.build_mountain_outcrop(32060, 32238, 2, 2, 7, ramp_dir="N")

    # 15. Espgard Royal Harbor & Galleon (Captain Thorne: 32148, 32222, 7)
    build_royal_galleon(wb)

    # 16. Southern River Ferry Dock & Canal Quay (Ferryman Finnick: 32068, 32234, 7)
    wb.fill_rect_ground(32066, 32231, 32070, 32237, 7, G_WOOD, protect=True)
    for y in range(32231, 32238):
        for x in range(32066, 32071):
            wb.clear_tile_items(x, y, 7, protect=True)
        # Stone quay border along the canal edge at X=32065
        wb.add_item(32065, y, 7, 441, protect=True)
    wb.add_item(32067, 32232, 7, 2109, protect=True)  # Dock streetlamp
    wb.add_item(32067, 32236, 7, 2523, protect=True)  # Dock barrel
    wb.add_item(32069, 32236, 7, 2471, protect=True)  # Dock crate
    wb.add_sign(32070, 32232, 7, "Southern River Ferry - Ferryman Finnick (Free Boat to Rookhaven & Corsair Cove)")


def build_city_underworld(wb: WorldBuilder):
    """Build Hunting Places #1 to #15 directly beneath Espgard City across Z=8..12."""
    print("  [world] Building 15 interconnected underground dungeons beneath Espgard City (Z=8..12)...")

    for z in range(8, 13):
        wb.fill_rect_ground(32030, 32150, 32165, 32265, z, G_EARTH)

    # Z=8: #1 Central Rat Sewers, #2 Eastern Bug Cisterns, #3 Western Spider Cellars, #5 Smuggler's Undercroft
    wb.carve_cave_chamber(32097, 32212, 16, 12, 8, G_CAVE_DIRT)
    wb.carve_cave_tunnel(32080, 32212, 32120, 32212, 8, radius=1)
    wb.carve_cave_tunnel(32097, 32192, 32097, 32232, 8, radius=1)
    # Rookgaard-style underground sewer stream with wooden plank bridges!
    for wx in range(32091, 32104):
        if wx not in (32094, 32097, 32102):
            wb.set_ground(wx, 32215, 8, G_WATER_SHALLOW + (wx % 6))
        else:
            wb.set_ground(wx, 32215, 8, G_BRIDGE_WOOD)
    wb.link_sewer_grate(32094, 32212, 7)
    wb.link_sewer_grate(32097, 32220, 7)
    wb.link_sewer_grate(32102, 32212, 7)
    wb.add_spawn(21, 32097, 32206, 8, radius=4, count=1, regen=60)
    for sx, sy in [(32088, 32212), (32106, 32212), (32097, 32203), (32097, 32226), (32086, 32208), (32108, 32216)]:
        wb.add_spawn(21, sx, sy, 8, radius=4, count=1, regen=60)
        wb.add_spawn(56, sx + 2, sy, 8, radius=4, count=1, regen=75)
    wb.add_quest_chest(32097, 32194, 8, 101, "3411, 3286, 3031 Amount=50")

    # #2 Eastern Bug & Spider Cisterns (X=32125, Y=32212, Z=8)
    wb.carve_cave_chamber(32125, 32212, 14, 14, 8, G_CAVE_MUD)
    wb.carve_cave_tunnel(32107, 32212, 32125, 32212, 8, radius=1)
    wb.carve_cave_tunnel(32107, 32205, 32125, 32204, 8, radius=1)
    wb.link_sewer_grate(32120, 32206, 7)
    for sx, sy in [(32118, 32212), (32128, 32208), (32124, 32216), (32132, 32214), (32118, 32218)]:
        wb.add_spawn(45, sx, sy, 8, radius=4, count=1, regen=65)
        wb.add_spawn(30, sx, sy + 2, 8, radius=4, count=1, regen=65)
    wb.add_quest_chest(32135, 32212, 8, 102, "3352, 3378, 3003")

    # #3 Western Poison Spider & Snake Cellars (X=32068, Y=32212, Z=8)
    wb.carve_cave_chamber(32068, 32212, 14, 14, 8, G_CAVE_DIRT)
    wb.carve_cave_tunnel(32068, 32212, 32087, 32212, 8, radius=1)
    wb.carve_cave_tunnel(32068, 32204, 32087, 32204, 8, radius=1)
    wb.link_sewer_grate(32070, 32206, 7)
    for sx, sy in [(32060, 32208), (32076, 32212), (32066, 32216), (32074, 32218), (32060, 32215)]:
        wb.add_spawn(36, sx, sy, 8, radius=4, count=1, regen=70)
        wb.add_spawn(28, sx + 2, sy, 8, radius=4, count=1, regen=65)
        wb.add_spawn(44, sx, sy - 2, 8, radius=4, count=1, regen=75)
    wb.add_quest_chest(32056, 32212, 8, 103, "3153 Amount=3, 3358, 3273")

    # #5 Smuggler's Undercroft (North-West under Tavern: X=32075, Y=32185, Z=8)
    wb.carve_cave_chamber(32075, 32185, 14, 10, 8, G_STONE_FLOOR)
    wb.carve_cave_tunnel(32075, 32185, 32097, 32195, 8, radius=1)
    wb.carve_cave_tunnel(32068, 32204, 32075, 32193, 8, radius=1)
    wb.add_item(32074, 32183, 8, 1998, protect=True)  # Smuggler campfire
    wb.add_item(32076, 32182, 8, 2523, protect=True)  # Contraband barrel
    wb.add_item(32077, 32182, 8, 2471, protect=True)  # Contraband crate
    for sx, sy in [(32070, 32182), (32078, 32184), (32074, 32189), (32082, 32186)]:
        wb.add_spawn(202, sx, sy, 8, radius=4, count=1, regen=70)
        wb.add_spawn(201, sx + 2, sy, 8, radius=4, count=1, regen=75)
    wb.add_quest_chest(32065, 32185, 8, 104, "3285, 3425, 3031 Amount=100")

    # Z=9: #4 Deep Sewer Boss Lair, #6 Forgotten Ossuary, #7 Rotworm Burrows, #11 Abandoned Dwarven Shafts
    wb.carve_cave_chamber(32097, 32212, 14, 12, 9, G_CAVE_MUD)
    wb.link_stairs(32097, 32200, 8)
    wb.add_spawn(220, 32097, 32214, 9, radius=4, count=1, regen=180)
    for sx, sy in [(32091, 32210), (32103, 32210), (32093, 32216), (32101, 32216)]:
        wb.add_spawn(56, sx, sy, 9, radius=4, count=1, regen=65)
        wb.add_spawn(19, sx, sy + 2, 9, radius=3, count=1, regen=80)
    wb.add_quest_chest(32097, 32222, 9, 105, "3271, 3359, 3097")

    # #6 Forgotten Ossuary (X=32125, Y=32195, Z=9)
    wb.carve_cave_chamber(32125, 32195, 15, 12, 9, G_STONE_FLOOR)
    wb.carve_cave_tunnel(32097, 32212, 32125, 32195, 9, radius=1)
    wb.carve_cave_tunnel(32125, 32212, 32125, 32195, 9, radius=1)
    wb.link_cave_hole(32125, 32212, 8)
    wb.add_item(32123, 32194, 9, 2474, protect=True)  # Coffin North half
    wb.add_item(32123, 32195, 9, 2475, protect=True)  # Coffin South half
    wb.add_item(32127, 32194, 9, 2110, protect=True)  # Crypt brazier
    for sx, sy in [(32118, 32192), (32126, 32192), (32132, 32196), (32122, 32200), (32128, 32200)]:
        wb.add_spawn(33, sx, sy, 9, radius=4, count=1, regen=65)
        wb.add_spawn(18, sx + 2, sy, 9, radius=4, count=1, regen=75)
    wb.add_quest_chest(32136, 32195, 9, 106, "3353, 3377, 3282")

    # #7 Rotworm Burrows (X=32068, Y=32220, Z=9)
    wb.carve_cave_chamber(32068, 32220, 15, 12, 9, G_CAVE_DIRT)
    wb.carve_cave_tunnel(32068, 32220, 32097, 32212, 9, radius=1)
    wb.link_cave_hole(32068, 32212, 8)
    for sx, sy in [(32060, 32216), (32068, 32218), (32074, 32220), (32064, 32224), (32072, 32224)]:
        wb.add_spawn(26, sx, sy, 9, radius=4, count=1, regen=65)
        wb.add_spawn(112, sx + 2, sy, 9, radius=4, count=1, regen=70)
    wb.add_quest_chest(32056, 32220, 9, 107, "3305, 3372, 3052")

    # #11 Abandoned Dwarven Shafts (X=32075, Y=32180, Z=9)
    wb.carve_cave_chamber(32075, 32180, 14, 11, 9, G_CAVE_DIRT)
    wb.carve_cave_tunnel(32075, 32180, 32097, 32212, 9, radius=1)
    wb.carve_cave_tunnel(32068, 32220, 32075, 32180, 9, radius=1)
    wb.link_stairs(32075, 32180, 8)
    wb.add_item(32073, 32179, 9, 3458, protect=True)  # Dwarven anvil
    for sx, sy in [(32068, 32177), (32080, 32175), (32082, 32182), (32072, 32185)]:
        wb.add_spawn(69, sx, sy, 9, radius=4, count=1, regen=65)
        wb.add_spawn(71, sx + 2, sy, 9, radius=4, count=1, regen=75)

    # Z=10: #8 Ghoul Catacombs, #9 Vampire Crypt, #10 Beholder Eye Lab
    wb.carve_cave_chamber(32097, 32212, 16, 12, 10, G_STONE_FLOOR)
    wb.link_stairs(32097, 32208, 9)
    for sx, sy in [(32088, 32208), (32104, 32208), (32092, 32216), (32102, 32216), (32097, 32220)]:
        wb.add_spawn(18, sx, sy, 10, radius=4, count=1, regen=70)
        wb.add_spawn(100, sx + 2, sy, 10, radius=4, count=1, regen=75)
        wb.add_spawn(65, sx, sy - 2, 10, radius=4, count=1, regen=80)
    wb.add_quest_chest(32097, 32223, 10, 108, "3351, 3357, 3413")

    # #9 Vampire Crypt (X=32128, Y=32205, Z=10)
    wb.carve_cave_chamber(32128, 32205, 14, 12, 10, G_MARBLE_BLACK)
    wb.carve_cave_tunnel(32097, 32212, 32128, 32205, 10, radius=1, floor_id=G_STONE_FLOOR)
    wb.add_item(32127, 32204, 10, 2474, protect=True)  # Vampire coffin North half
    wb.add_item(32127, 32205, 10, 2475, protect=True)  # Vampire coffin South half
    wb.add_item(32129, 32204, 10, 2912, protect=True)  # Lit candelabrum
    for sx, sy in [(32122, 32201), (32132, 32201), (32125, 32209), (32134, 32209)]:
        wb.add_spawn(68, sx, sy, 10, radius=4, count=1, regen=85)
        wb.add_spawn(48, sx + 2, sy, 10, radius=4, count=1, regen=75)
        wb.add_spawn(72, sx, sy + 2, 10, radius=4, count=1, regen=75)
    wb.add_quest_chest(32138, 32205, 10, 109, "3434, 3373, 3027 Amount=5")

    # #10 Beholder Eye Lab (X=32068, Y=32205, Z=10)
    wb.carve_cave_chamber(32068, 32205, 14, 12, 10, G_CAVE_MUD)
    wb.carve_cave_tunnel(32068, 32205, 32097, 32212, 10, radius=1)
    for sx, sy in [(32060, 32201), (32072, 32201), (32064, 32209), (32074, 32209)]:
        wb.add_spawn(17, sx, sy, 10, radius=4, count=1, regen=75)
        wb.add_spawn(108, sx + 2, sy, 10, radius=4, count=1, regen=95)
    wb.add_quest_chest(32056, 32205, 10, 110, "3418, 3073, 3059")

    # Z=11: #13 Dark Cultist Sanctum, #12 Deep Dwarven Forge, #14 Demon Skeleton Vault
    wb.carve_cave_chamber(32097, 32212, 16, 12, 11, G_MARBLE_BLACK)
    wb.link_stairs(32097, 32204, 10)
    wb.add_item(32095, 32214, 11, 2110, protect=True)
    wb.add_item(32099, 32214, 11, 2110, protect=True)
    wb.add_spawn(223, 32097, 32216, 11, radius=4, count=1, regen=240)
    for sx, sy in [(32089, 32209), (32105, 32209), (32091, 32217), (32103, 32217)]:
        wb.add_spawn(9, sx, sy, 11, radius=4, count=1, regen=85)
        wb.add_spawn(58, sx + 2, sy, 11, radius=4, count=1, regen=80)
        wb.add_spawn(57, sx, sy - 2, 11, radius=4, count=1, regen=75)
    wb.add_quest_chest(32097, 32222, 11, 111, "3324, 3567, 3079")

    # #12 Deep Dwarven Forge (X=32068, Y=32212, Z=11)
    wb.carve_cave_chamber(32068, 32212, 14, 12, 11, G_CAVE_DIRT)
    wb.carve_cave_tunnel(32068, 32212, 32097, 32212, 11, radius=1)
    for sx, sy in [(32060, 32208), (32072, 32208), (32064, 32216), (32074, 32216)]:
        wb.add_spawn(70, sx, sy, 11, radius=4, count=1, regen=75)
        wb.add_spawn(66, sx + 2, sy, 11, radius=4, count=1, regen=85)
        wb.add_spawn(67, sx, sy + 2, 11, radius=4, count=1, regen=80)
    wb.add_quest_chest(32056, 32212, 11, 112, "3275, 3279, 3370")

    # #14 Demon Skeleton Vault (X=32128, Y=32212, Z=11)
    wb.carve_cave_chamber(32128, 32212, 14, 12, 11, G_STONE_FLOOR)
    wb.carve_cave_tunnel(32097, 32212, 32128, 32212, 11, radius=1)
    for sx, sy in [(32122, 32208), (32132, 32208), (32124, 32216), (32134, 32216)]:
        wb.add_spawn(37, sx, sy, 11, radius=4, count=1, regen=80)
        wb.add_spawn(40, sx + 2, sy, 11, radius=4, count=1, regen=75)
        wb.add_spawn(101, sx, sy + 2, 11, radius=4, count=1, regen=85)
    wb.add_quest_chest(32138, 32212, 11, 113, "3415, 3280, 3371")

    # Z=12: #15 Abyssal Core Beneath Espgard
    wb.carve_cave_chamber(32097, 32212, 18, 14, 12, G_STONE_FLOOR)
    wb.link_stairs(32097, 32202, 11)
    wb.add_item(32094, 32212, 12, 5074, protect=True)  # Lava fountain W
    wb.add_item(32100, 32212, 12, 5074, protect=True)  # Lava fountain E
    for sx, sy in [(32088, 32208), (32106, 32208), (32090, 32216), (32104, 32216), (32097, 32214)]:
        wb.add_spawn(208, sx, sy, 12, radius=4, count=1, regen=120)
        wb.add_spawn(99, sx + 2, sy, 12, radius=4, count=1, regen=95)
        wb.add_spawn(55, sx - 2, sy, 12, radius=4, count=1, regen=110)
        wb.add_spawn(35, sx, sy + 2, 12, radius=4, count=1, regen=150)
    wb.add_quest_chest(32097, 32224, 12, 114, "3381, 3382, 3419, 3057")


def build_regional_hunting_grounds(wb: WorldBuilder, rng: random.Random):
    """Build Hunting Grounds #16 through #60 across the North, East, South, and West regions
    with authentic bridges, 3D mountains, camps, crypts, pyramids, and multi-floor dungeons.
    """
    print("  [world] Building 45 regional hunting places (#16-#60) across North, East, South & West biomes...")

    # Regional Dirt Roads from the 4 City Gates
    wb.draw_road(32097, 32165, 32097, 32010, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(32097, 32120, 32020, 32100, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(32097, 32120, 32180, 32100, 7, width=1, ground_id=G_DIRT)

    wb.draw_road(32140, 32206, 32280, 32206, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(32200, 32206, 32250, 32280, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(32200, 32206, 32250, 32140, 7, width=1, ground_id=G_DIRT)

    wb.draw_road(32097, 32245, 32097, 32390, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(32097, 32345, 32134, 32345, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(32097, 32345, 32055, 32365, 7, width=1, ground_id=G_DIRT)

    wb.draw_road(32054, 32206, 31900, 32206, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(32020, 32206, 32020, 32245, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(31960, 32206, 31940, 32120, 7, width=1, ground_id=G_DIRT)
    wb.draw_road(31960, 32206, 31940, 32300, 7, width=1, ground_id=G_DIRT)

    # Authentic Bridges aligned to the exact water coordinates!
    # 1. South Road Bridge across the Southern Winding River (X=32096..32098)
    for x in range(32096, 32099):
        ry = southern_river_y(x)
        for y in range(ry - 3, ry + 4):
            wb.set_ground(x, y, 7, G_BRIDGE_WOOD)
            wb.clear_tile_items(x, y, 7, protect=True)

    # 2. Rookhaven Novice Island North Moat Bridge (X=32019..32021, Y=32215..32222)
    for y in range(32215, 32223):
        for x in range(32019, 32022):
            wb.set_ground(x, y, 7, G_BRIDGE_WOOD)
            wb.clear_tile_items(x, y, 7, protect=True)

    # Rookhaven Novice Island (32020, 32242): 3D rocky hill with walkable ramp, fenced pasture & narrow dirt trails
    wb.build_mountain_outcrop(32009, 32234, 3, 2, 7, ramp_dir="E")
    wb.build_fence_rect(32027, 32232, 32033, 32238, 7, openings=[(32027, 32235), (32030, 32238)])
    wb.draw_road(32020, 32230, 32027, 32235, 7, width=0, ground_id=G_DIRT)
    wb.draw_road(32020, 32230, 32014, 32234, 7, width=0, ground_id=G_DIRT)

    # 3. Western River Crossing Bridge (X=32019..32021)
    for x in range(32019, 32022):
        ry = southern_river_y(x)
        for y in range(ry - 3, ry + 4):
            wb.set_ground(x, y, 7, G_BRIDGE_WOOD)
            wb.clear_tile_items(x, y, 7, protect=True)

    # Frontier Outposts for NPCs #25-#28
    # Frostpeak Port Dock (32096, 32010, 7)
    wb.fill_rect_ground(32092, 32006, 32100, 32014, 7, G_WOOD, protect=True)
    wb.add_item(32093, 32007, 7, 2109, protect=True)
    wb.add_item(32099, 32007, 7, 2523, protect=True)
    # Tiquanda Jungle Pier (32250, 32260, 7)
    wb.fill_rect_ground(32246, 32256, 32254, 32264, 7, G_WOOD, protect=True)
    wb.add_item(32247, 32257, 7, 5030, protect=True)  # Bamboo lamp
    # Western Frontier Outpost (Outpost Master Borin: 31960, 32195, 7)
    wb.build_room(31955, 32191, 31965, 32199, 7, wall_base=W_STONE, floor_id=G_WOOD,
                  doors=[(31960, 32199, None)], roof="tiled")
    wb.add_item(31958, 32194, 7, 2326, protect=True)
    wb.add_item(31959, 32194, 7, 2327, protect=True)
    wb.add_item(31963, 32193, 7, 3458, protect=True)  # Outpost anvil
    wb.add_item(31957, 32193, 7, 2471, protect=True)
    wb.add_sign(31960, 32201, 7, "Western Frontier Outpost - Master Borin (Loot Trader & Caravan to Espgard)")
    # Southern Oasis Outpost (Nomad Trader Zahra: 32135, 32345, 7)
    wb.fill_disc_ground(32145, 32345, 5, 7, G_WATER_SHALLOW, protect=True)
    wb.build_room(32130, 32341, 32138, 32349, 7, wall_base=W_SANDSTONE, floor_id=G_SANDSTONE,
                  doors=[(32135, 32349, None)], roof="flat")
    wb.add_item(32133, 32344, 7, 2326, protect=True)
    wb.add_item(32134, 32344, 7, 2327, protect=True)
    wb.add_item(32132, 32342, 7, 2585, protect=True)  # Oriental carpet
    wb.add_sign(32135, 32350, 7, "Sunscorch Oasis - Nomad Zahra (Desert Trader & Caravan to Espgard)")

    # 4. Rookgaard-Style North Stream Gorge, Elevated Z=6 Cliff Bridge & Ruined Watchtower (Y=32135..32157)
    # Carve a winding 3-tile-wide northern stream (Y=32150..32152, X=32064..32126) with a road bridge at X=32096..32098
    for x in range(32064, 32127):
        sy_off = int(round(math.sin(x / 9.0)))
        for dy in (-1, 0, 1):
            wy = 32151 + sy_off + dy
            wb.set_ground(x, wy, 7, G_WATER_SHALLOW + ((x + wy) % 6))
            wb.protected[7].add((x, wy))
    # Main North Road wooden bridge over the stream (X=32096..32098)
    for x in range(32096, 32099):
        sy_off = int(round(math.sin(x / 9.0)))
        for dy in range(-2, 3):
            wy = 32151 + sy_off + dy
            wb.set_ground(x, wy, 7, G_BRIDGE_WOOD)
            wb.clear_tile_items(x, wy, 7, protect=True)
    # Two 3D rocky cliffs flanking the stream at X=32076 (North cliff at Y=32144, South cliff at Y=32157)
    # linked across the water on Z=6 by a Rookgaard-style Elevated Z=6 Wooden Bridge (1771)!
    wb.build_mountain_outcrop(32076, 32144, 3, 2, 7, ramp_dir="S")
    wb.build_mountain_outcrop(32076, 32157, 3, 2, 7, ramp_dir="N")
    for y in range(32147, 32155):
        for x in (32075, 32076):
            wb.set_ground(x, y, 6, G_BRIDGE_WOOD)
            wb.clear_tile_items(x, y, 6, protect=True)

    # Helper to build a rich, themed surface + multi-floor 3D dungeon hunting site
    def build_hunting_site(cx, cy, surface_races, z8_races=None, z9_races=None,
                           quest_id=None, quest_loot=None, wall_style=None, floor_id=G_CAVE_DIRT):
        site_ground = wb.get_ground(cx, cy, 7)
        is_desert_site = site_ground == G_SAND or (cy - 32206 > 85 and -45 < cx - 32097 < 125)
        is_snow_site = site_ground == G_SNOW or (cy - 32206 < -150 and -95 < cx - 32097 < 58)
        offsets = [
            (-11, -11), (0, -11), (11, -11),
            (-11, -4), (-5, -5), (5, -5), (11, -4),
            (-9, 0), (0, 0), (9, 0),
            (-11, 6), (-5, 6), (5, 6), (11, 6),
            (-8, 11), (8, 11),
        ]
        for idx, (ox, oy) in enumerate(offsets):
            race = surface_races[idx % len(surface_races)]
            wb.add_spawn(race, cx + ox, cy + oy, 7, radius=5, count=1, regen=65)

        site_hash = ((cx * 37) ^ (cy * 53)) & 0xFF
        ramp_dirs = ("S", "N", "W", "E")
        rdir = ramp_dirs[site_hash % 4]

        if wall_style is not None:
            if wall_style == W_SANDSTONE:
                # 3-Tier Stepped Sandstone Pyramid (Z=7 base -> Z=6 terrace -> Z=5 apex sanctuary!)
                wb.build_room(cx - 5, cy - 5, cx + 5, cy + 5, 7, wall_base=W_SANDSTONE, floor_id=G_SANDSTONE,
                              doors=[(cx, cy + 5, None), (cx - 5, cy, None)])
                wb.build_room(cx - 4, cy - 4, cx + 4, cy + 4, 6, wall_base=W_SANDSTONE, floor_id=G_SANDSTONE,
                              roof="flat")
                wb.build_room(cx - 2, cy - 2, cx + 2, cy + 2, 5, wall_base=W_SANDSTONE, floor_id=G_SANDSTONE,
                              roof="flat")
                wb.link_stairs(cx, cy - 2, 6, down_id=428, up_id=1947, top_floor=G_SANDSTONE, bot_floor=G_SANDSTONE)
                wb.link_stairs(cx, cy, 5, down_id=428, up_id=1947, top_floor=G_SANDSTONE, bot_floor=G_SANDSTONE)
                wb.add_item(cx - 3, cy - 3, 7, 2110, protect=True)
                wb.add_item(cx + 3, cy - 3, 7, 2110, protect=True)
                wb.add_spawn(surface_races[-1], cx, cy - 1, 5, radius=2, count=1, regen=80)
            elif wall_style == W_FRAME:
                # Partitioned Timber Guild/Outlaw Lodge with Fenced Forecourt & Pitched Roof
                wb.build_room(cx - 5, cy - 5, cx + 5, cy + 4, 7, wall_base=W_FRAME, floor_id=G_WOOD,
                              doors=[(cx, cy + 4, None), (cx - 5, cy, None)])
                wb.partition_v(cx - 1, cy - 5, cy + 4, 7, wall_base=W_FRAME, door_y=cy, door_id=1630)
                wb.build_room(cx - 5, cy - 5, cx + 5, cy + 4, 6, wall_base=W_FRAME, floor_id=G_WOOD,
                              roof="tiled")
                wb.link_stairs(cx + 2, cy - 2, 6, down_id=428, up_id=1947, top_floor=G_WOOD, bot_floor=G_WOOD)
                wb.build_fence_rect(cx - 5, cy + 5, cx + 5, cy + 8, 7, openings=[(cx, cy + 8), (cx, cy + 5)])
                wb.add_item(cx - 3, cy - 3, 7, 2319, protect=True)
                wb.add_item(cx + 3, cy + 2, 7, 2471, protect=True)
                wb.add_item(cx - 3, cy + 2, 7, 2523, protect=True)
            else:
                # Fortified Stone Keep with Internal Partition, Gate Choke Point, Z=6 Battlement & Z=5 Watchtower
                wb.build_room(cx - 5, cy - 5, cx + 5, cy + 5, 7, wall_base=W_STONE, floor_id=G_STONE_FLOOR,
                              doors=[(cx, cy + 5, None), (cx + 5, cy, None)])
                wb.partition_h(cx - 5, cx + 5, cy, 7, wall_base=W_STONE, door_x=cx, door_id=1632)
                wb.build_room(cx - 5, cy - 5, cx + 5, cy + 5, 6, wall_base=W_STONE, floor_id=G_STONE_FLOOR,
                              roof="terrace")
                wb.build_room(cx - 4, cy - 4, cx - 1, cy - 1, 5, wall_base=W_STONE, floor_id=G_STONE_FLOOR,
                              roof="terrace")
                wb.link_stairs(cx, cy - 2, 6, down_id=428, up_id=1947, top_floor=G_STONE_FLOOR, bot_floor=G_STONE_FLOOR)
                wb.link_ladder_up(cx - 2, cy - 2, 6, top_floor=G_STONE_FLOOR, bot_floor=G_STONE_FLOOR)
                wb.add_item(cx - 3, cy - 3, 7, 2110, protect=True)
                wb.add_item(cx + 3, cy - 3, 7, 2110, protect=True)
                wb.add_item(cx - 3, cy + 3, 7, 2471, protect=True)
                wb.add_item(cx + 3, cy + 3, 7, 2523, protect=True)
            for ox, oy in [(-2, 0), (2, 0), (0, 2), (-2, 2), (2, 2)]:
                wb.add_spawn(surface_races[-1], cx + ox, cy + oy, 6, radius=3, count=1, regen=75)
        else:
            # 4 Distinct Outdoor 3D & Architectural Archetypes (no uniform dirt circles!)
            archetype = site_hash % 4
            if archetype == 0:
                # Archetype 0: Twin 3D Rocky Hills with Walkable Stone Ramp Overlook & Narrow Canyon Pass
                wb.build_mountain_outcrop(cx - 6, cy - 5, 3, 3, 7, ramp_dir=rdir)
                wb.build_mountain_outcrop(cx + 6, cy + 4, 2, 2, 7, ramp_dir="N" if rdir != "N" else "S")
                if not is_desert_site and not is_snow_site:
                    wb.draw_road(cx - 3, cy + 3, cx + 3, cy - 2, 7, width=0, ground_id=G_DIRT)
                wb.add_item(cx - 1, cy - 1, 7, 1998, protect=True)
                wb.add_pointed_boulder(cx + 2, cy - 2, 7, protect=True)
                wb.add_spawn(surface_races[-1], cx - 6, cy - 5, 6, radius=2, count=1, regen=75)
            elif archetype == 1:
                # Archetype 1: Ruined Stone Courtyard & Watchtower with 1-Tile Choke Points
                ruin_floor = G_SANDSTONE if is_desert_site else G_STONE_FLOOR
                ruin_wall = W_SANDSTONE if is_desert_site else W_STONE
                wb.fill_rect_ground(cx - 4, cy - 4, cx + 4, cy + 4, 7, ruin_floor, protect=True)
                for wx in range(cx - 4, cx + 5):
                    if wx not in (cx - 1, cx, cx + 2):
                        wb.set_wall(wx, cy - 4, 7, ruin_wall)
                    if wx not in (cx, cx + 1):
                        wb.set_wall(wx, cy + 4, 7, ruin_wall)
                for wy in range(cy - 4, cy + 5):
                    if wy not in (cy - 1, cy):
                        wb.set_wall(cx - 4, wy, 7, ruin_wall)
                wb.add_pointed_boulder(cx + 3, cy - 3, 7, protect=True)
                wb.add_item(cx - 2, cy - 2, 7, 2110, protect=True)
                wb.add_item(cx + 2, cy + 2, 7, 2471, protect=True)
                wb.build_mountain_outcrop(cx - 7, cy - 6, 3, 2, 7, ramp_dir="S")
            elif archetype == 2:
                # Archetype 2: Timber Palisade Camp with 1-Tile Gate Choke Points & Lookout Hill
                camp_floor = G_SAND if is_desert_site else (G_SNOW if is_snow_site else G_DIRT)
                wb.fill_rect_ground(cx - 4, cy - 3, cx + 4, cy + 3, 7, camp_floor, protect=True)
                wb.build_fence_rect(cx - 5, cy - 4, cx + 5, cy + 4, 7, openings=[(cx, cy + 4), (cx - 5, cy), (cx + 5, cy)])
                wb.add_item(cx - 1, cy - 1, 7, 1998, protect=True)
                wb.add_item(cx + 2, cy - 1, 7, 2471, protect=True)
                wb.add_item(cx - 2, cy + 1, 7, 2523, protect=True)
                wb.build_mountain_outcrop(cx + 7, cy - 5, 3, 2, 7, ramp_dir="W")
                wb.add_spawn(surface_races[-1], cx + 7, cy - 5, 6, radius=2, count=1, regen=75)
            else:
                # Archetype 3: Sunken Rocky Gorge & Multi-Boulder Outcrop with Walkable Ramp
                if not is_desert_site and not is_snow_site:
                    wb.fill_disc_ground(cx, cy, 4, 7, G_ROCK_SOIL, protect=True)
                wb.build_mountain_outcrop(cx - 6, cy - 5, 4, 3, 7, ramp_dir=rdir)
                wb.add_boulder_2x2(cx + 3, cy - 2, 7, protect=True)
                wb.add_pointed_boulder(cx - 3, cy + 2, 7, protect=True)
                wb.add_item(cx - 1, cy - 1, 7, 1998, protect=True)
                wb.add_spawn(surface_races[-1], cx - 6, cy - 5, 6, radius=2, count=1, regen=75)

        if z8_races:
            wb.fill_rect_ground(cx - 24, cy - 24, cx + 24, cy + 24, 8, G_EARTH)
            wb.carve_cave_chamber(cx, cy, 16, 14, 8, floor_id)
            wb.link_cave_hole(cx, cy + 2, 7)
            wb.add_item(cx - 3, cy, 8, 1998, protect=True)

            # "Down -> Up -> Down-Down" 3D Topology:
            # Add a secondary ladder at (cx + 10, cy - 7) going UP from the Z=8 tunnel web to a secluded Z=7 cliff
            # enclosure (ringed by rocky boulders/fences) and a second hole at (cx - 10, cy - 7) descending back into Z=8!
            if wall_style is None and site_hash % 2 == 0:
                top_fl = G_SAND if is_desert_site else (G_SNOW if is_snow_site else G_ROCK_SOIL)
                wb.link_ladder_up(cx + 10, cy - 7, 8, top_floor=top_fl, bot_floor=floor_id)
                wb.build_fence_rect(cx + 8, cy - 9, cx + 12, cy - 5, 7, openings=[(cx + 8, cy - 7)])
                wb.link_cave_hole(cx - 10, cy - 7, 7)

            z8_offsets = [
                (-10, -7), (-4, -8), (4, -8), (10, -7),
                (-10, 0), (10, 0),
                (-10, 7), (-5, 8), (5, 8), (10, 7),
            ]
            for idx, (ox, oy) in enumerate(z8_offsets):
                race = z8_races[idx % len(z8_races)]
                wb.add_spawn(race, cx + ox, cy + oy, 8, radius=4, count=1, regen=70)
            if quest_id and not z9_races:
                wb.add_quest_chest(cx, cy - 11, 8, quest_id, quest_loot)

        if z9_races:
            wb.fill_rect_ground(cx - 24, cy - 24, cx + 24, cy + 24, 9, G_EARTH)
            wb.carve_cave_chamber(cx, cy, 16, 14, 9, floor_id)
            wb.link_stairs(cx, cy - 3, 8)
            # Secondary deep shaft connection so Z=8 -> Z=9 has multiple loop routes!
            wb.link_cave_hole(cx - 10, cy + 7, 8)
            wb.add_item(cx - 3, cy - 1, 9, 2110, protect=True)
            wb.add_item(cx + 3, cy - 1, 9, 2110, protect=True)
            z9_offsets = [
                (-10, -7), (-5, -8), (5, -8), (10, -7),
                (-8, 0), (0, 2), (8, 0),
                (-8, 7), (0, 8), (8, 7),
            ]
            for idx, (ox, oy) in enumerate(z9_offsets):
                race = z9_races[idx % len(z9_races)]
                wb.add_spawn(race, cx + ox, cy + oy, 9, radius=4, count=1, regen=80)
            if quest_id:
                wb.add_quest_chest(cx, cy - 11, 9, quest_id, quest_loot)

    # NORTH REGION (#16 - #27)
    build_hunting_site(32097, 32140, [31, 51, 32, 27])
    build_hunting_site(32055, 32125, [27, 42, 44], z8_races=[27, 30, 36])
    build_hunting_site(32140, 32125, [16, 27], z8_races=[16, 16, 26],
                       quest_id=115, quest_loot="3369, 3412, 3582 Amount=3")
    build_hunting_site(32085, 32095, [15, 16], z8_races=[15, 53, 26],
                       quest_id=116, quest_loot="3264, 3352, 3031 Amount=80")
    build_hunting_site(32025, 32100, [61, 61, 27], z8_races=[61, 61, 26],
                       quest_id=117, quest_loot="3378, 3297, 1781 Amount=25")
    build_hunting_site(31980, 32090, [201, 202, 200], z8_races=[200, 201, 202],
                       wall_style=W_FRAME, quest_id=118, quest_loot="3359, 3285, 3031 Amount=150")
    build_hunting_site(32135, 32080, [203, 204, 27], z8_races=[203, 204, 57],
                       wall_style=W_STONE, quest_id=119, quest_loot="3350, 3447 Amount=40, 3380")
    build_hunting_site(32180, 32095, [77, 78, 27], z8_races=[77, 78, 57],
                       wall_style=W_FRAME, quest_id=120, quest_loot="3275, 3383, 3029 Amount=2")
    build_hunting_site(32185, 32040, [22, 22, 69], z8_races=[22, 67, 95], z9_races=[22, 67, 70],
                       wall_style=W_STONE, quest_id=121, quest_loot="3269, 3357, 3418")
    build_hunting_site(32085, 31995, [52, 54, 42])
    build_hunting_site(32030, 31980, [53, 52, 54], z8_races=[53, 53, 67])
    build_hunting_site(32135, 31975, [52, 53, 110], z8_races=[53, 110, 67],
                       quest_id=122, quest_loot="3391, 3370, 3028 Amount=3")

    # EAST REGION (#28 - #38)
    build_hunting_site(32175, 32180, [62, 63, 31], z8_races=[62, 63, 64],
                       wall_style=W_FRAME, quest_id=123, quest_loot="3350, 3449 Amount=30, 3052")
    build_hunting_site(32230, 32140, [62, 63, 64], z8_races=[63, 64, 58],
                       wall_style=W_STONE, quest_id=124, quest_loot="3567, 3072, 3060")
    build_hunting_site(32185, 32230, [76, 44, 28], z8_races=[76, 19, 26], floor_id=G_CAVE_MUD)
    build_hunting_site(32235, 32235, [54, 19, 76], z8_races=[54, 19, 48],
                       wall_style=W_FRAME, floor_id=G_CAVE_MUD, quest_id=125, quest_loot="3070, 3153 Amount=5, 3049")
    build_hunting_site(32215, 32110, [5, 6, 50], z8_races=[5, 7, 50])
    build_hunting_site(32285, 32115, [7, 50, 59], z8_races=[7, 6, 8], z9_races=[8, 2, 222],
                       wall_style=W_STONE, quest_id=126, quest_loot="3370, 3280, 3428, 3035 Amount=10")
    build_hunting_site(32230, 32285, [115, 116, 117], z8_races=[115, 116, 117])
    build_hunting_site(32280, 32280, [112, 119, 120], z8_races=[119, 120, 38],
                       quest_id=127, quest_loot="3385, 3369, 3153 Amount=5")
    build_hunting_site(32245, 32345, [112, 113, 114], z8_races=[112, 113, 114],
                       wall_style=W_STONE, quest_id=128, quest_loot="3383, 3429, 3032 Amount=4")
    build_hunting_site(32290, 32350, [121, 114, 120], z8_races=[121, 121, 38],
                       quest_id=129, quest_loot="3392, 3370, 3436, 3079")
    build_hunting_site(32290, 32210, [36, 38, 120], z8_races=[38, 38, 19],
                       quest_id=130, quest_loot="3371, 3351, 3053")

    # SOUTH REGION (#39 - #48)
    build_hunting_site(32097, 32285, [25, 24], z8_races=[25, 24, 29], z9_races=[29, 23, 24],
                       wall_style=W_STONE, quest_id=131, quest_loot="3415, 3305, 3359, 3098")
    build_hunting_site(32045, 32295, [42, 41, 44], z8_races=[41, 42, 26])
    build_hunting_site(32097, 32335, [205, 41, 201], z8_races=[205, 201, 202],
                       wall_style=W_SANDSTONE, floor_id=G_SANDSTONE)
    build_hunting_site(32085, 32385, [82, 83, 41], z8_races=[82, 83, 83], z9_races=[83, 79, 65],
                       floor_id=G_SANDSTONE, quest_id=132, quest_loot="3042 Amount=10, 3307, 3440")
    build_hunting_site(32165, 32355, [41, 43, 82], z8_races=[43, 83, 67])
    build_hunting_site(32185, 32395, [80, 81, 51], z8_races=[80, 81, 49],
                       wall_style=W_SANDSTONE, floor_id=G_SANDSTONE, quest_id=133, quest_loot="3574, 3567, 3073")
    build_hunting_site(32135, 32410, [33, 18, 100], z8_races=[100, 65, 101], z9_races=[65, 86, 224],
                       wall_style=W_SANDSTONE, floor_id=G_SANDSTONE, quest_id=134, quest_loot="3381, 3434, 3324, 3026 Amount=5")
    build_hunting_site(32050, 32365, [201, 202, 200], z8_races=[200, 48, 221],
                       wall_style=W_FRAME, quest_id=135, quest_loot="3271, 3357, 3031 Amount=200")
    build_hunting_site(32010, 32385, [109, 28, 30], z8_races=[109, 19, 48])
    build_hunting_site(32195, 32425, [100, 101, 68], z8_races=[101, 68, 9],
                       wall_style=W_SANDSTONE, floor_id=G_SANDSTONE)

    # WEST REGION (#49 - #60)
    build_hunting_site(32035, 32195, [21, 51, 31, 45])
    build_hunting_site(32020, 32245, [30, 28, 15, 21], z8_races=[21, 56, 30, 45])
    build_hunting_site(31985, 32185, [69, 26], z8_races=[69, 71, 26], z9_races=[71, 70])
    build_hunting_site(31950, 32180, [71, 70], z8_races=[71, 70, 66], z9_races=[70, 66, 67])
    build_hunting_site(31975, 32255, [33, 18, 36], z8_races=[18, 48, 33])
    build_hunting_site(31940, 32285, [48, 72, 18], z8_races=[48, 72, 68], z9_races=[68, 9, 99])
    build_hunting_site(31900, 32295, [9, 58, 37], z8_races=[9, 68, 101], z9_races=[99, 68, 211],
                       wall_style=W_STONE)
    build_hunting_site(31925, 32240, [203, 204, 17], z8_races=[17, 37, 73], z9_races=[73, 207],
                       wall_style=W_STONE, quest_id=136, quest_loot="3370, 3371, 3318, 3415")
    build_hunting_site(31885, 32200, [57, 58, 73], z8_races=[73, 58], z9_races=[73, 208],
                       wall_style=W_STONE, quest_id=137, quest_loot="3381, 3382, 3385, 3006")
    build_hunting_site(31940, 32110, [34, 34, 40], z8_races=[34, 40, 49])
    build_hunting_site(31900, 32060, [34, 39, 49], z8_races=[34, 39], z9_races=[39, 39, 49],
                       wall_style=W_STONE, quest_id=138, quest_loot="3386, 3392, 3428, 3280")
    build_hunting_site(31890, 32010, [39, 55], z8_races=[39, 55, 35], z9_races=[35, 55, 225],
                       wall_style=W_STONE, quest_id=139, quest_loot="3366, 3364, 3414, 3281")

    # Interconnect Regional Underground Caves on Z=8 and Z=9 into a Continuous Subterranean Tunnel Web!
    regional_z8_links = [
        # North Wilderness & Mount Sternum Underground Web (also links into City Underworld!)
        ((32055, 32125), (32085, 32095)),
        ((32085, 32095), (32140, 32125)),
        ((32140, 32125), (32135, 32080)),
        ((32135, 32080), (32180, 32095)),
        ((32180, 32095), (32185, 32040)),
        ((32055, 32125), (32025, 32100)),
        ((32025, 32100), (31980, 32090)),
        ((32030, 31980), (32135, 31975)),
        # East Elven, Swamp, Orc & Tiquanda Underground Web
        ((32175, 32180), (32185, 32230)),
        ((32185, 32230), (32235, 32235)),
        ((32235, 32235), (32290, 32210)),
        ((32230, 32140), (32215, 32110)),
        ((32215, 32110), (32285, 32115)),
        ((32230, 32285), (32280, 32280)),
        ((32280, 32280), (32245, 32345)),
        ((32245, 32345), (32290, 32350)),
        # South Minotaur & Desert Tomb Underground Web
        ((32097, 32285), (32045, 32295)),
        ((32097, 32285), (32097, 32335)),
        ((32097, 32335), (32050, 32365)),
        ((32050, 32365), (32010, 32385)),
        ((32097, 32335), (32085, 32385)),
        ((32085, 32385), (32135, 32410)),
        ((32097, 32335), (32165, 32355)),
        ((32165, 32355), (32185, 32395)),
        ((32185, 32395), (32195, 32425)),
        # West Dwarven Mines, Ghostlands & Dragon Crags Underground Web (links into City Underworld!)
        ((32068, 32212), (32020, 32245)),
        ((32020, 32245), (31985, 32185)),
        ((31985, 32185), (31950, 32180)),
        ((32020, 32245), (31975, 32255)),
        ((31975, 32255), (31940, 32285)),
        ((31940, 32285), (31900, 32295)),
        ((31975, 32255), (31925, 32240)),
        ((31925, 32240), (31885, 32200)),
        ((31950, 32180), (31940, 32110)),
        ((31940, 32110), (31900, 32060)),
        ((31900, 32060), (31890, 32010)),
    ]
    for (x1, y1), (x2, y2) in regional_z8_links:
        wb.carve_cave_tunnel(x1, y1, x2, y2, 8, radius=1, floor_id=G_CAVE_DIRT)

    # Deep Z=9 Inter-Dungeon Tunnels (Dwarven Mines I<->II, Ghostlands<->Cathedral<->Hero, Tomb<->Scarab, Dragon Peaks)
    regional_z9_links = [
        ((31985, 32185), (31950, 32180)),
        ((31940, 32285), (31900, 32295)),
        ((31925, 32240), (31885, 32200)),
        ((32085, 32385), (32135, 32410)),
        ((31900, 32060), (31890, 32010)),
    ]
    for (x1, y1), (x2, y2) in regional_z9_links:
        wb.carve_cave_tunnel(x1, y1, x2, y2, 9, radius=1, floor_id=G_CAVE_DIRT)

    # Add scenic 3D Mountain Ranges with Walkable Stone Ramps around Mount Sternum, Goblin Hills, and Dwarven Peaks
    mountain_peaks = [
        (32172, 32035, 6, 4, "S"), (32195, 32042, 5, 4, "W"), (32016, 32092, 5, 4, "E"),
        (31975, 32172, 6, 4, "S"), (31945, 32168, 5, 4, "S"), (31925, 32098, 6, 4, "E"),
        (32085, 32275, 5, 3, "N"), (32110, 32275, 5, 3, "N"),
    ]
    for mx, my, mrx, mry, mrdir in mountain_peaks:
        wb.build_mountain_outcrop(mx, my, mrx, mry, 7, ramp_dir=mrdir)


def smooth_terrain_regions(wb: WorldBuilder):
    """Eliminate 1-tile water/swamp spikes while preserving 1-to-2 tile trails and underground tunnels
    so every shore, swamp, beach, mountain, cave wall, and road border autotiles cleanly.
    """
    g7 = wb.grounds[7]

    def is_water(g):
        return 4597 <= g <= 4620

    def is_swamp(g):
        return (4680 <= g <= 4701) or (4738 <= g <= 4748)

    def is_gr(g):
        return G_GRASS_BASE <= g <= G_GRASS_BASE + 15

    # 1. 3 passes of morphological cleanup on Z=7 for water and swamp
    for _ in range(3):
        updates = []
        for (x, y), gid in list(g7.items()):
            if (x, y) in wb.protected[7] or gid in (G_BRIDGE_WOOD, G_WOOD):
                continue
            gn = g7.get((x, y - 1), gid)
            gs = g7.get((x, y + 1), gid)
            ge = g7.get((x + 1, y), gid)
            gw = g7.get((x - 1, y), gid)

            if not is_water(gid):
                wn, ws, we, ww = is_water(gn), is_water(gs), is_water(ge), is_water(gw)
                if (wn and ws) or (we and ww):
                    updates.append((x, y, G_WATER_SHALLOW + ((x + y) % 6)))
                    continue
            else:
                ln, ls, le, lw = not is_water(gn), not is_water(gs), not is_water(ge), not is_water(gw)
                if (ln and ls) or (le and lw):
                    updates.append((x, y, grass_var_at(x, y)))
                    continue

            if not is_swamp(gid):
                sn, ss, se, sw = is_swamp(gn), is_swamp(gs), is_swamp(ge), is_swamp(gw)
                if (sn and ss) or (se and sw):
                    updates.append((x, y, G_SWAMP + ((x + y) % 11)))
                    continue
            else:
                ln, ls, le, lw = not is_swamp(gn), not is_swamp(gs), not is_swamp(ge), not is_swamp(gw)
                if (ln and ls) or (le and lw):
                    updates.append((x, y, grass_var_at(x, y)))
                    continue

        for x, y, ng in updates:
            g7[(x, y)] = ng

    # 2. Ensure non-sand, non-wood tiles directly adjacent to water or swamp have grass ground (4515..4530)
    #    so 4633..4644 shore borders and 4702..4713 swamp borders match seamlessly!
    for (x, y), gid in list(g7.items()):
        if (x, y) in wb.transitions[7] or (x, y) in wb.indoor[7] or gid in (G_WOOD, G_BRIDGE_WOOD, G_SAND, G_MOUNTAIN, 385, 594, 607, 609) or is_water(gid) or is_swamp(gid) or (4621 <= gid <= 4632):
            continue
        touches_water_or_swamp = False
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                if dx == 0 and dy == 0:
                    continue
                ng = g7.get((x + dx, y + dy), 0)
                if is_water(ng) or is_swamp(ng):
                    touches_water_or_swamp = True
                    break
            if touches_water_or_swamp:
                break
        if touches_water_or_swamp and not is_gr(gid):
            g7[(x, y)] = grass_var_at(x, y)

    # 3. Fill isolated 1x1 grass pinches inside roads/plazas, while preserving all 1-tile and 2-tile dirt/stone trails!
    outdoor_smooth_set = {G_DIRT, G_SAND, G_STONE_FLOOR, G_SNOW, G_COBBLE, G_PLAZA} | set(range(G_ROCK_SOIL, G_ROCK_SOIL + 17))
    for _ in range(2):
        updates = []
        for (x, y), gid in list(g7.items()):
            if (x, y) in wb.walls[7] or (x, y) in wb.wall_connect[7] or (x, y) in wb.fences[7] or (x, y) in wb.indoor[7]:
                continue
            if is_gr(gid):
                gn = g7.get((x, y - 1), gid)
                gs = g7.get((x, y + 1), gid)
                ge = g7.get((x + 1, y), gid)
                gw = g7.get((x - 1, y), gid)
                if gn in outdoor_smooth_set and gs in outdoor_smooth_set and gn == gs and ge in outdoor_smooth_set and gw in outdoor_smooth_set:
                    updates.append((x, y, gn))
        for x, y, ng in updates:
            g7[(x, y)] = ng

    # 4. Underground cave wall cleanup (Z=8..12): remove 1-tile-thin earth walls (so cave wall ground tiles 373..384 never
    # have contradictory opposite-side floor masks), while preserving 1-to-2 tile cave tunnels!
    for z in range(8, 13):
        gz = wb.grounds[z]
        for _ in range(3):
            updates = []
            for (x, y), gid in list(gz.items()):
                if (x, y) in wb.transitions[z]:
                    continue
                gn = gz.get((x, y - 1), G_EARTH)
                gs = gz.get((x, y + 1), G_EARTH)
                ge = gz.get((x + 1, y), G_EARTH)
                gw = gz.get((x - 1, y), G_EARTH)
                if gid == G_EARTH:
                    fn = gn != 0 and gn != G_EARTH
                    fs = gs != 0 and gs != G_EARTH
                    fe = ge != 0 and ge != G_EARTH
                    fw = gw != 0 and gw != G_EARTH
                    if (fn and fs) or (fe and fw):
                        updates.append((x, y, cave_dirt_var(x, y)))
                elif gid != 0:
                    en = gn in (0, G_EARTH)
                    es = gs in (0, G_EARTH)
                    ee = ge in (0, G_EARTH)
                    ew = gw in (0, G_EARTH)
                    # Only close completely isolated 1x1 pockets surrounded on all 4 sides by solid earth
                    if en and es and ee and ew:
                        updates.append((x, y, G_EARTH))
            for x, y, ng in updates:
                gz[(x, y)] = ng


def resolve_12_borders(mask: int, dmask: int, base: int) -> list:
    """Multi-border CipSoft 12-tile Clip border resolver (used by 4531 Grass, 4656 Dirt, 4702 Swamp, 4726 Snow, 4749 Sand, 4797 Lava):
      +0: N (1), +1: E (2), +2: S (4), +3: W (8),
      +4: NW (dmask&1), +5: NE (dmask&2), +6: SW (dmask&8), +7: SE (dmask&4),
      +8: N+W (9), +9: N+E (3), +10: S+W (12), +11: S+E (6)
    Supports 1-tile-wide paths (N+S or E+W), 3-sided pockets, straight edges with opposite inner corners, and multi-corner intersections.
    """
    res = []
    if mask == 0:
        if dmask & 1:
            res.append(base + 4)
        if dmask & 2:
            res.append(base + 5)
        if dmask & 8:
            res.append(base + 6)
        if dmask & 4:
            res.append(base + 7)
        return res

    if mask == 1:
        res.append(base + 0)
        if dmask & 8:
            res.append(base + 6)
        if dmask & 4:
            res.append(base + 7)
    elif mask == 2:
        res.append(base + 1)
        if dmask & 1:
            res.append(base + 4)
        if dmask & 8:
            res.append(base + 6)
    elif mask == 4:
        res.append(base + 2)
        if dmask & 1:
            res.append(base + 4)
        if dmask & 2:
            res.append(base + 5)
    elif mask == 8:
        res.append(base + 3)
        if dmask & 2:
            res.append(base + 5)
        if dmask & 4:
            res.append(base + 7)
    elif mask == 5:  # N + S (1-tile horizontal path)
        res.extend([base + 0, base + 2])
    elif mask == 10:  # E + W (1-tile vertical path)
        res.extend([base + 1, base + 3])
    elif mask == 9:  # N + W
        res.append(base + 8)
        if dmask & 4:
            res.append(base + 7)
    elif mask == 3:  # N + E
        res.append(base + 9)
        if dmask & 8:
            res.append(base + 6)
    elif mask == 12:  # S + W
        res.append(base + 10)
        if dmask & 2:
            res.append(base + 5)
    elif mask == 6:  # S + E
        res.append(base + 11)
        if dmask & 1:
            res.append(base + 4)
    elif mask == 11:  # N + W + E
        res.extend([base + 8, base + 9])
    elif mask == 13:  # N + S + W
        res.extend([base + 8, base + 10])
    elif mask == 7:  # N + S + E
        res.extend([base + 9, base + 11])
    elif mask == 14:  # S + W + E
        res.extend([base + 10, base + 11])
    elif mask == 15:  # N + E + S + W
        res.extend([base + 8, base + 11])
    return res


def resolve_shore_borders(wm: int, wdm: int) -> list:
    """Multi-border resolver for Grass-to-Water Shoreline Borders (4633..4644):
      4633=N(1), 4634=E(2), 4635=S(4), 4636=W(8),
      4637=NW_out(9), 4638=NE_out(3), 4639=SW_out(12), 4640=SE_out(6),
      4641=NW_in(d1), 4642=NE_in(d2), 4643=SW_in(d8), 4644=SE_in(d4)
    """
    res = []
    if wm == 0:
        if wdm & 1:
            res.append(4641)
        if wdm & 2:
            res.append(4642)
        if wdm & 8:
            res.append(4643)
        if wdm & 4:
            res.append(4644)
        return res
    if wm == 1:
        res.append(4633)
        if wdm & 8:
            res.append(4643)
        if wdm & 4:
            res.append(4644)
    elif wm == 2:
        res.append(4634)
        if wdm & 1:
            res.append(4641)
        if wdm & 8:
            res.append(4643)
    elif wm == 4:
        res.append(4635)
        if wdm & 1:
            res.append(4641)
        if wdm & 2:
            res.append(4642)
    elif wm == 8:
        res.append(4636)
        if wdm & 2:
            res.append(4642)
        if wdm & 4:
            res.append(4644)
    elif (wm & 9) == 9:
        res.append(4637)
        if wdm & 4:
            res.append(4644)
    elif (wm & 3) == 3:
        res.append(4638)
        if wdm & 8:
            res.append(4643)
    elif (wm & 12) == 12:
        res.append(4639)
        if wdm & 2:
            res.append(4642)
    elif (wm & 6) == 6:
        res.append(4640)
        if wdm & 1:
            res.append(4641)
    elif wm == 5:
        res.extend([4633, 4635])
    elif wm == 10:
        res.extend([4634, 4636])
    return res


def decorate_world_and_autotile(wb: WorldBuilder, rng: random.Random):
    """Apply morphological smoothing, wall/fence autotiling, cave wall ground tiles,
    beach/grass/swamp/dirt/mountain borders (including Z=6/Z=5 mountain plateau edges),
    and natural flora clusters across all sectors.
    """
    print("  [world] Smoothing terrain & autotiling walls, roofs, shores, beaches, mountains, and flora...")

    smooth_terrain_regions(wb)

    # 1. Resolve all structural walls using 4-neighbor autotiling mask
    for z, wall_dict in list(wb.walls.items()):
        conn = wb.wall_connect[z] | set(wall_dict.keys())
        for (x, y), base in wall_dict.items():
            mask = 0
            if (x, y - 1) in conn:
                mask |= 1  # N
            if (x + 1, y) in conn:
                mask |= 2  # E
            if (x, y + 1) in conn:
                mask |= 4  # S
            if (x - 1, y) in conn:
                mask |= 8  # W
            offset = WALL_MASK_OFFSET.get(mask, 0)
            wb.insert_border_item(x, y, z, base + offset)

    # 1b. Resolve wooden fences (2171..2174) using 4-neighbor fence mask
    # Extracted from Rookgaard: 2172=Vertical (N/S), 2174=Horizontal (E/W), 2173=SE corner (N+W), 2171=Post/Corner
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

    # 2. Replace Earth (101) ground tiles adjacent to walkable cave floors on Z=8..12 with Brown Earth Cave Wall ground tiles (373..384)
    #    and border underground water pools on Z=8 with cave dirt borders (4656..4667)
    for z in range(8, 13):
        gdict = wb.grounds[z]
        base = 373
        cave_wall_updates = []
        for (x, y), gid in list(gdict.items()):
            if gid != G_EARTH:
                continue

            def is_cave_floor(nx, ny):
                ng = gdict.get((nx, ny), G_EARTH)
                return ng != 0 and ng != G_EARTH and not (356 <= ng <= 384)

            fmask = 0
            if is_cave_floor(x, y - 1):
                fmask |= 1  # N
            if is_cave_floor(x + 1, y):
                fmask |= 2  # E
            if is_cave_floor(x, y + 1):
                fmask |= 4  # S
            if is_cave_floor(x - 1, y):
                fmask |= 8  # W

            fdmask = 0
            if is_cave_floor(x - 1, y - 1):
                fdmask |= 1  # NW
            if is_cave_floor(x + 1, y - 1):
                fdmask |= 2  # NE
            if is_cave_floor(x + 1, y + 1):
                fdmask |= 4  # SE
            if is_cave_floor(x - 1, y + 1):
                fdmask |= 8  # SW

            cwall = None
            if fmask == 4:
                cwall = base + 0
            elif fmask == 1:
                cwall = base + 1
            elif fmask == 2:
                cwall = base + 2
            elif fmask == 8:
                cwall = base + 3
            elif (fmask & 6) == 6:
                cwall = base + 8
            elif (fmask & 12) == 12:
                cwall = base + 9
            elif (fmask & 9) == 9:
                cwall = base + 10
            elif (fmask & 3) == 3:
                cwall = base + 11
            elif fmask == 0 and fdmask != 0:
                if fdmask & 4:
                    cwall = base + 4
                elif fdmask & 8:
                    cwall = base + 5
                elif fdmask & 1:
                    cwall = base + 6
                elif fdmask & 2:
                    cwall = base + 7
            elif fmask != 0:
                if fmask & 4:
                    cwall = base + 0
                elif fmask & 1:
                    cwall = base + 1
                elif fmask & 2:
                    cwall = base + 2
                else:
                    cwall = base + 3

            if cwall is not None:
                cave_wall_updates.append((x, y, cwall))

        for x, y, cwall in cave_wall_updates:
            gdict[(x, y)] = cwall

        # Add cave dirt borders (4656..4667) on underground water tiles (4597..4620) and paved crypt floors
        # (429, 410, 409, 415) where they meet cave dirt (351..366) or brown earth cave walls (373..384)!
        paved_crypt_floors = {G_STONE_FLOOR, G_MARBLE_BLACK, G_MARBLE_WHITE, G_SANDSTONE, G_COBBLE, G_PLAZA}
        for (x, y), gid in list(gdict.items()):
            if 4597 <= gid <= 4620:
                wm, wdm = 0, 0
                if 351 <= gdict.get((x, y - 1), 0) <= 355:
                    wm |= 1
                if 351 <= gdict.get((x + 1, y), 0) <= 355:
                    wm |= 2
                if 351 <= gdict.get((x, y + 1), 0) <= 355:
                    wm |= 4
                if 351 <= gdict.get((x - 1, y), 0) <= 355:
                    wm |= 8
                for bid in resolve_12_borders(wm, wdm, 4656):
                    wb.insert_border_item(x, y, z, bid)
            elif gid in paved_crypt_floors:
                cm, cdm = 0, 0
                if 351 <= gdict.get((x, y - 1), 0) <= 384:
                    cm |= 1
                if 351 <= gdict.get((x + 1, y), 0) <= 384:
                    cm |= 2
                if 351 <= gdict.get((x, y + 1), 0) <= 384:
                    cm |= 4
                if 351 <= gdict.get((x - 1, y), 0) <= 384:
                    cm |= 8
                if 351 <= gdict.get((x - 1, y - 1), 0) <= 384:
                    cdm |= 1
                if 351 <= gdict.get((x + 1, y - 1), 0) <= 384:
                    cdm |= 2
                if 351 <= gdict.get((x + 1, y + 1), 0) <= 384:
                    cdm |= 4
                if 351 <= gdict.get((x - 1, y + 1), 0) <= 384:
                    cdm |= 8
                for bid in resolve_12_borders(cm, cdm, 4656):
                    wb.insert_border_item(x, y, z, bid)

    # 3. Surface Terrain Borders on Z=7 (Beach Shore, Grass Shore, Swamp, Mountain, Grass, Dirt, Lava)
    g7 = wb.grounds[7]

    def is_water_tile(gid):
        return 4597 <= gid <= 4620

    def is_water_for_shore(gid):
        return 4597 <= gid <= 4632

    def is_swamp_tile(gid):
        return (4680 <= gid <= 4701) or (4738 <= gid <= 4748)

    def is_lava_tile(gid):
        return 727 <= gid <= 730

    def is_grass_tile(gid):
        return (G_GRASS_BASE <= gid <= G_GRASS_BASE + 15) or gid in (G_JUNGLE, 594)

    def is_mtn_tile(gid):
        return gid == G_MOUNTAIN

    def get_masks_for_dict(gdict, x, y, pred_fn):
        m, dm = 0, 0
        if pred_fn(gdict.get((x, y - 1), 0)):
            m |= 1  # N
        if pred_fn(gdict.get((x + 1, y), 0)):
            m |= 2  # E
        if pred_fn(gdict.get((x, y + 1), 0)):
            m |= 4  # S
        if pred_fn(gdict.get((x - 1, y), 0)):
            m |= 8  # W
        if pred_fn(gdict.get((x - 1, y - 1), 0)):
            dm |= 1  # NW
        if pred_fn(gdict.get((x + 1, y - 1), 0)):
            dm |= 2  # NE
        if pred_fn(gdict.get((x + 1, y + 1), 0)):
            dm |= 4  # SE
        if pred_fn(gdict.get((x - 1, y + 1), 0)):
            dm |= 8  # SW
        return m, dm

    def get_masks(x, y, pred_fn):
        return get_masks_for_dict(g7, x, y, pred_fn)

    # 3a. Convert Sand (231) tiles touching Water (4597..4620) into authentic Beach Shore Ground tiles (4621..4632)!
    beach_updates = []
    for (x, y), gid in list(g7.items()):
        if gid != G_SAND:
            continue
        wm, wdm = get_masks(x, y, is_water_tile)
        bground = None
        if wm == 1:
            bground = 4621
        elif wm == 8:
            bground = 4622
        elif wm == 4:
            bground = 4623
        elif wm == 2:
            bground = 4624
        elif (wm & 6) == 6:
            bground = 4625  # S + E
        elif (wm & 12) == 12:
            bground = 4626  # S + W
        elif (wm & 3) == 3:
            bground = 4627  # N + E
        elif (wm & 9) == 9:
            bground = 4628  # N + W
        elif wm == 0 and wdm != 0:
            if wdm & 4:
                bground = 4629  # SE
            elif wdm & 8:
                bground = 4630  # SW
            elif wdm & 2:
                bground = 4631  # NE
            elif wdm & 1:
                bground = 4632  # NW
        if bground is not None:
            beach_updates.append((x, y, bground))

    for x, y, bg in beach_updates:
        g7[(x, y)] = bg

    # 3b. Apply Mountain East/South/SE rock faces (1081, 1082, 1085, 1086) on Z=7 and Z=6
    for mz in (7, 6):
        gmz = wb.grounds[mz]
        for (x, y), gid in list(gmz.items()):
            if gid != G_MOUNTAIN:
                continue
            east_open = gmz.get((x + 1, y), 0) != G_MOUNTAIN
            south_open = gmz.get((x, y + 1), 0) != G_MOUNTAIN
            se_open = gmz.get((x + 1, y + 1), 0) != G_MOUNTAIN
            if east_open and south_open:
                wb.add_item(x, y, mz, 1085, protect=True)
            elif east_open:
                wb.add_item(x, y, mz, 1081, protect=True)
            elif south_open:
                wb.add_item(x, y, mz, 1082, protect=True)
            elif se_open:
                wb.add_item(x, y, mz, 1086, protect=True)

    # 3c. Autotile Z=6 and Z=5 Mountain Plateau Top Edges (1100..1111) and Z=6 Grass Borders (4531..4542)
    for pz in (6, 5):
        gpz = wb.grounds[pz]
        gbelow = wb.grounds[pz + 1]

        def is_outside_plateau(nx, ny):
            return gbelow.get((nx, ny), 0) != G_MOUNTAIN

        for (x, y), gid in list(gpz.items()):
            if gid <= 0 or gid in (G_MOUNTAIN, 451, 465, 466, 467, 428, 414, 385, 394, 594, 607, 609):
                continue
            if gbelow.get((x, y), 0) != G_MOUNTAIN:
                continue

            # If this Z=6/Z=5 plateau tile is rocky soil adjacent to grass on the same plateau, add grass border!
            if G_ROCK_SOIL <= gid <= G_ROCK_SOIL + 16:
                gm, gdm = get_masks_for_dict(gpz, x, y, is_grass_tile)
                for bid in resolve_12_borders(gm, gdm, 4531):
                    wb.insert_border_item(x, y, pz, bid)

            # Compute plateau edge mask against non-mountain tiles
            pm, pdm = 0, 0
            if is_outside_plateau(x, y - 1):
                pm |= 1  # N
            if is_outside_plateau(x + 1, y):
                pm |= 2  # E
            if is_outside_plateau(x, y + 1):
                pm |= 4  # S
            if is_outside_plateau(x - 1, y):
                pm |= 8  # W
            if is_outside_plateau(x - 1, y - 1):
                pdm |= 1  # NW
            if is_outside_plateau(x + 1, y - 1):
                pdm |= 2  # NE
            if is_outside_plateau(x + 1, y + 1):
                pdm |= 4  # SE
            if is_outside_plateau(x - 1, y + 1):
                pdm |= 8  # SW

            # Rookgaard 1100..1111 plateau edge mapping:
            # 1100=N, 1101=E, 1102=S, 1103=W, 1104=NW_in(d1), 1105=NE_in(d2), 1106=SE_in(d4), 1107=SW_in(d8),
            # 1108=NW_out(9), 1109=NE_out(3), 1110=SE_out(6), 1111=SW_out(12)
            pborders = []
            if pm == 0:
                if pdm & 1:
                    pborders.append(1104)
                if pdm & 2:
                    pborders.append(1105)
                if pdm & 4:
                    pborders.append(1106)
                if pdm & 8:
                    pborders.append(1107)
            elif (pm & 9) == 9:
                pborders.append(1108)  # N + W outer corner
                if pdm & 4:
                    pborders.append(1106)
            elif (pm & 3) == 3:
                pborders.append(1109)  # N + E outer corner
                if pdm & 8:
                    pborders.append(1107)
            elif (pm & 6) == 6:
                pborders.append(1110)  # S + E outer corner
                if pdm & 1:
                    pborders.append(1104)
            elif (pm & 12) == 12:
                pborders.append(1111)  # S + W outer corner
                if pdm & 2:
                    pborders.append(1105)
            elif pm == 1:
                pborders.append(1100)  # N edge
                if pdm & 4:
                    pborders.append(1106)
                if pdm & 8:
                    pborders.append(1107)
            elif pm == 2:
                pborders.append(1101)  # E edge
                if pdm & 1:
                    pborders.append(1104)
                if pdm & 8:
                    pborders.append(1107)
            elif pm == 4:
                pborders.append(1102)  # S edge
                if pdm & 1:
                    pborders.append(1104)
                if pdm & 2:
                    pborders.append(1105)
            elif pm == 8:
                pborders.append(1103)  # W edge
                if pdm & 2:
                    pborders.append(1105)
                if pdm & 4:
                    pborders.append(1106)
            elif pm == 5:
                pborders.extend([1100, 1102])
            elif pm == 10:
                pborders.extend([1101, 1103])
            for pborder in pborders:
                wb.add_item(x, y, pz, pborder, protect=True)

    # 3d. Apply Z=7 Mountain Base Borders (4457..4468) and Multi-Border Clip Borders (Shore, Swamp, Lava, Grass, Sand, Snow, Dirt)
    grass_eligible = {
        G_COBBLE, G_PLAZA, G_DIRT, G_SAND, G_SANDSTONE, G_STONE_FLOOR, G_CAVE_DIRT, G_SNOW, G_SOIL
    } | set(range(G_ROCK_SOIL, G_ROCK_SOIL + 17))

    for (x, y), gid in list(g7.items()):
        # Authentic RealOTS Lava Borders (4797..4808) are placed ON THE LAVA TILES (727..730) against non-lava land!
        if is_lava_tile(gid):
            lm, ldm = get_masks(x, y, lambda ng: ng > 0 and not is_lava_tile(ng))
            for lborder in resolve_12_borders(lm, ldm, 4797):
                wb.insert_border_item(x, y, 7, lborder)
            continue

        if (x, y) in wb.indoor[7] or gid <= 0 or gid in (G_MOUNTAIN, 385, 594, 607, 609) or is_water_tile(gid) or (4621 <= gid <= 4632) or is_swamp_tile(gid):
            continue

        # Mountain cliff base border (4457..4468) on tiles directly bordering 1099 mountain (except on stone ramp tiles!)
        if (x, y) not in wb.transitions[7]:
            mm, mdm = get_masks(x, y, is_mtn_tile)
            if mm != 0 or mdm != 0:
                mborder = None
                if mm == 2:
                    mborder = 4457
                elif mm == 4:
                    mborder = 4458
                elif mm == 1:
                    mborder = 4460
                elif mm == 8:
                    mborder = 4461
                elif (mm & 9) == 9:
                    mborder = 4465
                elif (mm & 12) == 12:
                    mborder = 4466
                elif (mm & 3) == 3:
                    mborder = 4467
                elif (mm & 6) == 6:
                    mborder = 4468
                elif mm == 0:
                    if mdm & 4:
                        mborder = 4459  # SE
                    elif mdm & 8:
                        mborder = 4462  # SW
                    elif mdm & 2:
                        mborder = 4463  # NE
                    elif mdm & 1:
                        mborder = 4464  # NW
                if mborder is not None:
                    wb.add_item(x, y, 7, mborder, protect=True)

        # Priority 1: Grass-to-Water Shoreline Border (4633..4644) on non-sand, non-wood land tiles
        if gid not in (G_WOOD, G_BRIDGE_WOOD, G_SAND):
            wm, wdm = get_masks(x, y, is_water_for_shore)
            wborders = resolve_shore_borders(wm, wdm)
            if wborders:
                for wborder in wborders:
                    wb.insert_border_item(x, y, 7, wborder)
                continue

        # Priority 2: Swamp Border (4702..4713) on land tiles touching Swamp (4680..4701)
        sm, sdm = get_masks(x, y, is_swamp_tile)
        sborders = resolve_12_borders(sm, sdm, 4702)
        if sborders:
            for sborder in sborders:
                wb.insert_border_item(x, y, 7, sborder)
            continue

        # Priority 3: Grass Border (4531..4542) on road/plaza/dirt/sand/rock tiles touching Grass
        if gid in grass_eligible:
            gm, gdm = get_masks(x, y, is_grass_tile)
            gborders = resolve_12_borders(gm, gdm, 4531)
            if gborders:
                for gborder in gborders:
                    wb.insert_border_item(x, y, 7, gborder)
                continue

        # Priority 4: Sand Border (4749..4760) on Dirt/Cobble/Stone/Sandstone tiles touching Desert Sand (231)
        if gid in (G_DIRT, G_COBBLE, G_PLAZA, G_STONE_FLOOR, G_SANDSTONE) or (G_ROCK_SOIL <= gid <= G_ROCK_SOIL + 16):
            sand_m, sand_dm = get_masks(x, y, lambda g: g in (G_SAND, 607))
            sand_borders = resolve_12_borders(sand_m, sand_dm, 4749)
            if sand_borders:
                for sbid in sand_borders:
                    wb.insert_border_item(x, y, 7, sbid)
                continue

        # Priority 5: Snow Border (4726..4737) on Dirt/Cobble/Stone/Rock tiles touching Snow (799)
        if gid in (G_DIRT, G_COBBLE, G_PLAZA, G_STONE_FLOOR) or (G_ROCK_SOIL <= gid <= G_ROCK_SOIL + 16):
            snow_m, snow_dm = get_masks(x, y, lambda g: g in (G_SNOW, 609))
            snow_borders = resolve_12_borders(snow_m, snow_dm, 4726)
            if snow_borders:
                for snbid in snow_borders:
                    wb.insert_border_item(x, y, 7, snbid)
                continue

        # Priority 6: Dirt Border (4656..4667) on Cobble/Plaza tiles touching Dirt (103)
        if gid in (G_COBBLE, G_PLAZA):
            dm, ddm = get_masks(x, y, lambda g: g in (G_DIRT, 385))
            dborders = resolve_12_borders(dm, ddm, 4656)
            if dborders:
                for dborder in dborders:
                    wb.insert_border_item(x, y, 7, dborder)
                continue

    # 4. Scatter cohesive forest groves, bushes, flowers, complete 1772 / 1791 / 1792+1793 boulders, palms, and cacti on Z=7
    for (x, y), gid in list(wb.grounds[7].items()):
        if (x, y) in wb.protected[7] or wb.items[7].get((x, y)):
            continue
        # Keep Espgard City interior clean (hand-decorated in build_espgard_city)
        if 32052 <= x <= 32145 and 32163 <= y <= 32247:
            continue

        h = (x * 73856093 ^ y * 19349663) & 0xFFFF
        # Coherent grove density wave so forests form natural clusters & glades instead of uniform grid noise
        grove = math.sin(x / 11.0) + math.cos(y / 11.0)

        if G_GRASS_BASE <= gid <= G_GRASS_BASE + 15:
            if grove > 0.45:
                if h % 11 == 0:
                    wb.add_item(x, y, 7, 3614 + (h % 9))   # Dense forest trees
                elif h % 13 == 0:
                    wb.add_item(x, y, 7, 3681 + (h % 2))   # Bushes & small fir saplings (RealOTS #1 & #2 items!)
                elif h % 29 == 0:
                    wb.add_item(x, y, 7, 3699)             # Blueberry bush
                elif h % 37 == 0:
                    wb.add_item(x, y, 7, 3654)             # Walkable moon flowers
            else:
                if h % 41 == 0:
                    wb.add_item(x, y, 7, 3681 + (h % 2))   # Meadow bush / sapling
                elif h % 53 == 0:
                    wb.add_item(x, y, 7, 3614 + (h % 7))   # Lone shade tree
                elif h % 31 == 0:
                    wb.add_item(x, y, 7, 3654 if h % 2 else 3656)  # Walkable meadow flowers
                elif h % 97 == 0:
                    wb.add_item(x, y, 7, 1772)             # Standalone 1x1 field boulder
                elif h % 139 == 0:
                    wb.add_pointed_boulder(x, y, 7, protect=False)  # Complete 2x2 boulder (1791)
                elif h % 173 == 0:
                    wb.add_flat_stone_pair(x, y, 7, protect=False)  # Complete 2x1 stone pair (1792+1793)
        elif gid == G_SAND:
            if h % 59 == 0:
                wb.add_item(x, y, 7, 3639 + (h % 2))       # Palm / coconut palm
            elif h % 83 == 0:
                wb.add_item(x, y, 7, 3637 + (h % 2))       # Desert cactus
            elif h % 127 == 0:
                wb.add_pointed_boulder(x, y, 7, protect=False)  # Complete 2x2 desert boulder (1791)
        elif gid == G_JUNGLE:
            if h % 19 == 0:
                wb.add_item(x, y, 7, 3639 + (h % 2))       # Jungle palm
            elif h % 23 == 0:
                wb.add_item(x, y, 7, 3685 + (h % 6))       # Lush swamp/jungle plants
            elif h % 47 == 0:
                wb.add_item(x, y, 7, 3675)                 # Jungle orchid
        elif gid == G_SNOW:
            if h % 37 == 0:
                wb.add_item(x, y, 7, 3614)                 # Snow-dusted fir tree
            elif h % 53 == 0:
                wb.add_item(x, y, 7, 3682)                 # Small fir sapling
            elif h % 97 == 0:
                wb.add_item(x, y, 7, 1772)                 # Standalone 1x1 frost boulder
        elif G_ROCK_SOIL <= gid <= G_ROCK_SOIL + 16:
            if h % 113 == 0:
                wb.add_pointed_boulder(x, y, 7, protect=False)  # Complete 2x2 rock boulder (1791)
            elif h % 149 == 0:
                wb.add_flat_stone_pair(x, y, 7, protect=False)  # Complete 2x1 flat stone pair (1792+1793)
            elif h % 79 == 0:
                wb.add_item(x, y, 7, 3623 + (h % 2))       # Charred dead tree
            elif h % 89 == 0:
                wb.add_item(x, y, 7, 1772)                 # Standalone 1x1 crag boulder


def write_sectors_and_monster_db(wb: WorldBuilder):
    """Write all .sec files in data/espgard/map/ and data/espgard/dat/monster.db.
    Also writes upper-floor roof/wall eave tiles where gid == 0 and idict[(x, y)] is non-empty!
    """
    MAP_DIR.mkdir(parents=True, exist_ok=True)
    DAT_DIR.mkdir(parents=True, exist_ok=True)

    for old in MAP_DIR.glob("*.sec"):
        old.unlink()

    sectors = defaultdict(list)
    total_tiles = 0
    all_z = sorted(set(wb.grounds.keys()) | set(wb.items.keys()))
    for z in all_z:
        gdict = wb.grounds[z]
        idict = wb.items[z]
        coords = set(gdict.keys()) | set(idict.keys())
        for (x, y) in coords:
            gid = gdict.get((x, y), 0)
            it_list = idict.get((x, y), [])
            if gid <= 0 and not it_list:
                continue
            sx, lx = divmod(x, 32)
            sy, ly = divmod(y, 32)
            if not (SX_MIN <= sx <= SX_MAX and SY_MIN <= sy <= SY_MAX):
                continue
            parts = []
            if gid > 0:
                parts.append(str(gid))
            if it_list:
                parts.extend(it_list)
            sectors[(sx, sy, z)].append((lx, ly, ", ".join(parts)))
            total_tiles += 1

    for (sx, sy, z), tile_list in sorted(sectors.items()):
        tile_list.sort(key=lambda t: (t[1], t[0]))
        sec_path = MAP_DIR / f"{sx:04d}-{sy:04d}-{z:02d}.sec"
        lines = [
            "# Tibia - graphical Multi-User-Dungeon",
            f"# Data for sector {sx}/{sy}/{z}",
            "",
        ]
        for lx, ly, content in tile_list:
            lines.append(f"{lx:02d}-{ly:02d}: Refresh, Content={{{content}}}")
        lines.append("")
        sec_path.write_text("\n".join(lines), encoding="ascii")

    print(f"  [world] Wrote {len(sectors)} sector (.sec) files ({total_tiles:,} tiles / sqm)")

    mdb_lines = [
        "# Espgard Monster Spawn Database",
        "# Format: Race X Y Z Radius Count Regen",
        "",
    ]
    for race, x, y, z, radius, count, regen in wb.spawns:
        mdb_lines.append(f"{race:4d} {x:5d} {y:5d} {z:2d} {radius:2d} {count:2d} {regen:4d}")
    mdb_lines.append("")
    (DAT_DIR / "monster.db").write_text("\n".join(mdb_lines), encoding="ascii")
    print(f"  [world] Wrote {len(wb.spawns):,} monster spawn homes to {DAT_DIR / 'monster.db'}")


def main():
    rng = random.Random(7702026)
    wb = WorldBuilder()
    generate_surface_biomes(wb, rng)
    build_espgard_city(wb)
    build_city_underworld(wb)
    build_regional_hunting_grounds(wb, rng)
    decorate_world_and_autotile(wb, rng)
    write_sectors_and_monster_db(wb)


if __name__ == "__main__":
    main()
