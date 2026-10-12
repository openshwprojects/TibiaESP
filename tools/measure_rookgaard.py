import os
import glob

min_x, max_x = 31950, 32200
min_y, max_y = 32050, 32300
min_sx, max_sx = min_x // 32, max_x // 32
min_sy, max_sy = min_y // 32, max_y // 32

print("=== ROOKGAARD MAP SECTORS ===")
print("Rookgaard Tile Bounds: (%d..%d, %d..%d)" % (min_x, max_x, min_y, max_y))
print("Sector Range: X=[%04d..%04d], Y=[%04d..%04d]" % (min_sx, max_sx, min_sy, max_sy))

# All origmap
all_orig = glob.glob("data/realots-map/origmap/*.sec")
all_orig_size = sum(os.path.getsize(f) for f in all_orig)
print("Total World origmap: %d sectors, %s bytes (%.2f MB)" % (len(all_orig), f"{all_orig_size:,}", all_orig_size / (1024*1024)))

# Rookgaard origmap
rook_orig = []
for f in all_orig:
    base = os.path.basename(f)
    parts = base[:-4].split("-")
    if len(parts) == 3:
        sx, sy, sz = int(parts[0]), int(parts[1]), int(parts[2])
        if min_sx <= sx <= max_sx and min_sy <= sy <= max_sy:
            rook_orig.append(f)
rook_orig_size = sum(os.path.getsize(f) for f in rook_orig)
print("Rookgaard origmap:   %d sectors, %s bytes (%.2f MB)" % (len(rook_orig), f"{rook_orig_size:,}", rook_orig_size / (1024*1024)))

# All map snapshots
all_map = glob.glob("data/realots-map/map/*.sec")
all_map_size = sum(os.path.getsize(f) for f in all_map)
rook_map = []
for f in all_map:
    base = os.path.basename(f)
    parts = base[:-4].split("-")
    if len(parts) == 3:
        sx, sy, sz = int(parts[0]), int(parts[1]), int(parts[2])
        if min_sx <= sx <= max_sx and min_sy <= sy <= max_sy:
            rook_map.append(f)
rook_map_size = sum(os.path.getsize(f) for f in rook_map)
print("Rookgaard map (snap):%d sectors, %s bytes (%.2f MB)" % (len(rook_map), f"{rook_map_size:,}", rook_map_size / (1024*1024)))

# Rookgaard monster.db filtering
print("\n=== MONSTER.DB ===")
full_monster_db = "data/realots-map/dat/monster.db"
full_mdb_size = os.path.getsize(full_monster_db)
rook_lines = []
rook_home_count = 0
header = []
current_header = ""
with open(full_monster_db, "r") as f:
    for line in f:
        if line.startswith("#"):
            if "======" in line:
                current_header = line
            else:
                header.append(line)
            continue
        parts = line.split()
        if len(parts) >= 7:
            try:
                x = int(parts[1])
                y = int(parts[2])
                if min_x <= x <= max_x and min_y <= y <= max_y:
                    if current_header:
                        rook_lines.append(current_header)
                        current_header = ""
                    rook_lines.append(line)
                    rook_home_count += 1
            except ValueError:
                pass

rook_mdb_content = "".join(header) + "".join(rook_lines)
rook_mdb_size = len(rook_mdb_content.encode("utf-8"))
print("Total monster.db:     %s bytes (%.2f KB)" % (f"{full_mdb_size:,}", full_mdb_size / 1024))
print("Rookgaard monster.db: %d homes, %s bytes (%.2f KB)" % (rook_home_count, f"{rook_mdb_size:,}", rook_mdb_size / 1024))

# Rookgaard Monsters
print("\n=== MONSTERS (.mon) ===")
# Find which races appear in Rookgaard monster.db
rook_races = set()
for line in rook_lines:
    if line.startswith("#"):
        continue
    parts = line.split()
    if len(parts) >= 7:
        try:
            rook_races.add(int(parts[0]))
        except ValueError:
            pass

# Human race 1 is also required
rook_races.add(1)

# Find race definitions
all_mon = glob.glob("data/realots-map/mon/*.mon")
all_mon_size = sum(os.path.getsize(f) for f in all_mon)
rook_mon = []
for f in all_mon:
    with open(f, "r", errors="ignore") as mf:
        content = mf.read()
        for line in content.splitlines():
            line = line.strip()
            if line.startswith("Race"):
                eq = line.find("=")
                if eq != -1:
                    try:
                        race_id = int(line[eq+1:].strip())
                        if race_id in rook_races:
                            rook_mon.append(f)
                    except ValueError:
                        pass
                break

rook_mon = list(set(rook_mon))
rook_mon.sort()
rook_mon_size = sum(os.path.getsize(f) for f in rook_mon)
print("Total Monsters (.mon):     %d files, %s bytes (%.2f KB)" % (len(all_mon), f"{all_mon_size:,}", all_mon_size / 1024))
print("Rookgaard Monsters (.mon): %d files, %s bytes (%.2f KB)" % (len(rook_mon), f"{rook_mon_size:,}", rook_mon_size / 1024))
print("Monsters included: " + ", ".join(os.path.basename(f)[:-4] for f in rook_mon))

# NPCs
print("\n=== NPCS (.npc) ===")
all_npcs = glob.glob("data/realots-map/npc/*.npc")
all_npc_size = sum(os.path.getsize(f) for f in all_npcs)
print("Rookgaard NPCs (19):       %d files, %s bytes (%.2f KB)" % (len(all_npcs), f"{all_npc_size:,}", all_npc_size / 1024))

# Other dat files
print("\n=== OTHER DAT FILES ===")
objects_srv_size = os.path.getsize("data/realots-map/dat/objects.srv")
map_dat_size = os.path.getsize("data/realots-map/dat/map.dat")
moveuse_size = os.path.getsize("data/realots-map/dat/moveuse.dat")
print("objects.srv: %s bytes (%.2f KB)" % (f"{objects_srv_size:,}", objects_srv_size / 1024))
print("map.dat:     %s bytes (%.2f KB)" % (f"{map_dat_size:,}", map_dat_size / 1024))
print("moveuse.dat: %s bytes (%.2f KB)" % (f"{moveuse_size:,}", moveuse_size / 1024))

# Total comparison
total_full = all_orig_size + all_map_size + full_mdb_size + all_mon_size + all_npc_size + objects_srv_size + map_dat_size + moveuse_size
total_rook = rook_orig_size + rook_mdb_size + rook_mon_size + all_npc_size + objects_srv_size + map_dat_size + moveuse_size
total_rook_with_snap = total_rook + rook_map_size

print("\n==========================================")
print("TOTAL FULL REALOTS DATASET:   %s bytes (%.2f MB)" % (f"{total_full:,}", total_full / (1024*1024)))
print("TOTAL ROOKGAARD-ONLY DATASET: %s bytes (%.2f MB)" % (f"{total_rook:,}", total_rook / (1024*1024)))
print("WITH SNAPSHOT MAPS INCLUDED:  %s bytes (%.2f MB)" % (f"{total_rook_with_snap:,}", total_rook_with_snap / (1024*1024)))
print("==========================================")
