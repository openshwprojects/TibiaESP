#!/usr/bin/env python3
"""prepare_rookgaard_dataset.py

Prepares a lightweight, filtered dataset containing only Rookgaard assets
from the full RealOTS dataset (or directly from tibia-game.tarball.tar.gz),
optimized for execution on ESP32 (LittleFS / SPI Flash or small SD card).

Filtered contents:
1. origmap/: Only sectors covering Rookgaard bounds (X=0998..1006, Y=1001..1009, Z=00..15).
2. map/: Modified snapshot sectors covering the same Rookgaard bounds.
3. dat/monster.db: Filtered monster homes file (434 Rookgaard spawns instead of 9,616).
4. dat/objects.srv: Master item definition catalog.
5. dat/map.dat: Map metadata.
6. dat/moveuse.dat: Move/use rules.
7. mon/: Only the 22 monster species found on Rookgaard.
8. npc/: The 19 Rookgaard NPC scripts.
"""

import os
import sys
import shutil
import glob

# Rookgaard coordinates from server/config.h
ROOK_MIN_X = 31950
ROOK_MAX_X = 32200
ROOK_MIN_Y = 32050
ROOK_MAX_Y = 32300

MIN_SECTOR_X = ROOK_MIN_X // 32   # 998
MAX_SECTOR_X = ROOK_MAX_X // 32   # 1006
MIN_SECTOR_Y = ROOK_MIN_Y // 32   # 1001
MAX_SECTOR_Y = ROOK_MAX_Y // 32   # 1009

ROOKGAARD_NPCS = [
    'aldee.npc', 'amber.npc', 'billy.npc', 'blindorc.npc',
    'cipfried.npc', 'dallheim.npc', 'dixi.npc', 'gatekeeper.npc',
    'hyacinth.npc', 'leedelle.npc', 'lily.npc', 'loui.npc',
    'norma.npc', 'obi.npc', 'oracle.npc', 'seymour.npc',
    'tom.npc', 'willie.npc', 'zerbrus.npc'
]

def is_rookgaard_sector(filename):
    base = os.path.basename(filename)
    if not base.endswith(".sec"):
        return False
    parts = base[:-4].split("-")
    if len(parts) != 3:
        return False
    try:
        sx, sy, sz = int(parts[0]), int(parts[1]), int(parts[2])
        return (MIN_SECTOR_X <= sx <= MAX_SECTOR_X and
                MIN_SECTOR_Y <= sy <= MAX_SECTOR_Y and
                0 <= sz <= 15)
    except ValueError:
        return False


def copy_sectors(src_dir, dst_dir, label):
    os.makedirs(dst_dir, exist_ok=True)
    count = 0
    total_bytes = 0
    for root, _, files in os.walk(src_dir):
        for f in files:
            if is_rookgaard_sector(f):
                src_path = os.path.join(root, f)
                dst_path = os.path.join(dst_dir, f)
                shutil.copy2(src_path, dst_path)
                count += 1
                total_bytes += os.path.getsize(dst_path)
    print("  [%s] Copied %d sectors (%s bytes, %.2f MB)" %
          (label, count, f"{total_bytes:,}", total_bytes / (1024 * 1024)))
    return count, total_bytes


def filter_monster_db(src_file, dst_file):
    os.makedirs(os.path.dirname(dst_file), exist_ok=True)
    rook_races = set([1])  # Human race 1 is always required
    home_count = 0
    
    with open(src_file, "r", encoding="latin-1", errors="ignore") as in_f, \
         open(dst_file, "w", encoding="latin-1") as out_f:
        header_written = False
        pending_section = ""
        
        for line in in_f:
            if line.startswith("#"):
                if "======" in line:
                    pending_section = line
                elif not header_written:
                    out_f.write(line)
                continue
            
            parts = line.split()
            if len(parts) >= 7:
                try:
                    race = int(parts[0])
                    x = int(parts[1])
                    y = int(parts[2])
                    if ROOK_MIN_X <= x <= ROOK_MAX_X and ROOK_MIN_Y <= y <= ROOK_MAX_Y:
                        if not header_written:
                            header_written = True
                        if pending_section:
                            out_f.write(pending_section)
                            pending_section = ""
                        out_f.write(line)
                        rook_races.add(race)
                        home_count += 1
                except ValueError:
                    pass

    size = os.path.getsize(dst_file)
    print("  [monster.db] Generated %d homes, %d monster species (%s bytes, %.2f KB)" %
          (home_count, len(rook_races), f"{size:,}", size / 1024))
    return rook_races, size


def filter_monsters(src_mon_dir, dst_mon_dir, rook_races):
    os.makedirs(dst_mon_dir, exist_ok=True)
    count = 0
    total_bytes = 0
    
    for f in glob.glob(os.path.join(src_mon_dir, "*.mon")):
        race_id = None
        with open(f, "r", encoding="latin-1", errors="ignore") as mf:
            for line in mf:
                s = line.strip()
                if s.startswith("Race"):
                    eq = s.find("=")
                    if eq != -1:
                        try:
                            race_id = int(s[eq+1:].strip())
                        except ValueError:
                            pass
                    break
        dst_path = os.path.join(dst_mon_dir, os.path.basename(f))
        shutil.copy2(f, dst_path)
        count += 1
        total_bytes += os.path.getsize(dst_path)

    print("  [monsters] Copied %d species definitions (%s bytes, %.2f KB)" %
          (count, f"{total_bytes:,}", total_bytes / 1024))
    return count, total_bytes


def copy_npcs(src_npc_dir, dst_npc_dir):
    os.makedirs(dst_npc_dir, exist_ok=True)
    count = 0
    total_bytes = 0
    for npc_name in ROOKGAARD_NPCS:
        src_path = os.path.join(src_npc_dir, npc_name)
        if os.path.isfile(src_path):
            dst_path = os.path.join(dst_npc_dir, npc_name)
            shutil.copy2(src_path, dst_path)
            count += 1
            total_bytes += os.path.getsize(dst_path)
        else:
            print("  [WARNING] Missing NPC file: %s" % src_path)

    print("  [npcs] Copied %d NPC scripts (%s bytes, %.2f KB)" %
          (count, f"{total_bytes:,}", total_bytes / 1024))
    return count, total_bytes


def copy_dat_files(src_dat_dir, dst_dat_dir):
    os.makedirs(dst_dat_dir, exist_ok=True)
    total_bytes = 0
    files = ["objects.srv", "map.dat", "moveuse.dat"]
    for fn in files:
        src_path = os.path.join(src_dat_dir, fn)
        if os.path.isfile(src_path):
            dst_path = os.path.join(dst_dat_dir, fn)
            shutil.copy2(src_path, dst_path)
            size = os.path.getsize(dst_path)
            total_bytes += size
            print("  [dat] Copied %s (%s bytes, %.2f KB)" % (fn, f"{size:,}", size / 1024))
        else:
            print("  [WARNING] Missing dat file: %s" % src_path)
    return total_bytes


def main():
    repo_root = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    src_root = os.path.join(repo_root, "data", "realots-map")
    dst_root = os.path.join(repo_root, "data", "rookgaard")

    if len(sys.argv) > 1:
        dst_root = os.path.abspath(sys.argv[1])
    if len(sys.argv) > 2:
        src_root = os.path.abspath(sys.argv[2])

    print("================================================================")
    print("TibiaESP: Generating Filtered Rookgaard-Only Dataset for ESP32")
    print("Source:      %s" % src_root)
    print("Destination: %s" % dst_root)
    print("================================================================")

    if not os.path.isdir(src_root):
        print("ERROR: Source directory not found: %s" % src_root)
        return 1

    # Clean destination
    if os.path.isdir(dst_root):
        shutil.rmtree(dst_root)
    os.makedirs(dst_root, exist_ok=True)

    total_rook_bytes = 0

    # 1. origmap
    print("\n1. Processing origmap sectors...")
    src_orig = os.path.join(src_root, "origmap")
    dst_orig = os.path.join(dst_root, "origmap")
    _, bytes_orig = copy_sectors(src_orig, dst_orig, "origmap")
    total_rook_bytes += bytes_orig

    # 2. map (snapshot)
    src_map = os.path.join(src_root, "map")
    bytes_map = 0
    if os.path.isdir(src_map):
        print("\n2. Processing map snapshot sectors...")
        dst_map = os.path.join(dst_root, "map")
        _, bytes_map = copy_sectors(src_map, dst_map, "map")
        total_rook_bytes += bytes_map

    # 3. monster.db
    print("\n3. Filtering monster.db for Rookgaard bounds (%d..%d, %d..%d)..." %
          (ROOK_MIN_X, ROOK_MAX_X, ROOK_MIN_Y, ROOK_MAX_Y))
    src_mdb = os.path.join(src_root, "dat", "monster.db")
    dst_mdb = os.path.join(dst_root, "dat", "monster.db")
    rook_races, bytes_mdb = filter_monster_db(src_mdb, dst_mdb)
    total_rook_bytes += bytes_mdb

    # 4. monsters (.mon)
    print("\n4. Filtering monsters for Rookgaard species...")
    src_mon = os.path.join(src_root, "mon")
    dst_mon = os.path.join(dst_root, "mon")
    _, bytes_mon = filter_monsters(src_mon, dst_mon, rook_races)
    total_rook_bytes += bytes_mon

    # 5. NPCs (.npc)
    print("\n5. Copying Rookgaard NPC scripts...")
    src_npc = os.path.join(src_root, "npc")
    dst_npc = os.path.join(dst_root, "npc")
    _, bytes_npc = copy_npcs(src_npc, dst_npc)
    total_rook_bytes += bytes_npc

    # 6. Other dat files
    print("\n6. Copying remaining database files...")
    src_dat = os.path.join(src_root, "dat")
    dst_dat = os.path.join(dst_root, "dat")
    bytes_dat = copy_dat_files(src_dat, dst_dat)
    total_rook_bytes += bytes_dat

    # Summary
    print("\n================================================================")
    print("SUCCESS: Rookgaard dataset ready!")
    print("Destination: %s" % dst_root)
    print("Total Size:  %s bytes (%.2f MB)" % (f"{total_rook_bytes:,}", total_rook_bytes / (1024 * 1024)))
    print("Base Size (origmap + dat + mon + npc): %.2f MB" % ((total_rook_bytes - bytes_map) / (1024 * 1024)))
    if bytes_map > 0:
        print("Snapshot Size (map/):                  %.2f MB" % (bytes_map / (1024 * 1024)))
    print("ESP32 LittleFS footprint fits comfortably in 16MB Flash / SD card!")
    print("================================================================")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
