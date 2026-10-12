import glob
import os
import filecmp

map_files = glob.glob("data/rookgaard/map/*.sec")
orig_files = glob.glob("data/rookgaard/origmap/*.sec")

diff_count = 0
same_count = 0
missing_orig = 0
diff_bytes = 0

for mf in map_files:
    base = os.path.basename(mf)
    of = os.path.join("data/rookgaard/origmap", base)
    if not os.path.exists(of):
        missing_orig += 1
    elif filecmp.cmp(mf, of, shallow=False):
        same_count += 1
    else:
        diff_count += 1
        diff_bytes += os.path.getsize(mf)

print(f"Total sectors checked: {len(map_files)}")
print(f"Identical sectors (100% duplicate): {same_count}")
print(f"Actually modified sectors:          {diff_count} ({diff_bytes:,} bytes, {diff_bytes / 1024:.2f} KB)")
print(f"Only in map:                        {missing_orig}")
