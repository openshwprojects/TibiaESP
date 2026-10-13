import re

with open('data/rookgaard/dat/objects.srv', 'r', encoding='latin1') as f:
    text = f.read()

entries = text.split('TypeID      = ')
sources = []
containers = []
pools = []

for e in entries[1:]:
    lines = e.splitlines()
    type_id = int(lines[0].split('#')[0].strip())
    body = '\n'.join(lines[1:])
    name_m = re.search(r'Name\s+=\s+"([^"]+)"', body)
    name = name_m.group(1) if name_m else ''
    flags_m = re.search(r'Flags\s+=\s+\{([^}]+)\}', body)
    flags = [x.strip() for x in flags_m.group(1).split(',')] if flags_m else []
    attr_m = re.search(r'Attributes\s+=\s+\{([^}]+)\}', body)
    attr = attr_m.group(1) if attr_m else ''
    if 'LiquidSource' in flags:
        sources.append((type_id, name, attr))
    if 'LiquidContainer' in flags:
        containers.append((type_id, name, attr, 'Take' in flags))
    if 'LiquidPool' in flags:
        pools.append((type_id, name, attr))

print(f"LiquidSources ({len(sources)}):")
for s in sources:
    print(f"  ID {s[0]}: {s[1]} | {s[2]}")

print(f"\nLiquidContainers ({len(containers)}):")
for c in containers:
    print(f"  ID {c[0]}: {c[1]} | Take={c[3]} | {c[2]}")

print(f"\nLiquidPools ({len(pools)}):")
for p in pools:
    print(f"  ID {p[0]}: {p[1]} | {p[2]}")
