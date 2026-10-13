with open('data/rookgaard/dat/moveuse.dat', 'r', encoding='latin1') as f:
    lines = f.readlines()

matches = []
for i, line in enumerate(lines):
    if any(k in line.lower() for k in ['liquid', 'pour', 'fill', 'empty', 'trough', 'bucket', 'vial', 'mug']):
        matches.append((i+1, line.strip()))

print(f"Total matching rules: {len(matches)}")
for m in matches[:50]:
    print(f"L{m[0]}: {m[1]}")
