import os, re

# Scan Rookgaard origmap sectors for containers on tiles
sec_files = [f for f in os.listdir('data/realots-map/origmap') if f.endswith('.sec')]
found_containers = []

for f in sec_files:
    parts = f[:-4].split('-')
    if len(parts) != 3: continue
    sx, sy, sz = int(parts[0]), int(parts[1]), int(parts[2])
    if not (998 <= sx <= 1006 and 1001 <= sy <= 1009): continue
    filepath = os.path.join('data/realots-map/origmap', f)
    with open(filepath, 'r', encoding='latin-1') as sfile:
        for line in sfile:
            if 'Content={' in line and ('Content={' in line[line.find('Content={')+9:] or 'Container' in line or '247' in line or '248' in line or '174' in line):
                m = re.match(r'(\d+)-(\d+):.*Content=\{(.*)\}', line)
                if not m: continue
                xo, yo = int(m.group(1)), int(m.group(2))
                x = sx * 32 + xo
                y = sy * 32 + yo
                found_containers.append(((x, y, sz), m.group(3).strip()))

print(f"Found {len(found_containers)} container tiles in Rookgaard:")
for pos, content in found_containers[:20]:
    print(pos, content[:100])
