import re

with open('data/realots-map/dat/objects.srv', 'r', encoding='latin-1') as f:
    text = f.read()

for m in re.finditer(r'TypeID\s*=\s*(\d+)[\s\S]*?Name\s*=\s*"([^"]*)"[\s\S]*?Flags\s*=\s*\{([^}]*NameDoor[^}]*)\}', text, re.I):
    type_id = int(m.group(1))
    name = m.group(2)
    flags = m.group(3)
    target = ""
    tm = re.search(r'Target\s*=\s*(\d+)', m.group(0))
    if tm:
        target = f"-> Target={tm.group(1)}"
    print(f"TypeID {type_id:<5}: {name:<20} {target:<18} | {flags}")
