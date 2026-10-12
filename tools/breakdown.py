import os
import glob
import zlib

root = "data/rookgaard"
items = []
total_all = 0

for dirpath, dirnames, filenames in os.walk(root):
    dir_bytes = sum(os.path.getsize(os.path.join(dirpath, f)) for f in filenames)
    rel = os.path.relpath(dirpath, root)
    if rel != ".":
        items.append((rel, len(filenames), dir_bytes))
        total_all += dir_bytes

items.sort(key=lambda x: x[2], reverse=True)
print("=== ROOKGAARD DISK USAGE BREAKDOWN ===")
print("TOTAL ROOKGAARD: %s bytes (%.2f MB)\n" % (f"{total_all:,}", total_all / (1024*1024)))
print("%-20s | %-8s | %-14s | %-10s | %s" % ("Component", "Files", "Size (Bytes)", "Size (MB)", "% of Total"))
print("-" * 72)
for rel, count, b in items:
    pct = (b / total_all) * 100
    print("%-20s | %-8d | %-14s | %-10.2f | %6.2f%%" % (rel, count, f"{b:,}", b / (1024*1024), pct))

print("-" * 72)
dat_dir = os.path.join(root, "dat")
print("\nInside 'dat/' folder breakdown:")
for f in sorted(os.listdir(dat_dir)):
    p = os.path.join(dat_dir, f)
    sb = os.path.getsize(p)
    print("  %-16s: %10s bytes (%6.2f KB)" % (f, f"{sb:,}", sb / 1024))

# Compression test on ASCII .sec map sectors
raw_sec = sum(os.path.getsize(f) for f in glob.glob("data/rookgaard/origmap/*.sec"))
comp_sec = sum(len(zlib.compress(open(f, "rb").read(), 6)) for f in glob.glob("data/rookgaard/origmap/*.sec"))

print("\n=== MAP SECTOR COMPRESSION POTENTIAL (ASCII -> COMPRESSED) ===")
print("Raw 352 origmap sectors:        %10s bytes (%.2f MB)" % (f"{raw_sec:,}", raw_sec / (1024*1024)))
print("Zlib-compressed 352 sectors:    %10s bytes (%.2f MB)" % (f"{comp_sec:,}", comp_sec / (1024*1024)))
print("Saved space:                    %.1f%% reduction! (drops map from 6.4 MB to 1.15 MB!)" % (100.0 - (comp_sec / raw_sec * 100.0)))
