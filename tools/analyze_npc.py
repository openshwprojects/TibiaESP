import glob
import re

lhs_patterns = set()
rhs_actions = set()

for path in glob.glob('data/realots-map/npc/*.npc'):
    with open(path, 'r', encoding='latin1') as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            if '->' not in line:
                continue
            lhs, rhs = line.split('->', 1)
            for cond in lhs.split(','):
                cond = cond.strip()
                if not cond:
                    continue
                if cond.startswith('"'):
                    lhs_patterns.add('"STRING"')
                else:
                    base = re.sub(r'\d+', 'NUM', cond)
                    lhs_patterns.add(base)
            in_str = False
            curr = ''
            for c in rhs:
                if c == '"':
                    in_str = not in_str
                elif not in_str:
                    curr += c
            for act in curr.split(','):
                act = act.strip()
                if not act:
                    continue
                act_base = re.sub(r'\d+', 'NUM', act)
                rhs_actions.add(act_base)

print('=== LHS PATTERNS ===')
for p in sorted(lhs_patterns):
    print(' ', p)

print('=== RHS ACTIONS ===')
for a in sorted(rhs_actions):
    print(' ', a)
