import re

with open('data/realots-map/dat/objects.srv', 'r', encoding='latin-1') as f:
    text = f.read()

for m in re.finditer(r'TypeID\s*=\s*(\d+)[\s\S]*?Name\s*=\s*"([^"]*chest[^"]*)"', text, re.I):
    print(m.group(1), m.group(2))
