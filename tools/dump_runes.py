import zipfile, re

with zipfile.ZipFile('W:/Tibia/realots-schema-inc-players.zip', 'r') as z:
    with z.open('realots-schema-inc-players.sql') as f:
        content = f.read().decode('utf-8', errors='ignore')

def parse_sql_values(row_str):
    fields = []
    curr = []
    in_quote = False
    escaped = False
    for c in row_str:
        if in_quote:
            if escaped:
                curr.append(c)
                escaped = False
            elif c == '\\':
                escaped = True
            elif c == "'":
                in_quote = False
            else:
                curr.append(c)
        else:
            if c == "'":
                in_quote = True
            elif c == ',':
                fields.append("".join(curr).strip())
                curr = []
            else:
                curr.append(c)
    if curr:
        fields.append("".join(curr).strip())
    return fields

pattern = re.compile(r"INSERT INTO `spells` VALUES \((.*?)\);", re.DOTALL)
m = pattern.search(content)
if m:
    records = m.group(1).split('),(')
    rune_records = [r for r in records if "'Rune'" in r]
    print(f"Total Rune spells found: {len(rune_records)}\n")
    for rec in rune_records:
        fields = parse_sql_values(rec)
        key = fields[0]
        name = fields[1]
        words = fields[2]
        lvl = fields[5]
        mana = fields[6]
        voc = fields[9]
        soul = fields[11]
        mlvl = fields[12]
        charges = fields[13]
        print(f"{key:<20} | {name:<22} | {words:<20} | lvl:{lvl:<2} | mana:{mana:<4} | mlvl:{mlvl:<2} | soul:{soul:<2} | chg:{charges:<2} | voc:{voc}")
