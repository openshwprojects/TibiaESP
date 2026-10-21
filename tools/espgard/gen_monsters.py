#!/usr/bin/env python3
"""Generate clean-room Tibia 7.70 monster definitions (.mon) for Espgard.

Starts with Rookgaard starter fauna and expands to 95+ creatures across
forests, mountains, swamps, deserts, jungles, ice peaks, undead crypts,
dwarven mines, dragon lairs, demon pits, and 6 unique Espgard bosses.
"""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ESPGARD_MON = ROOT / "data" / "espgard" / "mon"


def fmt_outfit(outfit):
    if isinstance(outfit, int):
        return f"({outfit}, 0-0-0-0)"
    look_type, head, body, legs, feet = outfit
    return f"({look_type}, {head}-{body}-{legs}-{feet})"


def render_monster(m):
    lines = [
        "# Espgard Clean-Room Monster Definition (Tibia 7.70 Format)",
        f"RaceNumber = {m['race']}",
        f'Name       = "{m["name"]}"',
        f'Article    = "{m.get("article", "a")}"',
        f"Outfit     = {fmt_outfit(m['outfit'])}",
    ]
    if "corpses" in m:
        c1, c2 = m["corpses"]
        lines.append(f"Corpses    = {c1}, {c2}")
    else:
        lines.append(f"Corpse     = {m['corpse']}")
    lines.extend([
        f"Blood      = {m.get('blood', 'Blood')}",
        f"Experience = {m['exp']}",
        f"SummonCost = {m.get('summon', 0)}",
        f"FleeThreshold = {m.get('flee', 0)}",
        f"Attack     = {m['atk']}",
        f"Defend     = {m['def']}",
        f"Armor      = {m['arm']}",
        f"Poison     = {m.get('poison', 0)}",
        f"LoseTarget = {m.get('lose_target', 10)}",
        f"Strategy   = ({m.get('strat', '100, 0, 0, 0')})",
        "",
    ])

    flags = m.get("flags", ["KickBoxes"])
    lines.append("Flags      = {" + ",\n              ".join(flags) + "}")
    lines.append("")

    hp = m["hp"]
    spd = m["spd"]
    cap = m.get("cap", 200)
    fist = m["fist"]
    lines.extend([
        f"Skills     = {{(HitPoints, {hp}, 0, {hp}, 0, 0, 0),",
        f"              (GoStrength, {spd}, 0, {spd}, 0, 0, 0),",
        f"              (CarryStrength, {cap}, 0, {cap}, 0, 0, 0),",
        f"              (FistFighting, {fist}, {fist}, {fist}, 50, 100, 1)}}",
        "",
    ])

    if m.get("spells"):
        lines.append("Spells     = {" + ",\n              ".join(m["spells"]) + "}")
        lines.append("")

    if m.get("talk"):
        quoted = [f'"{t}"' for t in m["talk"]]
        lines.append("Talk       = {" + ",\n              ".join(quoted) + "}")
        lines.append("")

    if m.get("loot"):
        loot_strs = [f"({item_id}, {amt}, {prob})" for item_id, amt, prob in m["loot"]]
        lines.append("Inventory  = {" + ",\n              ".join(loot_strs) + "}")
        lines.append("")

    return "\n".join(lines)


MONSTERS = [
    # =========================================================================
    # 0. Player Base Template
    # =========================================================================
    {
        "stem": "human", "race": 1, "name": "human", "article": "a",
        "outfit": (128, 58, 68, 109, 115), "corpses": (4240, 4247),
        "exp": 0, "hp": 150, "spd": 75, "cap": 400, "atk": 10, "def": 10, "arm": 5, "fist": 10,
        "flags": ["KickBoxes"],
    },

    # =========================================================================
    # 1. Rookgaard & Starter Fauna (Tier 0 - Tier 1)
    # =========================================================================
    {
        "stem": "sheep", "race": 14, "name": "sheep", "article": "a",
        "outfit": 14, "corpse": 3994, "exp": 0, "summon": 250, "flee": 20,
        "hp": 20, "spd": 18, "atk": 0, "def": 2, "arm": 1, "fist": 5,
        "flags": ["Unpushable"], "talk": ["Maeh"],
        "loot": [(3577, 4, 750)],
    },
    {
        "stem": "blacksheep", "race": 13, "name": "black sheep", "article": "a",
        "outfit": 13, "corpse": 4002, "exp": 0, "summon": 250, "flee": 20,
        "hp": 20, "spd": 18, "atk": 0, "def": 2, "arm": 1, "fist": 5,
        "flags": ["Unpushable"], "talk": ["Maeh"],
        "loot": [(3577, 4, 750)],
    },
    {
        "stem": "deer", "race": 31, "name": "deer", "article": "a",
        "outfit": 31, "corpse": 4011, "exp": 0, "summon": 260, "flee": 25,
        "hp": 25, "spd": 58, "atk": 1, "def": 2, "arm": 2, "fist": 5,
        "loot": [(3577, 4, 800), (3582, 2, 550)],
    },
    {
        "stem": "rabbit", "race": 74, "name": "rabbit", "article": "a",
        "outfit": 74, "corpse": 4173, "exp": 0, "summon": 220, "flee": 15,
        "hp": 15, "spd": 52, "atk": 0, "def": 1, "arm": 1, "fist": 5,
        "loot": [(3577, 2, 700), (3595, 2, 350)],
    },
    {
        "stem": "dog", "race": 32, "name": "dog", "article": "a",
        "outfit": 32, "corpse": 4018, "exp": 0, "summon": 220, "flee": 20,
        "hp": 20, "spd": 42, "atk": 0, "def": 2, "arm": 1, "fist": 5,
        "talk": ["Wuff wuff"],
    },
    {
        "stem": "pig", "race": 60, "name": "pig", "article": "a",
        "outfit": 60, "corpse": 4112, "exp": 0, "summon": 255, "flee": 25,
        "hp": 25, "spd": 24, "atk": 0, "def": 2, "arm": 1, "fist": 5,
        "talk": ["Oink"],
        "loot": [(3577, 4, 850), (3582, 1, 350)],
    },
    {
        "stem": "rat", "race": 21, "name": "rat", "article": "a",
        "outfit": 21, "corpse": 3994, "exp": 5, "summon": 220, "flee": 3,
        "hp": 20, "spd": 28, "atk": 4, "def": 3, "arm": 1, "fist": 12,
        "talk": ["Meep!"],
        "loot": [(3031, 4, 800), (3607, 1, 450)],
    },
    {
        "stem": "caverat", "race": 56, "name": "cave rat", "article": "a",
        "outfit": 56, "corpse": 4097, "exp": 10, "summon": 250, "flee": 5,
        "hp": 30, "spd": 34, "atk": 7, "def": 5, "arm": 2, "fist": 15,
        "talk": ["Meeeeep!", "Meep!"],
        "loot": [(3031, 7, 850), (3607, 1, 500), (3598, 1, 120), (3492, 2, 250)],
    },
    {
        "stem": "snake", "race": 28, "name": "snake", "article": "a",
        "outfit": 28, "corpse": 3998, "blood": "Slime", "exp": 10, "summon": 205,
        "hp": 15, "spd": 26, "atk": 6, "def": 4, "arm": 1, "poison": 12, "fist": 14,
        "flags": ["NoPoison"], "talk": ["Zzzzzzt"],
    },
    {
        "stem": "spider", "race": 30, "name": "spider", "article": "a",
        "outfit": 30, "corpse": 4007, "blood": "Slime", "exp": 12, "summon": 210, "flee": 4,
        "hp": 20, "spd": 38, "atk": 7, "def": 5, "arm": 2, "fist": 15,
        "loot": [(3031, 5, 700)],
    },
    {
        "stem": "bug", "race": 45, "name": "bug", "article": "a",
        "outfit": 45, "corpse": 4059, "blood": "Slime", "exp": 18, "summon": 250,
        "hp": 29, "spd": 40, "atk": 8, "def": 6, "arm": 2, "fist": 16,
        "loot": [(3031, 10, 750), (3590, 3, 250)],
    },
    {
        "stem": "poisonspider", "race": 36, "name": "poison spider", "article": "a",
        "outfit": 36, "corpse": 4027, "blood": "Slime", "exp": 22, "summon": 270, "flee": 5,
        "hp": 26, "spd": 44, "atk": 10, "def": 6, "arm": 2, "poison": 18, "fist": 18,
        "flags": ["NoPoison"],
        "loot": [(3031, 6, 650)],
    },
    {
        "stem": "wolf", "race": 27, "name": "wolf", "article": "a",
        "outfit": 27, "corpse": 3997, "exp": 18, "summon": 255, "flee": 8,
        "hp": 25, "spd": 46, "atk": 11, "def": 6, "arm": 2, "fist": 18,
        "talk": ["Yoooohhuuuu!", "Grrrrrrr"],
        "loot": [(3577, 2, 700), (3492, 2, 200)],
    },
    {
        "stem": "winterwolf", "race": 52, "name": "winter wolf", "article": "a",
        "outfit": 52, "corpse": 4079, "exp": 20, "summon": 260, "flee": 8,
        "hp": 30, "spd": 48, "atk": 13, "def": 7, "arm": 2, "fist": 19,
        "talk": ["Yoooohhuuuu!"],
        "loot": [(3577, 2, 700)],
    },
    {
        "stem": "wasp", "race": 44, "name": "wasp", "article": "a",
        "outfit": 44, "corpse": 4055, "blood": "Slime", "exp": 24, "summon": 280,
        "hp": 35, "spd": 78, "atk": 12, "def": 8, "arm": 4, "poison": 25, "fist": 20,
        "flags": ["NoPoison"], "talk": ["Bssssss"],
    },
    {
        "stem": "troll", "race": 15, "name": "troll", "article": "a",
        "outfit": 15, "corpse": 3989, "exp": 20, "summon": 290, "flee": 12,
        "hp": 50, "spd": 32, "atk": 12, "def": 8, "arm": 6, "fist": 19,
        "flags": ["KickBoxes"],
        "talk": ["Grrrr", "Groar", "Gruntz!", "Hmmm, bugs", "Hmmm, dogs"],
        "loot": [(3031, 12, 750), (3577, 1, 400), (3268, 1, 180), (3355, 1, 120),
                 (3358, 1, 100), (3552, 1, 100), (3412, 1, 140), (3277, 1, 200),
                 (3003, 1, 80), (2854, 1, 100)],
    },
    {
        "stem": "frosttroll", "race": 53, "name": "frost troll", "article": "a",
        "outfit": 53, "corpse": 4083, "exp": 23, "summon": 300, "flee": 12,
        "hp": 55, "spd": 34, "atk": 13, "def": 9, "arm": 7, "fist": 20,
        "flags": ["KickBoxes"],
        "talk": ["Brrrr", "Broar!"],
        "loot": [(3031, 12, 750), (3578, 1, 500), (3277, 1, 220), (3294, 1, 140),
                 (3412, 1, 150), (3378, 1, 80)],
    },
    {
        "stem": "swamptroll", "race": 76, "name": "swamp troll", "article": "a",
        "outfit": 76, "corpse": 4179, "exp": 25, "summon": 320, "flee": 12,
        "hp": 55, "spd": 34, "atk": 13, "def": 9, "arm": 6, "poison": 15, "fist": 20,
        "flags": ["KickBoxes"],
        "talk": ["Grrrr", "Groar!", "Me strong! Measted!"],
        "loot": [(3031, 12, 750), (3578, 1, 550), (3267, 1, 180), (3552, 1, 120),
                 (2920, 1, 150), (3484, 1, 60)],
    },
    {
        "stem": "goblin", "race": 61, "name": "goblin", "article": "a",
        "outfit": 61, "corpse": 4116, "exp": 25, "summon": 290, "flee": 12,
        "hp": 50, "spd": 38, "atk": 11, "def": 8, "arm": 6, "fist": 18,
        "flags": ["KickBoxes", "DistanceFighting"],
        "spells": ["victim (5, 11, 0) -> damage (1, 10, 4) : 18"],
        "talk": ["Me have him!", "Zig Zag! Gobo attack!", "Help! Goblinkiller!"],
        "loot": [(3031, 9, 750), (1781, 3, 350), (3267, 1, 180), (3337, 1, 140),
                 (3355, 1, 120), (3361, 1, 100), (3294, 1, 90), (3578, 1, 200)],
    },
    {
        "stem": "bear", "race": 16, "name": "bear", "article": "a",
        "outfit": 16, "corpse": 3993, "exp": 23, "summon": 300, "flee": 10,
        "hp": 80, "spd": 36, "atk": 17, "def": 10, "arm": 6, "fist": 22,
        "talk": ["Grrrr", "Groar"],
        "loot": [(3577, 4, 800), (3582, 3, 600), (3492, 2, 200)],
    },
    {
        "stem": "polarbear", "race": 42, "name": "polar bear", "article": "a",
        "outfit": 42, "corpse": 4047, "exp": 28, "summon": 315, "flee": 10,
        "hp": 85, "spd": 38, "atk": 19, "def": 12, "arm": 7, "fist": 24,
        "talk": ["GROARRR!"],
        "loot": [(3577, 4, 800), (3582, 3, 650)],
    },
    {
        "stem": "orc", "race": 5, "name": "orc", "article": "an",
        "outfit": 5, "corpse": 3972, "exp": 25, "summon": 300, "flee": 14,
        "hp": 70, "spd": 36, "atk": 16, "def": 11, "arm": 4, "fist": 22,
        "flags": ["KickBoxes"],
        "talk": ["Grak brrretz!", "Grow truk grrrr.", "Prek tars, dekklep zurk."],
        "loot": [(3031, 14, 750), (3577, 1, 350), (3379, 1, 120), (3380, 1, 100),
                 (3426, 1, 110), (3274, 1, 90), (3273, 1, 120)],
    },
    {
        "stem": "orcspearman", "race": 50, "name": "orc spearman", "article": "an",
        "outfit": 50, "corpse": 4071, "exp": 38, "summon": 310, "flee": 15,
        "hp": 105, "spd": 40, "atk": 18, "def": 12, "arm": 6, "fist": 22,
        "flags": ["KickBoxes", "DistanceFighting"],
        "spells": ["victim (5, 1, 0) -> damage (1, 22, 8) : 35"],
        "talk": ["Ugaar!"],
        "loot": [(3031, 15, 700), (3277, 2, 400), (3380, 1, 120), (3362, 1, 90), (3577, 1, 300)],
    },
    {
        "stem": "skeleton", "race": 33, "name": "skeleton", "article": "a",
        "outfit": 33, "corpse": 4256, "blood": "Bones", "exp": 35, "summon": 300,
        "hp": 50, "spd": 36, "atk": 17, "def": 10, "arm": 2, "fist": 22,
        "flags": ["KickBoxes", "NoPoison"],
        "spells": ["victim (1, 0, 14) -> damage (256, 14, 7) : 15"],
        "loot": [(3031, 10, 750), (2920, 1, 300), (3264, 1, 120), (3276, 1, 100),
                 (3367, 1, 90), (3411, 1, 110), (3286, 1, 70)],
    },
    {
        "stem": "minotaur", "race": 25, "name": "minotaur", "article": "a",
        "outfit": 25, "corpse": 3983, "exp": 50, "summon": 330,
        "hp": 100, "spd": 40, "atk": 22, "def": 16, "arm": 11, "fist": 25,
        "flags": ["KickBoxes"],
        "talk": ["Kaplar!", "Mooooh!"],
        "loot": [(3031, 25, 800), (3577, 1, 350), (3264, 1, 140), (3274, 1, 120),
                 (3286, 1, 90), (3352, 1, 110), (3358, 1, 100), (3410, 1, 150),
                 (3457, 1, 50), (3056, 1, 20)],
    },

    # =========================================================================
    # 2. Mainland Orcs, Minotaurs, Dwarves, Elves & Beasts
    # =========================================================================
    {
        "stem": "rotworm", "race": 26, "name": "rotworm", "article": "a",
        "outfit": 26, "corpse": 4006, "exp": 40,
        "hp": 65, "spd": 32, "atk": 19, "def": 11, "arm": 8, "fist": 24,
        "flags": ["KickBoxes"],
        "loot": [(3031, 20, 850), (3577, 2, 500), (3582, 2, 400), (3264, 1, 100),
                 (3286, 1, 90), (3374, 1, 80), (3492, 3, 400)],
    },
    {
        "stem": "orcwarrior", "race": 7, "name": "orc warrior", "article": "an",
        "outfit": 7, "corpse": 3978, "exp": 50, "summon": 360, "flee": 15,
        "hp": 125, "spd": 44, "atk": 24, "def": 16, "arm": 8, "fist": 26,
        "flags": ["KickBoxes"],
        "talk": ["Alk!", "Grak brrretz!", "Trak grrrr brik."],
        "loot": [(3031, 18, 750), (3577, 1, 300), (3358, 1, 120), (3430, 1, 90),
                 (3273, 1, 140), (3091, 1, 15)],
    },
    {
        "stem": "orcshaman", "race": 6, "name": "orc shaman", "article": "an",
        "outfit": 6, "corpse": 3976, "exp": 110, "flee": 40,
        "hp": 115, "spd": 42, "atk": 15, "def": 12, "arm": 8, "fist": 20,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoEnergy"],
        "spells": [
            "victim (7, 5, 11) -> damage (8, 35, 15) : 28",
            "actor (13) -> healing (45, 25) : 20",
            "actor (13) -> summon (28, 3) : 18",
        ],
        "talk": ["Huumans stinkk!", "Grak brrretz gulu."],
        "loot": [(3031, 15, 700), (3358, 1, 120), (3277, 2, 200), (3072, 1, 35),
                 (3066, 1, 45), (3441, 1, 80)],
    },
    {
        "stem": "orcrider", "race": 4, "name": "orc rider", "article": "an",
        "outfit": 4, "corpse": 3970, "exp": 110, "summon": 490,
        "hp": 180, "spd": 76, "atk": 36, "def": 20, "arm": 9, "fist": 35,
        "flags": ["KickBoxes"],
        "spells": ["actor (14) -> speed (55, 0, 10) : 15"],
        "talk": ["Grrrrrrr", "Orc arga Huummmak!"],
        "loot": [(3031, 30, 750), (3577, 2, 450), (3313, 1, 25), (3425, 1, 80),
                 (3377, 1, 100), (2920, 1, 200)],
    },
    {
        "stem": "orcberserker", "race": 8, "name": "orc berserker", "article": "an",
        "outfit": 8, "corpse": 3980, "exp": 195, "summon": 590,
        "hp": 210, "spd": 68, "atk": 55, "def": 16, "arm": 12, "fist": 48,
        "flags": ["KickBoxes", "NoPoison"],
        "spells": ["actor (14) -> speed (65, 0, 12) : 20"],
        "talk": ["#Y KRAK ORRRRRRK!"],
        "loot": [(3031, 35, 750), (3269, 1, 75), (3266, 1, 120), (3358, 1, 140),
                 (3582, 1, 300), (3028, 1, 20)],
    },
    {
        "stem": "orcleader", "race": 59, "name": "orc leader", "article": "an",
        "outfit": 59, "corpse": 4108, "exp": 270, "summon": 640,
        "hp": 450, "spd": 58, "atk": 45, "def": 32, "arm": 20, "fist": 42,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning"],
        "spells": ["victim (5, 19, 0) -> damage (1, 55, 20) : 25"],
        "talk": ["Ulderek futgyr human!"],
        "loot": [(3031, 45, 800), (3578, 2, 400), (3357, 1, 60), (3370, 1, 18),
                 (3295, 1, 35), (3307, 1, 100), (3419, 1, 30), (3091, 1, 45)],
    },
    {
        "stem": "orcwarlord", "race": 2, "name": "orc warlord", "article": "an",
        "outfit": 2, "corpse": 3966, "exp": 670,
        "hp": 950, "spd": 66, "atk": 72, "def": 42, "arm": 28, "fist": 65,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoPoison"],
        "spells": [
            "victim (5, 19, 0) -> damage (1, 110, 45) : 30",
            "actor (13) -> outfit (0, 0, 6) : 12",
        ],
        "talk": ["Ranat Ulderek!", "Orc buta bana!", "#Y Ikem rambo zambo!"],
        "loot": [(3031, 75, 850), (3280, 1, 15), (3322, 1, 18), (3357, 1, 120),
                 (3360, 1, 12), (3382, 1, 20), (3391, 1, 25), (3049, 1, 35)],
    },
    {
        "stem": "minotaurarcher", "race": 24, "name": "minotaur archer", "article": "a",
        "outfit": 24, "corpse": 3982, "exp": 65, "summon": 390, "flee": 25,
        "hp": 100, "spd": 44, "atk": 18, "def": 14, "arm": 7, "fist": 20,
        "flags": ["KickBoxes", "DistanceFighting"],
        "spells": ["victim (7, 2, 0) -> damage (1, 48, 12) : 45"],
        "talk": ["Ruan Wihmpy!", "Kaplar!"],
        "loot": [(3031, 28, 750), (3446, 15, 700), (3349, 1, 150), (3377, 1, 100),
                 (3378, 1, 80), (3357, 1, 35), (3577, 1, 300)],
    },
    {
        "stem": "minotaurguard", "race": 29, "name": "minotaur guard", "article": "a",
        "outfit": 29, "corpse": 3999, "exp": 160, "summon": 550,
        "hp": 185, "spd": 50, "atk": 42, "def": 25, "arm": 15, "fist": 38,
        "flags": ["KickBoxes"],
        "talk": ["Kirll Karrrl!", "Kaplar!"],
        "loot": [(3031, 35, 800), (3275, 1, 60), (3358, 1, 140), (3359, 1, 80),
                 (3413, 1, 90), (3480, 1, 60)],
    },
    {
        "stem": "minotaurmage", "race": 23, "name": "minotaur mage", "article": "a",
        "outfit": 23, "corpse": 3981, "exp": 150, "flee": 35,
        "hp": 155, "spd": 46, "atk": 18, "def": 16, "arm": 11, "fist": 20,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoEnergy"],
        "spells": [
            "victim (7, 5, 11) -> damage (8, 55, 20) : 30",
            "destination (7, 4, 7, 1) -> damage (4, 65, 25) : 22",
            "origin (0, 11) -> field (2) : 12",
        ],
        "talk": ["Learrn tha secrret uf deathhh!", "Kaplar!"],
        "loot": [(3031, 35, 750), (2920, 1, 300), (3073, 1, 45), (3595, 4, 250),
                 (3359, 1, 80), (3292, 1, 60)],
    },
    {
        "stem": "dwarf", "race": 69, "name": "dwarf", "article": "a",
        "outfit": 69, "corpse": 4137, "exp": 45, "summon": 320,
        "hp": 90, "spd": 38, "atk": 20, "def": 14, "arm": 8, "fist": 23,
        "flags": ["KickBoxes", "NoPoison"],
        "talk": ["Hail Durin!"],
        "loot": [(3031, 15, 750), (3723, 2, 400), (3456, 1, 150), (3274, 1, 120),
                 (3378, 1, 90), (3097, 1, 15)],
    },
    {
        "stem": "dwarfsoldier", "race": 71, "name": "dwarf soldier", "article": "a",
        "outfit": 71, "corpse": 4145, "exp": 70, "summon": 360,
        "hp": 135, "spd": 42, "atk": 28, "def": 18, "arm": 12, "fist": 28,
        "flags": ["KickBoxes", "NoPoison"],
        "spells": ["victim (6, 2, 0) -> damage (1, 42, 10) : 28"],
        "talk": ["Hail Durin!"],
        "loot": [(3031, 25, 750), (3446, 10, 600), (3723, 2, 450), (3349, 1, 120),
                 (3358, 1, 100), (3425, 1, 85), (3457, 1, 90), (3092, 1, 20)],
    },
    {
        "stem": "dwarfguard", "race": 70, "name": "dwarf guard", "article": "a",
        "outfit": 70, "corpse": 4141, "exp": 165, "summon": 650,
        "hp": 245, "spd": 52, "atk": 52, "def": 32, "arm": 18, "fist": 46,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison"],
        "talk": ["Hail Durin!"],
        "loot": [(3031, 40, 800), (3723, 3, 500), (3275, 1, 70), (3359, 1, 90),
                 (3351, 1, 60), (3413, 1, 100), (3033, 1, 15)],
    },
    {
        "stem": "dwarfgeomancer", "race": 66, "name": "dwarf geomancer", "article": "a",
        "outfit": 66, "corpse": 4125, "exp": 245, "flee": 80,
        "hp": 380, "spd": 50, "atk": 35, "def": 26, "arm": 15, "fist": 32,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoPoison", "NoBurning"],
        "spells": [
            "victim (6, 11, 10) -> damage (1, 95, 40) : 30",
            "actor (13) -> healing (85, 45) : 28",
        ],
        "talk": ["Hail Durin!", "Earth is the strongest element."],
        "loot": [(3031, 45, 800), (3723, 3, 550), (3147, 2, 150), (3046, 1, 80),
                 (3552, 1, 120), (3097, 1, 35), (3029, 1, 20)],
    },
    {
        "stem": "elf", "race": 62, "name": "elf", "article": "an",
        "outfit": 62, "corpse": 4120, "exp": 42, "summon": 320,
        "hp": 100, "spd": 46, "atk": 16, "def": 12, "arm": 6, "fist": 20,
        "flags": ["KickBoxes", "SeeInvisible"],
        "spells": ["victim (6, 3, 0) -> damage (1, 22, 5) : 25"],
        "talk": ["Ulathil beia Thratha!", "Death to the Defilers!"],
        "loot": [(3031, 20, 750), (3447, 8, 500), (3585, 2, 300), (3378, 1, 100),
                 (3355, 1, 120), (3552, 1, 140)],
    },
    {
        "stem": "elfscout", "race": 64, "name": "elf scout", "article": "an",
        "outfit": 64, "corpse": 4132, "exp": 75, "summon": 360, "flee": 25,
        "hp": 160, "spd": 56, "atk": 22, "def": 16, "arm": 8, "fist": 24,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible"],
        "spells": [
            "victim (7, 3, 0) -> damage (1, 48, 15) : 45",
            "victim (7, 6, 9) -> damage (2, 20, 8) : 18",
        ],
        "talk": ["Tha'shi Ab'Dendriel!", "Feel the sting of my arrows!"],
        "loot": [(3031, 28, 750), (3447, 12, 650), (3449, 4, 250), (3350, 1, 150),
                 (3592, 2, 300), (3551, 1, 60)],
    },
    {
        "stem": "elfarcanist", "race": 63, "name": "elf arcanist", "article": "an",
        "outfit": 63, "corpse": 4128, "exp": 175, "flee": 40,
        "hp": 220, "spd": 54, "atk": 20, "def": 18, "arm": 10, "fist": 22,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoEnergy", "NoBurning", "NoPoison"],
        "spells": [
            "victim (7, 3, 0) -> damage (1, 35, 12) : 25",
            "victim (7, 5, 11) -> damage (8, 55, 25) : 28",
            "victim (7, 32, 18) -> damage (256, 70, 30) : 18",
            "actor (13) -> healing (60, 35) : 22",
        ],
        "talk": ["Feel my wrath!", "For the Daughter of the Stars!"],
        "loot": [(3031, 45, 750), (3580, 1, 300), (3563, 1, 90), (3073, 1, 45),
                 (3147, 2, 140), (3061, 1, 30), (3079, 1, 8)],
    },
    {
        "stem": "cyclops", "race": 22, "name": "cyclops", "article": "a",
        "outfit": 22, "corpse": 3980, "exp": 150, "summon": 490,
        "hp": 260, "spd": 48, "atk": 48, "def": 28, "arm": 17, "fist": 42,
        "flags": ["KickBoxes"],
        "talk": ["Il lorak human!", "Toks utat.", "Human, uh whil dyh!"],
        "loot": [(3031, 45, 800), (3577, 3, 500), (3582, 2, 350), (3294, 1, 120),
                 (3269, 1, 45), (3410, 1, 110), (3413, 1, 70), (3384, 1, 25), (3093, 1, 15)],
    },
    {
        "stem": "stonegolem", "race": 67, "name": "stone golem", "article": "a",
        "outfit": 67, "corpse": 4129, "blood": "Bones", "exp": 160, "summon": 590,
        "hp": 270, "spd": 38, "atk": 46, "def": 35, "arm": 26, "fist": 40,
        "flags": ["KickBoxes", "NoPoison", "NoParalyze"],
        "loot": [(3031, 30, 750), (1781, 4, 450), (3040, 1, 40), (3383, 1, 50),
                 (2920, 1, 250), (3050, 1, 20)],
    },
    {
        "stem": "lion", "race": 41, "name": "lion", "article": "a",
        "outfit": 41, "corpse": 4043, "exp": 30, "summon": 320, "flee": 10,
        "hp": 80, "spd": 54, "atk": 22, "def": 12, "arm": 5, "fist": 24,
        "talk": ["Groarrrr!"],
        "loot": [(3577, 3, 750), (3582, 2, 500)],
    },
    {
        "stem": "warwolf", "race": 3, "name": "war wolf", "article": "a",
        "outfit": 3, "corpse": 3969, "exp": 55, "summon": 420,
        "hp": 140, "spd": 68, "atk": 32, "def": 16, "arm": 6, "fist": 30,
        "talk": ["Yoooohhuuuu!"],
        "loot": [(3577, 3, 750), (3582, 2, 500)],
    },
    {
        "stem": "scorpion", "race": 43, "name": "scorpion", "article": "a",
        "outfit": 43, "corpse": 4051, "blood": "Slime", "exp": 45, "summon": 310,
        "hp": 45, "spd": 46, "atk": 18, "def": 14, "arm": 10, "poison": 65, "fist": 24,
        "flags": ["NoPoison"],
    },
    {
        "stem": "giantspider", "race": 38, "name": "giant spider", "article": "a",
        "outfit": 38, "corpse": 4035, "blood": "Slime", "exp": 900,
        "hp": 1300, "spd": 82, "atk": 85, "def": 45, "arm": 32, "poison": 45, "fist": 72,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoBurning"],
        "spells": [
            "destination (7, 15, 9, 1) -> field (3) : 20",
            "actor (14) -> speed (80, 0, 15) : 22",
            "actor (13) -> summon (36, 2) : 18",
        ],
        "loot": [(3031, 90, 850), (3357, 1, 150), (3370, 1, 20), (3371, 1, 18),
                 (3351, 1, 80), (3053, 1, 15), (3042, 1, 25)],
    },

    # =========================================================================
    # 3. Undead, Crypts, Beholders & Dark Magic
    # =========================================================================
    {
        "stem": "ghoul", "race": 18, "name": "ghoul", "article": "a",
        "outfit": 18, "corpse": 3995, "blood": "Slime", "exp": 85, "summon": 450,
        "hp": 100, "spd": 38, "atk": 32, "def": 18, "arm": 8, "fist": 30,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (1, 0, 14) -> damage (256, 28, 12) : 20",
            "actor (13) -> healing (25, 10) : 18",
        ],
        "loot": [(3031, 35, 800), (3492, 3, 400), (2920, 1, 250), (3367, 1, 100),
                 (3354, 1, 90), (3377, 1, 70), (3052, 1, 18)],
    },
    {
        "stem": "ghost", "race": 48, "name": "ghost", "article": "a",
        "outfit": 48, "corpse": 4067, "blood": "Slime", "exp": 120,
        "hp": 150, "spd": 42, "atk": 38, "def": 22, "arm": 10, "fist": 34,
        "flags": ["KickBoxes", "NoPoison", "NoParalyze"],
        "spells": ["victim (1, 0, 14) -> damage (256, 42, 20) : 25"],
        "talk": ["Huh!", "Shhhhhh", "Buuuuuh"],
        "loot": [(3282, 1, 110), (3565, 1, 140), (3432, 1, 25), (3049, 1, 15), (2802, 1, 100)],
    },
    {
        "stem": "mummy", "race": 65, "name": "mummy", "article": "a",
        "outfit": 65, "corpse": 4124, "blood": "Slime", "exp": 150,
        "hp": 240, "spd": 38, "atk": 42, "def": 26, "arm": 16, "poison": 35, "fist": 38,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (1, 0, 14) -> damage (256, 45, 20) : 22",
            "victim (5, 0, 14) -> speed (-60, 0, 10) : 18",
        ],
        "talk": ["I will ssswallow your sssoul!", "Mort ulhegh dakh visss."],
        "loot": [(3031, 55, 800), (3492, 3, 450), (3045, 1, 80), (3027, 1, 25),
                 (3429, 1, 15), (3054, 1, 40), (3302, 1, 60)],
    },
    {
        "stem": "cryptshambler", "race": 100, "name": "crypt shambler", "article": "a",
        "outfit": 100, "corpse": 4231, "blood": "Slime", "exp": 195, "summon": 580,
        "hp": 330, "spd": 36, "atk": 52, "def": 30, "arm": 22, "fist": 46,
        "flags": ["KickBoxes", "NoPoison", "NoParalyze"],
        "spells": ["victim (1, 0, 14) -> damage (256, 55, 25) : 22"],
        "talk": ["Aaaaahhhh!", "Hoooohhh!", "Uhhhhhhh!"],
        "loot": [(3031, 50, 800), (3492, 4, 400), (3353, 1, 70), (3265, 1, 45),
                 (3415, 1, 35), (3028, 1, 20)],
    },
    {
        "stem": "bonelord", "race": 17, "name": "beholder", "article": "a",
        "outfit": 17, "corpse": 3992, "blood": "Slime", "exp": 170, "flee": 40,
        "hp": 260, "spd": 40, "atk": 25, "def": 20, "arm": 10, "fist": 24,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoPoison"],
        "spells": [
            "victim (7, 5, 11) -> damage (8, 45, 15) : 22",
            "victim (7, 4, 16) -> damage (4, 50, 20) : 20",
            "victim (7, 32, 18) -> damage (256, 55, 25) : 18",
            "victim (7, 15, 9) -> damage (2, 40, 15) : 20",
            "actor (13) -> summon (33, 4) : 20",
        ],
        "talk": ["Eye for eye!", "Here's looking at you!", "Let me take a look at you!"],
        "loot": [(3031, 48, 800), (3282, 1, 90), (3059, 1, 60), (3265, 1, 55),
                 (3418, 1, 18), (3391, 1, 10)],
    },
    {
        "stem": "elderbonelord", "race": 108, "name": "elder beholder", "article": "an",
        "outfit": 108, "corpse": 4263, "blood": "Slime", "exp": 280, "flee": 60,
        "hp": 500, "spd": 46, "atk": 38, "def": 28, "arm": 16, "fist": 32,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoPoison", "NoEnergy"],
        "spells": [
            "victim (7, 5, 11) -> damage (8, 75, 30) : 25",
            "victim (7, 4, 16) -> damage (4, 80, 35) : 22",
            "victim (7, 32, 18) -> damage (256, 90, 40) : 20",
            "victim (7, 0, 14) -> speed (-70, 0, 10) : 18",
            "actor (13) -> summon (18, 3) : 20",
            "actor (13) -> summon (100, 2) : 18",
        ],
        "talk": ["Let me take a look at you!", "Inferior creatures, bow before my power!"],
        "loot": [(3031, 65, 850), (3059, 1, 90), (3418, 1, 30), (3391, 1, 18)],
    },
    {
        "stem": "demon_skeleton", "race": 37, "name": "demon skeleton", "article": "a",
        "outfit": 37, "corpse": 4031, "blood": "Bones", "exp": 240, "summon": 620,
        "hp": 400, "spd": 52, "atk": 58, "def": 32, "arm": 25, "fist": 50,
        "flags": ["KickBoxes", "NoPoison", "NoBurning", "NoParalyze"],
        "spells": ["victim (1, 0, 14) -> damage (256, 50, 30) : 25"],
        "loot": [(3031, 50, 800), (2920, 1, 300), (3299, 3, 250), (3415, 1, 25),
                 (3353, 1, 50), (3062, 1, 20), (3027, 1, 18)],
    },
    {
        "stem": "vampire", "race": 68, "name": "vampire", "article": "a",
        "outfit": 68, "corpse": 4133, "exp": 290,
        "hp": 450, "spd": 66, "atk": 58, "def": 36, "arm": 26, "fist": 52,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (1, 0, 14) -> damage (256, 85, 45) : 25",
            "victim (5, 0, 14) -> speed (-75, 0, 12) : 15",
            "actor (13) -> outfit (122, 0, 8) : 12",
        ],
        "talk": ["BLOOD!", "Let me kiss your neck.", "I smell warm blood."],
        "loot": [(3031, 60, 800), (3027, 1, 35), (3373, 1, 25), (3279, 1, 20),
                 (3434, 1, 12), (3320, 1, 30)],
    },
    {
        "stem": "stalker", "race": 72, "name": "stalker", "article": "a",
        "outfit": 72, "corpse": 4149, "exp": 90,
        "hp": 120, "spd": 56, "atk": 32, "def": 20, "arm": 12, "fist": 30,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison"],
        "spells": [
            "victim (5, 19, 0) -> damage (1, 35, 12) : 22",
            "actor (13) -> outfit (0, 0, 6) : 20",
        ],
        "loot": [(3031, 25, 700), (3299, 2, 300), (3300, 1, 120), (3372, 1, 90)],
    },
    {
        "stem": "necromancer", "race": 9, "name": "necromancer", "article": "a",
        "outfit": 9, "corpse": 4240, "exp": 580, "flee": 100,
        "hp": 580, "spd": 56, "atk": 35, "def": 30, "arm": 20, "poison": 40, "fist": 32,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoPoison"],
        "spells": [
            "victim (7, 15, 9) -> damage (2, 95, 45) : 32",
            "victim (1, 0, 14) -> damage (256, 80, 40) : 22",
            "actor (13) -> healing (90, 50) : 25",
            "actor (13) -> summon (18, 2) : 20",
            "actor (13) -> summon (48, 2) : 18",
            "actor (13) -> summon (65, 2) : 15",
        ],
        "talk": ["Your corpse will be mine!", "Taste the sweetness of death!"],
        "loot": [(3031, 65, 800), (3324, 1, 18), (3574, 1, 45), (3079, 1, 12),
                 (3300, 1, 90), (2800, 1, 250)],
    },
    {
        "stem": "lich", "race": 99, "name": "lich", "article": "a",
        "outfit": 99, "corpse": 4227, "blood": "Bones", "exp": 900,
        "hp": 880, "spd": 64, "atk": 62, "def": 42, "arm": 35, "poison": 60, "fist": 55,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (1, 0, 14) -> damage (256, 130, 65) : 28",
            "angle (0, 6, 18) -> damage (256, 150, 80) : 18",
            "victim (7, 0, 14) -> speed (-85, 0, 12) : 18",
            "actor (13) -> healing (110, 65) : 22",
            "actor (13) -> summon (101, 3) : 22",
        ],
        "talk": ["Doomed be the living!", "Death awaits all!"],
        "loot": [(3031, 85, 850), (3059, 1, 100), (3432, 1, 22), (3320, 1, 30),
                 (3027, 2, 45), (3063, 1, 25), (3098, 1, 35)],
    },
    {
        "stem": "bonebeast", "race": 101, "name": "bonebeast", "article": "a",
        "outfit": 101, "corpse": 4235, "blood": "Bones", "exp": 580,
        "hp": 515, "spd": 62, "atk": 60, "def": 36, "arm": 28, "poison": 55, "fist": 52,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 15, 9) -> damage (2, 75, 35) : 28",
            "origin (3, 14) -> damage (256, 65, 30) : 20",
            "actor (13) -> healing (60, 35) : 20",
        ],
        "talk": ["Cccchhhhhhhhh!", "Knooorrrrr!"],
        "loot": [(3031, 60, 800), (3114, 1, 400), (3357, 1, 90), (3304, 1, 45)],
    },
    {
        "stem": "banshee", "race": 78, "name": "banshee", "article": "a",
        "outfit": 78, "corpse": 4187, "blood": "Slime", "exp": 900, "flee": 300,
        "hp": 1000, "spd": 64, "atk": 48, "def": 38, "arm": 25, "fist": 44,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoBurning", "NoParalyze"],
        "spells": [
            "origin (4, 24) -> damage (256, 220, 110) : 22",
            "victim (1, 0, 14) -> damage (256, 120, 55) : 25",
            "victim (5, 0, 23) -> speed (-90, 0, 12) : 18",
            "actor (13) -> healing (150, 90) : 25",
        ],
        "talk": ["Are you ready to rock?", "Dance for me your dance of death!", "#Y Let the music play!"],
        "loot": [(3031, 80, 850), (3566, 1, 15), (3056, 1, 60), (3027, 1, 45),
                 (3026, 1, 45), (3563, 1, 80), (3081, 1, 20)],
    },

    # =========================================================================
    # 4. Outlaws, Humans, Cultists & Dark Knights
    # =========================================================================
    {
        "stem": "bandit", "race": 201, "name": "bandit", "article": "a",
        "outfit": (129, 58, 40, 24, 95), "corpse": 4240, "exp": 65, "summon": 450, "flee": 20,
        "hp": 245, "spd": 48, "atk": 32, "def": 22, "arm": 11, "fist": 30,
        "flags": ["KickBoxes"],
        "talk": ["Your money or your life!", "Hand me your purse!"],
        "loot": [(3031, 28, 800), (3286, 1, 140), (3358, 1, 110), (3353, 1, 60),
                 (3410, 1, 120), (3274, 1, 100)],
    },
    {
        "stem": "smuggler", "race": 202, "name": "smuggler", "article": "a",
        "outfit": (134, 95, 0, 113, 115), "corpse": 4240, "exp": 48, "summon": 390, "flee": 18,
        "hp": 130, "spd": 46, "atk": 28, "def": 18, "arm": 8, "fist": 26,
        "flags": ["KickBoxes"],
        "talk": ["You will be silenced!", "You saw something you shouldn't!"],
        "loot": [(3031, 24, 800), (2920, 2, 300), (3294, 1, 150), (3292, 1, 80),
                 (3355, 1, 120), (3582, 1, 300)],
    },
    {
        "stem": "wildwarrior", "race": 203, "name": "wild warrior", "article": "a",
        "outfit": (131, 38, 38, 38, 38), "corpse": 4240, "exp": 60, "summon": 420, "flee": 20,
        "hp": 135, "spd": 52, "atk": 34, "def": 20, "arm": 9, "fist": 32,
        "flags": ["KickBoxes"],
        "spells": ["actor (14) -> speed (45, 0, 8) : 15"],
        "talk": ["An enemy!", "Gimme your money!"],
        "loot": [(3031, 25, 750), (3286, 1, 140), (3359, 1, 90), (3353, 1, 70),
                 (3279, 1, 12), (3411, 1, 110)],
    },
    {
        "stem": "amazon", "race": 205, "name": "amazon", "article": "an",
        "outfit": (137, 113, 120, 95, 115), "corpse": 4247, "exp": 60, "summon": 390, "flee": 20,
        "hp": 110, "spd": 48, "atk": 24, "def": 16, "arm": 8, "fist": 24,
        "flags": ["KickBoxes", "DistanceFighting"],
        "spells": ["victim (5, 19, 0) -> damage (1, 32, 10) : 30"],
        "talk": ["Yeeee ha!", "Your head shall be mine!"],
        "loot": [(3031, 22, 750), (3267, 1, 250), (3273, 1, 150), (3425, 1, 90),
                 (3114, 2, 400), (3598, 2, 150)],
    },
    {
        "stem": "valkyrie", "race": 204, "name": "valkyrie", "article": "a",
        "outfit": (139, 113, 38, 76, 96), "corpse": 4247, "exp": 85, "summon": 450, "flee": 20,
        "hp": 190, "spd": 50, "atk": 35, "def": 22, "arm": 12, "fist": 32,
        "flags": ["KickBoxes", "DistanceFighting"],
        "spells": ["victim (5, 1, 0) -> damage (1, 45, 15) : 35"],
        "talk": ["Another head for me!", "Head off!"],
        "loot": [(3031, 28, 750), (3277, 3, 450), (3357, 1, 70), (3275, 1, 45),
                 (3585, 2, 300), (3029, 1, 15)],
    },
    {
        "stem": "witch", "race": 54, "name": "witch", "article": "a",
        "outfit": 54, "corpse": 4087, "exp": 120, "flee": 40,
        "hp": 300, "spd": 48, "atk": 20, "def": 16, "arm": 8, "fist": 20,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoEnergy"],
        "spells": [
            "victim (7, 4, 16) -> damage (4, 65, 25) : 35",
            "destination (7, 4, 16, 0) -> field (1) : 22",
            "victim (5, 0, 14) -> outfit (75, 0, 8) : 12",
        ],
        "talk": ["Horax pokti!", "Hihihihi!", "Herba budinia ex!"],
        "loot": [(3031, 32, 750), (3598, 4, 300), (3211, 1, 180), (3562, 1, 140),
                 (3071, 1, 30), (3293, 1, 90), (3012, 1, 50)],
    },
    {
        "stem": "hunter", "race": 206, "name": "hunter", "article": "a",
        "outfit": (129, 95, 116, 120, 115), "corpse": 4240, "exp": 150, "flee": 20,
        "hp": 150, "spd": 58, "atk": 25, "def": 18, "arm": 8, "fist": 24,
        "flags": ["KickBoxes", "DistanceFighting"],
        "spells": ["victim (7, 3, 0) -> damage (1, 80, 25) : 55"],
        "talk": ["Guess who we're hunting, haha!", "Bullseye!"],
        "loot": [(3031, 25, 700), (3447, 15, 750), (3449, 4, 250), (3350, 1, 200),
                 (3586, 2, 350), (3359, 1, 80), (3030, 1, 18)],
    },
    {
        "stem": "monk", "race": 57, "name": "monk", "article": "a",
        "outfit": 57, "corpse": 4240, "exp": 200,
        "hp": 240, "spd": 58, "atk": 52, "def": 35, "arm": 22, "fist": 46,
        "flags": ["KickBoxes", "SeeInvisible"],
        "spells": [
            "actor (13) -> healing (55, 30) : 25",
            "actor (14) -> speed (50, 0, 10) : 15",
        ],
        "talk": ["Repent Heretic!", "A prayer to the Almighty!", "I will punish the sinners!"],
        "loot": [(3031, 35, 750), (3600, 1, 350), (2914, 1, 150), (3050, 1, 30),
                 (3324, 1, 15), (3551, 1, 120)],
    },
    {
        "stem": "priestess", "race": 58, "name": "priestess", "article": "a",
        "outfit": 58, "corpse": 4247, "exp": 420, "flee": 80,
        "hp": 390, "spd": 50, "atk": 32, "def": 26, "arm": 15, "poison": 35, "fist": 30,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison"],
        "spells": [
            "victim (7, 32, 18) -> damage (256, 95, 45) : 28",
            "actor (13) -> healing (65, 35) : 22",
            "actor (13) -> summon (18, 2) : 20",
        ],
        "talk": ["Your energy is mine!", "Now your life is come to the end, hahahaha!"],
        "loot": [(3031, 50, 750), (3728, 2, 250), (3074, 1, 40), (3434, 1, 10),
                 (3029, 1, 25), (3054, 1, 40)],
    },
    {
        "stem": "hero", "race": 73, "name": "hero", "article": "a",
        "outfit": 73, "corpse": 4240, "exp": 1200,
        "hp": 1400, "spd": 78, "atk": 82, "def": 55, "arm": 35, "fist": 72,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 3, 0) -> damage (1, 110, 45) : 30",
            "actor (13) -> healing (180, 100) : 22",
        ],
        "talk": ["Let's have a fight!", "Welcome to my battleground.", "Have you seen princess Lumelia?"],
        "loot": [(3031, 95, 850), (3447, 12, 600), (3350, 1, 180), (3381, 1, 22),
                 (3382, 1, 18), (3385, 1, 25), (3419, 1, 18), (3280, 1, 25), (3098, 1, 45)],
    },
    {
        "stem": "blackknight", "race": 207, "name": "black knight", "article": "a",
        "outfit": (131, 95, 95, 95, 95), "corpse": 4240, "exp": 1600,
        "hp": 1800, "spd": 84, "atk": 95, "def": 62, "arm": 42, "fist": 84,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": ["victim (6, 1, 0) -> damage (1, 150, 65) : 30"],
        "talk": ["#Y NO PRISONERS!", "#Y BY BOLG'S BLOOD!", "You're no match for me!"],
        "loot": [(3031, 100, 900), (3277, 3, 450), (3370, 1, 35), (3371, 1, 30),
                 (3369, 1, 35), (3269, 1, 120), (3318, 1, 40), (3079, 1, 18), (3415, 1, 25)],
    },
    {
        "stem": "warlock", "race": 208, "name": "warlock", "article": "a",
        "outfit": (130, 0, 52, 128, 95), "corpse": 4240, "exp": 4000, "flee": 400,
        "hp": 3200, "spd": 76, "atk": 55, "def": 45, "arm": 32, "fist": 50,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 5, 11) -> damage (8, 165, 85) : 32",
            "destination (7, 4, 7, 2) -> damage (4, 195, 95) : 25",
            "angle (0, 6, 12) -> damage (8, 220, 110) : 20",
            "victim (7, 0, 14) -> speed (-100, 0, 12) : 18",
            "actor (13) -> healing (220, 120) : 28",
            "actor (13) -> outfit (0, 0, 8) : 18",
            "actor (13) -> summon (67, 1) : 15",
        ],
        "talk": ["Learn the secret of our magic! YOUR death!", "Even a rat is a better mage than you."],
        "loot": [(3031, 100, 900), (3567, 1, 30), (3360, 1, 12), (3324, 1, 25),
                 (3063, 1, 35), (3006, 1, 8), (3029, 1, 45), (3600, 2, 400)],
    },

    # =========================================================================
    # 5. Swamp, Desert, Jungle & Tiquanda Fauna
    # =========================================================================
    {
        "stem": "slime", "race": 19, "name": "slime", "article": "a",
        "outfit": 19, "corpse": 2145, "blood": "Slime", "exp": 160,
        "hp": 150, "spd": 42, "atk": 42, "def": 16, "arm": 6, "fist": 38,
        "flags": ["KickBoxes", "NoPoison"],
        "spells": ["actor (9) -> summon (19, 3) : 28"],
        "talk": ["Blubb"],
    },
    {
        "stem": "larva", "race": 79, "name": "larva", "article": "a",
        "outfit": 79, "corpse": 4191, "blood": "Slime", "exp": 44, "summon": 355,
        "hp": 70, "spd": 38, "atk": 20, "def": 12, "arm": 6, "poison": 20, "fist": 24,
        "flags": ["NoPoison"],
        "loot": [(3031, 15, 750), (3577, 1, 400)],
    },
    {
        "stem": "scarab", "race": 83, "name": "scarab", "article": "a",
        "outfit": 83, "corpse": 4207, "blood": "Slime", "exp": 120, "summon": 395,
        "hp": 320, "spd": 46, "atk": 38, "def": 24, "arm": 18, "poison": 30, "fist": 34,
        "flags": ["KickBoxes", "NoPoison", "NoParalyze"],
        "spells": [
            "origin (0, 9) -> field (3) : 15",
            "actor (14) -> speed (45, 0, 8) : 15",
        ],
        "loot": [(3031, 40, 800), (3577, 2, 450), (3042, 1, 45), (3032, 1, 20),
                 (3033, 1, 20), (3328, 1, 40)],
    },
    {
        "stem": "ancientscarab", "race": 84, "name": "ancient scarab", "article": "an",
        "outfit": 84, "corpse": 4211, "blood": "Slime", "exp": 720,
        "hp": 1000, "spd": 68, "atk": 78, "def": 42, "arm": 32, "poison": 65, "fist": 68,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 15, 9) -> damage (2, 110, 45) : 30",
            "origin (3, 17) -> speed (-75, 0, 10) : 20",
            "actor (14) -> speed (75, 0, 12) : 20",
            "actor (13) -> summon (79, 3) : 22",
        ],
        "loot": [(3031, 95, 850), (3042, 2, 120), (3032, 2, 50), (3025, 1, 35),
                 (3440, 1, 25), (3357, 1, 110)],
    },
    {
        "stem": "cobra", "race": 81, "name": "cobra", "article": "a",
        "outfit": 81, "corpse": 4199, "blood": "Slime", "exp": 30, "summon": 275,
        "hp": 65, "spd": 38, "atk": 14, "def": 10, "arm": 4, "poison": 45, "fist": 20,
        "flags": ["NoPoison"],
        "spells": ["victim (5, 15, 9) -> damage (2, 18, 6) : 25"],
        "talk": ["Zzzzzz"],
    },
    {
        "stem": "hyena", "race": 94, "name": "hyena", "article": "a",
        "outfit": 94, "corpse": 4219, "exp": 20, "summon": 275, "flee": 15,
        "hp": 60, "spd": 52, "atk": 16, "def": 10, "arm": 4, "fist": 20,
        "talk": ["Hahahaha!"],
        "loot": [(3577, 3, 750)],
    },
    {
        "stem": "gargoyle", "race": 95, "name": "gargoyle", "article": "a",
        "outfit": 95, "corpse": 4223, "blood": "Bones", "exp": 150, "flee": 30,
        "hp": 250, "spd": 48, "atk": 40, "def": 28, "arm": 22, "fist": 36,
        "flags": ["KickBoxes", "NoPoison", "NoBurning"],
        "spells": ["actor (13) -> healing (35, 15) : 22"],
        "talk": ["Harrrr harrrr!", "Stone sweet stone."],
        "loot": [(3031, 35, 750), (1781, 4, 400), (3282, 1, 80), (3413, 1, 60),
                 (3383, 1, 35), (3093, 1, 18)],
    },
    {
        "stem": "crocodile", "race": 119, "name": "crocodile", "article": "a",
        "outfit": 119, "corpse": 4307, "exp": 40, "summon": 350, "flee": 12,
        "hp": 105, "spd": 38, "atk": 24, "def": 16, "arm": 11, "fist": 26,
        "flags": ["KickBoxes"],
        "loot": [(3031, 18, 700), (3577, 3, 600), (3582, 2, 450), (3559, 1, 15)],
    },
    {
        "stem": "centipede", "race": 112, "name": "centipede", "article": "a",
        "outfit": 112, "corpse": 4279, "blood": "Slime", "exp": 34, "summon": 335,
        "hp": 70, "spd": 44, "atk": 18, "def": 12, "arm": 8, "poison": 25, "fist": 22,
        "flags": ["NoPoison"],
        "loot": [(3031, 16, 750), (3264, 1, 90), (3286, 1, 80)],
    },
    {
        "stem": "tarantula", "race": 122, "name": "tarantula", "article": "a",
        "outfit": 122, "corpse": 4320, "blood": "Slime", "exp": 120, "summon": 485,
        "hp": 225, "spd": 56, "atk": 42, "def": 22, "arm": 14, "poison": 35, "fist": 38,
        "flags": ["KickBoxes", "NoPoison"],
        "spells": ["actor (14) -> speed (55, 0, 10) : 18"],
        "loot": [(3031, 35, 750), (3372, 1, 90), (3351, 1, 60), (3053, 1, 12)],
    },
    {
        "stem": "carniphila", "race": 120, "name": "carniphila", "article": "a",
        "outfit": 120, "corpse": 4311, "blood": "Slime", "exp": 150,
        "hp": 255, "spd": 32, "atk": 46, "def": 24, "arm": 16, "poison": 45, "fist": 40,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison"],
        "spells": [
            "victim (7, 15, 9) -> damage (2, 65, 25) : 30",
            "origin (3, 17) -> speed (-65, 0, 10) : 18",
        ],
        "loot": [(3031, 35, 750), (3728, 2, 250)],
    },
    {
        "stem": "spitnettle", "race": 124, "name": "spit nettle", "article": "a",
        "outfit": 124, "corpse": 4328, "blood": "Slime", "exp": 20,
        "hp": 150, "spd": 0, "atk": 10, "def": 12, "arm": 8, "poison": 30, "fist": 15,
        "flags": ["Unpushable", "DistanceFighting", "NoPoison", "NoParalyze"],
        "spells": ["victim (7, 15, 9) -> damage (2, 35, 12) : 45"],
        "loot": [(3031, 10, 600), (2804, 2, 200)],
    },
    {
        "stem": "terrorbird", "race": 125, "name": "terror bird", "article": "a",
        "outfit": 125, "corpse": 4332, "exp": 150, "summon": 490,
        "hp": 300, "spd": 64, "atk": 46, "def": 24, "arm": 14, "fist": 42,
        "flags": ["KickBoxes"],
        "talk": ["CRAAAHHH!", "Gruuuh Gruuuh."],
        "loot": [(3031, 30, 750), (3577, 3, 650), (3492, 3, 300)],
    },
    {
        "stem": "lizardtemplar", "race": 113, "name": "lizard templar", "article": "a",
        "outfit": 113, "corpse": 4283, "exp": 155,
        "hp": 410, "spd": 48, "atk": 44, "def": 28, "arm": 18, "fist": 40,
        "flags": ["KickBoxes", "NoPoison"],
        "talk": ["Hissss!"],
        "loot": [(3031, 45, 800), (3264, 1, 150), (3357, 1, 80), (3351, 1, 60),
                 (3415, 1, 20), (3032, 1, 18)],
    },
    {
        "stem": "lizardsentinel", "race": 114, "name": "lizard sentinel", "article": "a",
        "outfit": 114, "corpse": 4287, "exp": 110, "flee": 25,
        "hp": 265, "spd": 50, "atk": 30, "def": 22, "arm": 14, "fist": 28,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoPoison"],
        "spells": ["victim (7, 1, 0) -> damage (1, 55, 18) : 40"],
        "talk": ["Tssss!"],
        "loot": [(3031, 38, 750), (3277, 3, 450), (3269, 1, 70), (3358, 1, 110),
                 (3425, 1, 80)],
    },
    {
        "stem": "lizardsnakecharmer", "race": 115, "name": "lizard snakecharmer", "article": "a",
        "outfit": 115, "corpse": 4291, "exp": 210, "flee": 60,
        "hp": 325, "spd": 48, "atk": 24, "def": 20, "arm": 12, "fist": 22,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoPoison"],
        "spells": [
            "victim (7, 15, 9) -> damage (2, 75, 30) : 32",
            "actor (13) -> healing (65, 35) : 22",
            "actor (13) -> summon (81, 4) : 25",
        ],
        "talk": ["I ssssmell warm blood!"],
        "loot": [(3031, 50, 800), (3565, 1, 120), (3061, 1, 35), (3066, 1, 40),
                 (3033, 1, 25)],
    },
    {
        "stem": "hydra", "race": 121, "name": "hydra", "article": "a",
        "outfit": 121, "corpse": 4315, "exp": 2100, "flee": 250,
        "hp": 2250, "spd": 78, "atk": 92, "def": 55, "arm": 38, "fist": 82,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoParalyze"],
        "spells": [
            "angle (0, 6, 2) -> damage (1, 195, 110) : 25",
            "angle (0, 6, 9) -> damage (2, 220, 120) : 20",
            "victim (7, 0, 14) -> speed (-90, 0, 12) : 18",
            "actor (13) -> healing (260, 160) : 32",
        ],
        "talk": ["FCHHHHH", "HISSSS"],
        "loot": [(3031, 100, 900), (3582, 4, 650), (3370, 1, 35), (3369, 1, 30),
                 (3392, 1, 15), (3436, 1, 22), (3079, 1, 15), (3029, 2, 45)],
    },

    # =========================================================================
    # 6. Elementals, Djinns, Dragons, Behemoths, Yeti & Demons
    # =========================================================================
    {
        "stem": "firedevil", "race": 40, "name": "fire devil", "article": "a",
        "outfit": 40, "corpse": 4039, "blood": "Fire", "exp": 110, "summon": 530, "flee": 30,
        "hp": 200, "spd": 46, "atk": 25, "def": 18, "arm": 12, "fist": 24,
        "flags": ["KickBoxes", "DistanceFighting", "NoBurning"],
        "spells": ["destination (7, 4, 7, 1) -> damage (4, 75, 30) : 35"],
        "loot": [(2920, 2, 350), (3275, 1, 45), (3415, 1, 20), (3033, 1, 18), (3147, 2, 120)],
    },
    {
        "stem": "fireelemental", "race": 49, "name": "fire elemental", "article": "a",
        "outfit": 49, "corpse": 2124, "blood": "Fire", "exp": 220, "summon": 690,
        "hp": 280, "spd": 54, "atk": 48, "def": 26, "arm": 18, "fist": 42,
        "flags": ["KickBoxes", "NoBurning", "NoPoison", "NoParalyze"],
        "spells": [
            "destination (7, 4, 7, 1) -> damage (4, 110, 45) : 32",
            "destination (7, 4, 16, 0) -> field (1) : 25",
        ],
    },
    {
        "stem": "djinn", "race": 51, "name": "green djinn", "article": "a",
        "outfit": 51, "corpse": 4075, "exp": 190,
        "hp": 330, "spd": 52, "atk": 42, "def": 26, "arm": 18, "fist": 38,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 4, 16) -> damage (4, 75, 35) : 28",
            "victim (7, 5, 11) -> damage (8, 70, 30) : 25",
            "victim (5, 0, 24) -> drunken (1, 0, 15) : 18",
            "victim (5, 0, 14) -> outfit (21, 0, 8) : 12",
        ],
        "talk": ["Good wishes are for fairytales.", "I grant you a deathwish!"],
        "loot": [(3031, 65, 800), (3584, 3, 350), (3032, 1, 35), (2933, 1, 60),
                 (3574, 1, 25)],
    },
    {
        "stem": "efreet", "race": 103, "name": "efreet", "article": "an",
        "outfit": 103, "corpse": 4243, "exp": 300,
        "hp": 550, "spd": 60, "atk": 56, "def": 34, "arm": 24, "fist": 50,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 4, 16) -> damage (4, 110, 50) : 30",
            "origin (3, 12) -> damage (8, 95, 45) : 22",
            "victim (7, 0, 14) -> speed (-80, 0, 12) : 18",
            "actor (13) -> healing (75, 45) : 22",
            "actor (13) -> summon (51, 2) : 18",
        ],
        "talk": ["I grant you a deathwish!", "Muhahahaha!"],
        "loot": [(3031, 80, 850), (3584, 4, 400), (3032, 2, 50), (3071, 1, 35),
                 (3574, 1, 35), (2933, 1, 80)],
    },
    {
        "stem": "marid", "race": 104, "name": "marid", "article": "a",
        "outfit": 104, "corpse": 4251, "exp": 300,
        "hp": 550, "spd": 60, "atk": 56, "def": 34, "arm": 24, "fist": 50,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 5, 11) -> damage (8, 115, 55) : 30",
            "origin (3, 11) -> damage (8, 95, 45) : 22",
            "victim (5, 0, 24) -> drunken (1, 0, 15) : 18",
            "actor (13) -> healing (75, 45) : 22",
        ],
        "talk": ["Simsalabim!", "Feel the power of my magic, tiny mortal!"],
        "loot": [(3031, 80, 850), (3588, 5, 450), (3029, 2, 50), (3574, 1, 35),
                 (2948, 1, 60)],
    },
    {
        "stem": "yeti", "race": 110, "name": "yeti", "article": "a",
        "outfit": 110, "corpse": 4271, "exp": 460,
        "hp": 950, "spd": 66, "atk": 74, "def": 42, "arm": 28, "fist": 65,
        "flags": ["KickBoxes", "SeeInvisible", "NoEnergy", "NoParalyze"],
        "spells": [
            "victim (6, 28, 2) -> damage (1, 130, 60) : 28",
            "angle (0, 5, 3) -> damage (8, 150, 75) : 22",
        ],
        "talk": ["Yooodelaaahooohooo!", "Yooodelaaaheeeheee!"],
        "loot": [(3031, 85, 850), (3577, 4, 750), (3582, 3, 600), (2992, 5, 400),
                 (3553, 1, 20)],
    },
    {
        "stem": "dragon", "race": 34, "name": "dragon", "article": "a",
        "outfit": 34, "corpse": 4025, "exp": 700, "flee": 280,
        "hp": 1000, "spd": 56, "atk": 68, "def": 38, "arm": 25, "fist": 58,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoPoison", "NoParalyze"],
        "spells": [
            "destination (7, 4, 7, 1) -> damage (4, 110, 55) : 28",
            "angle (0, 7, 16) -> damage (4, 155, 85) : 20",
            "actor (13) -> healing (65, 38) : 22",
        ],
        "talk": ["#Y FCHHHHH", "#Y GROOAAARRR"],
        "loot": [(3031, 95, 850), (3583, 3, 600), (3349, 1, 140), (3286, 1, 120),
                 (3351, 1, 90), (3357, 1, 80), (3275, 1, 45), (3280, 1, 20),
                 (3322, 1, 18), (3416, 1, 15), (3071, 1, 25), (3028, 1, 25)],
    },
    {
        "stem": "dragonlord", "race": 39, "name": "dragon lord", "article": "a",
        "outfit": 39, "corpse": 4036, "exp": 2100, "flee": 300,
        "hp": 1900, "spd": 72, "atk": 88, "def": 52, "arm": 35, "fist": 78,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoPoison", "NoParalyze"],
        "spells": [
            "destination (7, 4, 7, 2) -> damage (4, 180, 95) : 30",
            "angle (0, 7, 16) -> damage (4, 240, 130) : 22",
            "destination (7, 4, 16, 1) -> field (1) : 20",
            "actor (13) -> healing (95, 55) : 25",
        ],
        "talk": ["#Y ZCHHHHH", "#Y YOU WILL BURN!"],
        "loot": [(3031, 100, 900), (3583, 5, 700), (2842, 1, 80), (3280, 1, 30),
                 (3386, 1, 12), (3392, 1, 15), (3428, 1, 18), (3079, 1, 15), (3029, 2, 45)],
    },
    {
        "stem": "behemoth", "race": 55, "name": "behemoth", "article": "a",
        "outfit": 55, "corpse": 4091, "exp": 2500,
        "hp": 2500, "spd": 84, "atk": 115, "def": 65, "arm": 50, "fist": 96,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 12, 1) -> damage (1, 185, 95) : 30",
            "actor (14) -> speed (90, 0, 12) : 20",
        ],
        "talk": ["#Y You're so little!", "#Y Human flesh - delicious!", "#Y Crush the intruders!"],
        "loot": [(3031, 100, 900), (3577, 6, 750), (3275, 1, 120), (3265, 1, 90),
                 (3357, 1, 140), (3387, 1, 20), (3554, 1, 18), (3342, 1, 12), (3033, 2, 50)],
    },
    {
        "stem": "demon", "race": 35, "name": "demon", "article": "a",
        "outfit": 35, "corpse": 4029, "blood": "Fire", "exp": 6000,
        "hp": 8200, "spd": 88, "atk": 135, "def": 75, "arm": 55, "fist": 110,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "destination (7, 4, 7, 2) -> damage (4, 240, 130) : 32",
            "angle (0, 8, 12) -> damage (8, 380, 210) : 20",
            "victim (1, 0, 14) -> damage (256, 120, 65) : 22",
            "destination (7, 4, 16, 0) -> field (1) : 22",
            "actor (13) -> healing (240, 130) : 25",
            "actor (13) -> summon (49, 2) : 18",
        ],
        "talk": ["#Y YOUR SOUL WILL BE MINE!", "#Y MUHAHAHAHA!", "#Y CHAMEK ATH UTHUL ARAK!"],
        "loot": [(3031, 100, 950), (3731, 6, 550), (3281, 1, 35), (3320, 1, 45),
                 (3280, 1, 60), (3364, 1, 18), (3366, 1, 10), (3414, 1, 15),
                 (3420, 1, 25), (3063, 1, 45), (3098, 1, 50)],
    },

    # =========================================================================
    # 7. Espgard Unique World Bosses (6 Bosses across Dungeons & Frontier)
    # =========================================================================
    {
        "stem": "ruthless_rat_king", "race": 220, "name": "Festerfang the Rat King", "article": "",
        "outfit": 56, "corpse": 4097, "exp": 180,
        "hp": 220, "spd": 48, "atk": 24, "def": 16, "arm": 8, "poison": 25, "fist": 28,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison"],
        "spells": [
            "actor (13) -> summon (56, 3) : 28",
            "actor (13) -> healing (30, 15) : 20",
        ],
        "talk": ["#Y SQUEAK! THE SEWERS BELONG TO ME!", "Gnaw their bones, my children!"],
        "loot": [(3031, 65, 1000), (3607, 4, 900), (3307, 1, 400), (3425, 1, 350),
                 (3097, 1, 250)],
    },
    {
        "stem": "dread_captain_vance", "race": 221, "name": "Dread Captain Vance", "article": "",
        "outfit": (134, 95, 114, 95, 115), "corpse": 4240, "exp": 950,
        "hp": 1150, "spd": 68, "atk": 64, "def": 42, "arm": 26, "fist": 58,
        "flags": ["KickBoxes", "SeeInvisible", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (6, 19, 0) -> damage (1, 95, 45) : 32",
            "victim (5, 0, 24) -> drunken (1, 0, 15) : 22",
            "actor (13) -> summon (48, 2) : 20",
        ],
        "talk": ["#Y NO QUARTER FOR LANDLUBBERS!", "Sink their hopes into the brine!"],
        "loot": [(3031, 100, 1000), (3273, 1, 800), (3370, 1, 250), (3419, 1, 200),
                 (3026, 3, 600), (3056, 1, 350)],
    },
    {
        "stem": "general_grokka", "race": 222, "name": "Warlord Grokka", "article": "",
        "outfit": 2, "corpse": 3966, "exp": 1800,
        "hp": 2100, "spd": 74, "atk": 88, "def": 52, "arm": 34, "fist": 78,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (6, 19, 0) -> damage (1, 145, 70) : 35",
            "actor (14) -> speed (75, 0, 12) : 22",
            "actor (13) -> summon (8, 2) : 20",
        ],
        "talk": ["#Y ESPGARD WILL BURN UNDER ORCISH IRON!", "#Y KRAK ORRRRRRK!"],
        "loot": [(3031, 100, 1000), (3280, 1, 300), (3322, 1, 250), (3381, 1, 200),
                 (3382, 1, 200), (3391, 1, 350), (3091, 1, 500)],
    },
    {
        "stem": "high_inquisitor_malakor", "race": 223, "name": "Archprelate Malakor", "article": "",
        "outfit": 9, "corpse": 4240, "exp": 2600,
        "hp": 2400, "spd": 72, "atk": 62, "def": 48, "arm": 32, "fist": 55,
        "flags": ["KickBoxes", "DistanceFighting", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 32, 18) -> damage (256, 175, 90) : 35",
            "origin (4, 18) -> damage (256, 160, 80) : 22",
            "actor (13) -> healing (190, 110) : 28",
            "actor (13) -> summon (37, 2) : 22",
        ],
        "talk": ["#Y THE ABYSS BENEATH ESPGARD AWAKENS!", "Your mortal prayers cannot reach the surface!"],
        "loot": [(3031, 100, 1000), (3324, 1, 350), (3567, 1, 250), (3434, 1, 220),
                 (3079, 1, 180), (3063, 1, 400)],
    },
    {
        "stem": "pharaoh_khephren", "race": 224, "name": "Pharaoh Khephren", "article": "",
        "outfit": 86, "corpse": 4215, "blood": "Slime", "exp": 3800,
        "hp": 3600, "spd": 76, "atk": 96, "def": 60, "arm": 42, "poison": 80, "fist": 86,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "victim (7, 32, 18) -> damage (256, 210, 110) : 30",
            "origin (4, 14) -> damage (256, 190, 95) : 24",
            "victim (7, 0, 14) -> speed (-95, 0, 12) : 20",
            "actor (13) -> healing (240, 140) : 28",
            "actor (13) -> summon (84, 2) : 20",
        ],
        "talk": ["#Y BOW BEFORE THE ETERNAL DYNASTY OF SUNSCORCH!", "The sands shall swallow your memory!"],
        "loot": [(3031, 100, 1000), (3042, 4, 800), (3330, 1, 180), (3440, 1, 250),
                 (3360, 1, 150), (3025, 1, 400), (3027, 4, 600)],
    },
    {
        "stem": "ignis_the_eternal", "race": 225, "name": "Ignis the Eternal", "article": "",
        "outfit": 35, "corpse": 4029, "blood": "Fire", "exp": 9500,
        "hp": 11000, "spd": 94, "atk": 155, "def": 85, "arm": 62, "fist": 125,
        "flags": ["KickBoxes", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison", "NoParalyze"],
        "spells": [
            "destination (7, 4, 7, 3) -> damage (4, 310, 170) : 35",
            "angle (0, 8, 12) -> damage (8, 440, 250) : 24",
            "origin (4, 16) -> damage (4, 280, 150) : 22",
            "actor (13) -> healing (320, 180) : 28",
            "actor (13) -> summon (39, 1) : 18",
        ],
        "talk": ["#Y THE MOLTEN HEART OF ESPGARD IS MINE!", "#Y ASH AND CINDER SHALL RECLAIM THE REALM!"],
        "loot": [(3031, 100, 1000), (3281, 1, 250), (3366, 1, 150), (3364, 1, 220),
                 (3414, 1, 220), (3554, 1, 250), (3365, 1, 180), (3063, 2, 600)],
    },
    {
        # lord of the Abyss, seven floors under Espgard, below Deepforge
        "stem": "azgoroth_the_abyssal", "race": 226, "name": "Azgoroth the Abyssal", "article": "",
        "outfit": 55, "corpse": 4091, "blood": "Blood", "exp": 12000,
        "hp": 14000, "spd": 98, "atk": 170, "def": 90, "arm": 70, "fist": 130,
        "flags": ["KickBoxes", "KickCreatures", "SeeInvisible", "NoBurning", "NoEnergy", "NoPoison",
                  "NoParalyze"],
        "spells": [
            "destination (7, 4, 7, 3) -> damage (4, 330, 180) : 32",
            "angle (0, 8, 12) -> damage (8, 460, 260) : 24",
            "origin (4, 16) -> damage (1, 300, 160) : 22",
            "actor (13) -> healing (340, 200) : 26",
        ],
        "talk": ["#Y THE ABYSS DOES NOT GIVE BACK WHAT IT TAKES!", "#Y DEEPFORGE WILL BURN NEXT!"],
        "loot": [(3031, 100, 1000), (3043, 3, 700), (3420, 1, 160), (3356, 1, 160),
                 (3388, 1, 90), (3028, 4, 600), (3030, 4, 600), (3415, 1, 220)],
    },
]


ESPGARD_RAIDS = [
    ("espgardrats", "SmallRaid", 86400, "Rat Plague in the Espgard Sewers! Hungry rodents swarm the grates!", [
        (32097, 32212, 8, 5, 21, (6, 10)),
        (32097, 32212, 9, 4, 56, (4, 8)),
    ]),
    ("espgardorcs", "BigRaid", 172800, "War horns echo from the East! The Orcish Horde marches from the Eastern Fortress!", [
        (32165, 32206, 7, 6, 5, (4, 6)),
        (32168, 32206, 7, 6, 50, (3, 5)),
        (32172, 32206, 7, 5, 7, (2, 4)),
        (32175, 32206, 7, 4, 59, (1, 2)),
    ]),
    ("espgardundead", "BigRaid", 172800, "Restless bones stir in the Western Haunted Ghostlands!", [
        (31970, 32215, 7, 6, 33, (4, 7)),
        (31968, 32215, 7, 5, 18, (3, 5)),
        (31965, 32215, 7, 4, 37, (1, 2)),
    ]),
    ("frostpeakyetis", "SmallRaid", 259200, "Blizzards howl across Frostpeak Glacier as Yetis descend the slopes!", [
        (32100, 32010, 7, 6, 110, (2, 3)),
        (32104, 32012, 7, 6, 42, (3, 5)),
    ]),
    ("sunscorchscarabs", "SmallRaid", 172800, "The sands of Sunscorch Desert churn with a Scarab Swarm!", [
        (32135, 32360, 7, 6, 83, (4, 7)),
        (32135, 32365, 7, 5, 79, (1, 3)),
    ]),
    ("greenmirespiders", "SmallRaid", 172800, "Venomous webs spread across the Green Mire Swamp!", [
        (32200, 32210, 7, 6, 36, (5, 8)),
        (32205, 32212, 7, 5, 38, (1, 2)),
    ]),
    ("tiquandaapes", "SmallRaid", 172800, "Drums beat in the Tiquanda Jungle as the Banuta Apes rally!", [
        (32250, 32290, 7, 6, 116, (4, 6)),
        (32254, 32292, 7, 5, 117, (2, 4)),
        (32258, 32294, 7, 5, 118, (2, 3)),
    ]),
    ("piratecovelanding", "SmallRaid", 172800, "Black sails on the southern horizon! Smugglers and Corsairs make landfall!", [
        (32050, 32365, 7, 6, 202, (4, 6)),
        (32054, 32365, 7, 5, 201, (3, 5)),
    ]),
    ("dragoncaldera", "BigRaid", 259200, "The Western Dragon Crags erupt in flame as Dragons take flight!", [
        (31890, 32145, 7, 6, 34, (2, 4)),
        (31890, 32080, 7, 5, 39, (1, 2)),
    ]),
    ("abyssalcult", "BigRaid", 259200, "Dark chants reverberate from the Catacombs beneath Espgard!", [
        (32097, 32212, 10, 5, 66, (3, 5)),
        (32097, 32212, 11, 5, 212, (2, 4)),
    ]),
]


def main():
    ESPGARD_MON.mkdir(parents=True, exist_ok=True)
    for old in ESPGARD_MON.glob("*.mon"):
        old.unlink()
    for old in ESPGARD_MON.glob("*.evt"):
        old.unlink()

    seen_races = set()
    seen_stems = set()
    for m in MONSTERS:
        assert m["race"] not in seen_races, f"Duplicate race {m['race']}"
        assert m["stem"] not in seen_stems, f"Duplicate stem {m['stem']}"
        seen_races.add(m["race"])
        seen_stems.add(m["stem"])
        out_path = ESPGARD_MON / f"{m['stem']}.mon"
        out_path.write_text(render_monster(m), encoding="ascii")

    for stem, rtype, interval, msg, waves in ESPGARD_RAIDS:
        lines = [
            "# Espgard Server Raid Event",
            f"Type      = {rtype}",
            f"Interval  = {interval}",
            "",
            "Delay     = 1",
            f'Message   = "{msg}"',
            "",
        ]
        for idx, (rx, ry, rz, spread, race, (cmin, cmax)) in enumerate(waves, start=1):
            lines.extend([
                f"Delay     = {idx * 2}",
                f"Position  = [{rx},{ry},{rz}]",
                f"Spread    = {spread}",
                f"Race      = {race}",
                f"Count     = ({cmin},{cmax})",
                "Lifetime  = 7200",
                "",
            ])
        (ESPGARD_MON / f"{stem}.evt").write_text("\n".join(lines), encoding="ascii")

    print(f"Generated {len(MONSTERS)} clean-room .mon files and {len(ESPGARD_RAIDS)} .evt raid files in {ESPGARD_MON}")


if __name__ == "__main__":
    main()
