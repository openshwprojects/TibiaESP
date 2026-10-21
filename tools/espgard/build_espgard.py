#!/usr/bin/env python3
"""Master builder & validator for the standalone Espgard server dataset (data/espgard/).

    python tools/espgard/build_espgard.py

1. objects.srv (the 7.70 item catalogue the map refers to)
2. monsters (.mon), needed by the world for its spawn races
3. the world (world_v2.py): map sectors, monster.db and layout.json
4. NPCs, homes and travel targets taken from layout.json
5. moveuse.dat, map.dat, houses.dat - houses and marks from layout.json
6. world.pak, the compressed sector archive the server streams from

terrain_rules.json (learned from the original map by terrain_learn.py) is
part of the tools and only needs relearning when the learner changes.
"""

import glob
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools" / "espgard"))

import gen_dat
import gen_monsters
import gen_npcs
import world_v2
import pack_map

ESPGARD = ROOT / "data" / "espgard"


def main():
    print("=" * 72)
    print("BUILDING STANDALONE ESPGARD DATASET (data/espgard/)")
    print("=" * 72)

    print("\n[1/6] Item catalogue ...")
    gen_dat.generate_objects_srv(str(ESPGARD / "dat" / "objects.srv"))

    print("\n[2/6] Monsters ...")
    gen_monsters.main()

    print("\n[3/6] World: terrain, town, caves, spawns ...")
    world_v2.main()

    print("\n[4/6] NPCs ...")
    gen_npcs.main()

    print("\n[5/6] moveuse.dat, map.dat, houses ...")
    gen_dat.generate_moveuse_dat(str(ESPGARD / "dat" / "moveuse.dat"))
    gen_dat.generate_map_dat(str(ESPGARD / "dat" / "map.dat"))
    gen_dat.generate_circles_dat(str(ESPGARD / "dat" / "circles.dat"))
    gen_dat.generate_houses_dat(str(ESPGARD / "dat"))
    for cache in ("houses_idx.bin", "mon_idx.bin", "npc_idx.bin"):
        stale = ESPGARD / cache
        if stale.exists():
            stale.unlink()

    print("\n[6/6] world.pak ...")
    sec_files = sorted(glob.glob(str(ESPGARD / "map" / "*.sec")))
    pak_path = str(ESPGARD / "world.pak")
    assert len(sec_files) <= 2048, f"Too many sectors for PAK_MAX_ENTRIES: {len(sec_files)}"
    ok = pack_map.pack_files(sec_files, pak_path, compression_level=9)
    assert ok, "Failed to pack world.pak"

    print("\n" + "=" * 72)
    print("ESPGARD BUILD SUMMARY")
    print("=" * 72)
    print(f"  Monsters (.mon) : {len(list((ESPGARD / 'mon').glob('*.mon')))}")
    print(f"  NPCs (.npc)     : {len(list((ESPGARD / 'npc').glob('*.npc')))} (+ gen-bank.ndb)")
    print(f"  Sectors (.sec)  : {len(sec_files)}")
    print(f"  world.pak size  : {os.path.getsize(pak_path):,} bytes")
    print("=" * 72)


if __name__ == "__main__":
    main()
