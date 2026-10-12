import glob
import re

specs = set()
for p in glob.glob('data/realots-map/npc/*.npc'):
    with open(p, 'r', encoding='latin1') as f:
        for line in f:
            for s in re.findall(r'"([^"]*)"', line):
                for m in re.findall(r'%[A-Za-z]', s):
                    specs.add(m)
print('Format specifiers in strings:', sorted(specs))
