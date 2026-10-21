#!/usr/bin/env python3
"""Generate 28 fresh, original NPCs and gen-bank.ndb for Espgard (data/espgard/npc/)."""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ESPGARD_NPC = ROOT / "data" / "espgard" / "npc"


GEN_BANK_NDB = """# Espgard Clean-Room Banking Behaviour (Tibia 7.70 Format)
"bank" -> "We safeguard the gold of Espgard's citizens! You can 'deposit', 'withdraw', check your 'balance', or 'change gold'."
"balance" -> "I will gladly check your royal vault balance."
"deposit" -> "Please tell me how much gold you wish to deposit into the Espgard Royal Vault."
"withdraw" -> "Please tell me how much gold you would like to withdraw from your account."
"change", "gold" -> "I can exchange 100 gold coins for 1 platinum coin, or 100 platinum coins for 1 crystal coin."
"change", "platinum" -> "Would you like to change platinum into gold or crystal coins?"
"change", "crystal" -> "I can exchange 1 crystal coin into 100 platinum coins whenever you wish."
"""


def build_trade_rules(buy_items=None, sell_items=None):
    """Build standard RealOTS-compatible buy/sell rules with Topic=1 (buy) and Topic=2 (sell)."""
    rules = []
    buy_items = buy_items or []
    sell_items = sell_items or []

    for keywords, item_id, price, article_name in buy_items:
        kw_str = ", ".join(f'"{k}"' for k in keywords)
        rules.append(
            f'{kw_str} -> Type={item_id}, Amount=1, Price={price}, '
            f'"Do you want to buy {article_name} for %P gold?", Topic=1'
        )
        rules.append(
            f'{kw_str}, %1, 1<%1 -> Type={item_id}, Amount=%1, Price={price}*%1, '
            f'"Do you want to buy %A {keywords[-1]}s for %P gold?", Topic=1'
        )

    for keywords, item_id, price, article_name in sell_items:
        kw_str = ", ".join(f'"{k}"' for k in keywords)
        rules.append(
            f'"sell", {kw_str} -> Type={item_id}, Amount=1, Price={price}, '
            f'"Do you want to sell {article_name} for %P gold?", Topic=2'
        )
        rules.append(
            f'"sell", {kw_str}, %1, 1<%1 -> Type={item_id}, Amount=%1, Price={price}*%1, '
            f'"Do you want to sell %A {keywords[-1]}s for %P gold?", Topic=2'
        )

    if buy_items:
        rules.extend([
            'Topic=1, "yes", CountMoney>=Price -> "Here you are! May it serve you well.", DeleteMoney, Create(Type)',
            'Topic=1, "yes" -> "Alas, you do not have enough gold coins for that purchase."',
            'Topic=1 -> "Perhaps another time then."',
        ])
    if sell_items:
        rules.extend([
            'Topic=2, "yes", Count(Type)>=Amount -> "A pleasure doing business with you! Here is your gold.", Delete(Type), CreateMoney',
            'Topic=2, "yes" -> "You do not seem to carry that item with you."',
            'Topic=2 -> "Very well, keep it if you prefer."',
        ])
    return rules


def build_spell_rules(spells):
    """Build spell teaching rules using Topic=3."""
    rules = []
    for keywords, spell_id, price, spell_title in spells:
        kw_str = ", ".join(f'"{k}"' for k in keywords)
        rules.append(
            f'{kw_str} -> Type={spell_id}, Price={price}, '
            f'"Do you wish to learn the spell \'{spell_title}\' for %P gold?", Topic=3'
        )
    rules.extend([
        'Topic=3, "yes", SpellKnown(Type)=1 -> "You have already mastered that incantation."',
        'Topic=3, "yes", Level<SpellLevel(Type) -> Amount=SpellLevel(Type), "You must reach at least level %A before learning that spell."',
        'Topic=3, "yes", CountMoney>=Price -> "Heed my words and etch the arcane syllables into your mind!", DeleteMoney, TeachSpell(Type), EffectOpp(13)',
        'Topic=3, "yes" -> "You do not have enough gold coins to pay for the tuition."',
        'Topic=3 -> "Return when your mind is ready for further study."',
    ])
    return rules


def render_npc(npc):
    x, y, z = npc["home"]
    o_type, c1, c2, c3, c4 = npc["outfit"]
    outfit_str = f"({o_type}, {c1})" if o_type == 0 else f"({o_type}, {c1}-{c2}-{c3}-{c4})"
    lines = [
        "# Espgard Clean-Room NPC Definition (Tibia 7.70 Format)",
        f'Name = "{npc["name"]}"',
        f'Sex = {npc["sex"]}',
        f'Race = {npc["race"]}',
        f'Outfit = {outfit_str}',
        f'Home = [{x},{y},{z}]',
        f'Radius = {npc.get("radius", 2)}',
        f'GoStrength = {npc.get("go", 8)}',
        "Behaviour = {",
    ]
    if npc.get("include_bank"):
        lines.append('@"gen-bank.ndb"')
    for r in npc["rules"]:
        lines.append(r.replace("\u2014", " - "))
    lines.append("}")
    lines.append("")
    return "\n".join(lines)


NPCS = [
    # 1. High Priestess Seraphina (Grand Sanctuary of Espgard)
    {
        "stem": "seraphina", "name": "Priestess Seraphina", "sex": "female", "race": 1,
        "outfit": (138, 0, 79, 79, 0), "home": (32097, 32204, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Blessings of the Astral Flame upon you, %N! Say \'heal\' if you are wounded, \'citizen\' to make Espgard your home, or \'espgard\' for guidance."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Patience, child of light. I will tend to you after %N."',
            'BUSY, "hi$", ! -> *',
            'BUSY, "heal$", HP<65, ! -> "Receive the grace of the Sanctuary!", HP=65, Burning(0,0), Poison(0,0), EffectOpp(13)',
            'BUSY, ! -> NOP',
            'VANISH -> "May the eternal lanterns guide your footsteps."',
            '"bye" -> "Walk in the light of Espgard, %N.", Idle',
            '"farewell" -> *',
            '"heal", Burning>0 -> "The searing flames are quenched by sacred water.", Burning(0,0), EffectOpp(13)',
            '"heal", Poison>0 -> "The venom leaves your veins.", Poison(0,0), EffectOpp(13)',
            '"heal", HP<65 -> "Your wounds are mended by the Sanctuary\'s light!", HP=65, EffectOpp(13)',
            '"heal" -> "You are already in sound health, %N. Return whenever your vitality drops below 65 hitpoints."',
            '"help" -> *',
            '"citizen" -> "You are now a sworn citizen of Espgard! Should you fall in battle, your soul will return to this Sanctuary.", StartPosition(32097,32205,7), EffectOpp(13)',
            '"home" -> *',
            '"espgard" -> "Espgard is a free haven ringed by sixty hunting grounds: the Whispering Woods and Frostpeak to the north, Elven Glades and Tiquanda to the east, the Minotaur Labyrinth and Sunscorch Desert to the south, and Dwarven Mines and Dragon Crags to the west."',
            '"sewer" -> "The iron grates along our cobblestone streets lead into the Old Sewers and Cisterns below the city, where rats, bugs, and spiders lurk—ideal for beginning adventurers."',
            '"oracle" -> "Ascend the marble stairs behind me to commune with the Astral Oracle on the upper balcony."',
            '"time" -> "The Sanctuary sundial reads %T, %N."',
        ],
    },

    # 2. The Astral Oracle (Upper Floor of Grand Sanctuary, Z=6)
    {
        "stem": "aethelgard", "name": "The Astral Oracle", "sex": "male", "race": 1,
        "outfit": (0, 2031, 0, 0, 0), "home": (32097, 32203, 6), "radius": 0, "go": 0,
        "rules": [
            'ADDRESS, "hello$", ! -> "%N, you stand before the Astral Oracle of Espgard. Do you seek a \'vocation\' (knight, paladin, sorcerer, druid) or a \'passage\' to the frontier?"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "SILENCE, %N. DESTINY SPEAKS TO ONE SOUL AT A TIME."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "DESTINY AWAITS YOUR RETURN."',
            '"bye" -> "GO FORTH AND CARVE YOUR LEGEND, %N.", Idle',
            '"farewell" -> *',
            '"vocation" -> "Speak the path your soul desires: \'knight\', \'paladin\', \'sorcerer\', or \'druid\'."',
            '"knight" -> Type=1, "A Knight wields blade, axe, and shield on the front line. Do you swear to become a Knight?", Topic=1',
            '"paladin" -> Type=2, "A Paladin masters bow, bolt, and sacred harmony. Do you swear to become a Paladin?", Topic=1',
            '"sorcerer" -> Type=3, "A Sorcerer commands destructive fire, energy, and death magic. Do you swear to become a Sorcerer?", Topic=1',
            '"druid" -> Type=4, "A Druid channels nature\'s healing and elemental wrath. Do you swear to become a Druid?", Topic=1',
            'Topic=1, "yes" -> "SO BE IT! YOUR SOUL IS FORGED ANEW!", Profession(Type), HP=185, EffectOpp(13)',
            'Topic=1 -> "THEN CONTEMPLATE YOUR PATH FURTHER."',
            '"passage" -> "I can project your spirit to the \'citadel\', the \'sewers\', the \'forest\', or the \'desert\'. Which do you choose?"',
            '"citadel" -> "BEHOLD THE CITADEL OF ESPGARD!", Teleport(32119,32180,7), EffectOpp(11), Idle',
            '"sewers" -> "DESCEND INTO THE CATACOMBS!", Teleport(32097,32211,8), EffectOpp(11), Idle',
            '"forest" -> "ENTER THE NORTHERN WHISPERING WOODS!", Teleport(32097,32145,7), EffectOpp(11), Idle',
            '"desert" -> "STEP UPON THE SUNSCORCH SANDS!", Teleport(32097,32285,7), EffectOpp(11), Idle',
        ],
    },

    # 3. Master Banker Aurelius (Royal Vault & Depot)
    {
        "stem": "aurelius", "name": "Aurelius", "sex": "male", "race": 1,
        "outfit": (132, 78, 79, 95, 115), "home": (32083, 32203, 7), "radius": 1,
        "include_bank": True,
        "rules": [
            'ADDRESS, "hello$", ! -> "Welcome to the Royal Vault of Espgard, %N! How may I assist with your \'bank\' account, \'balance\', \'deposit\', \'withdraw\', or \'change gold\'?"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "One moment please, %N. Counting gold requires absolute precision."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Guard your purse well out there!"',
            '"bye" -> "May your coffers ever overflow, %N!", Idle',
            '"farewell" -> *',
            '"job" -> "I am the Lord Treasurer of Espgard\'s Royal Vault."',
            '"depot" -> "The depot lockers in the adjoining hall keep your equipment and loot completely safe."',
            '"time" -> "By the Royal Vault chronometer, it is %T."',
        ],
    },

    # 4. Postmistress Lyra (Royal Post Office)
    {
        "stem": "lyra", "name": "Lyra", "sex": "female", "race": 1,
        "outfit": (136, 58, 86, 86, 95), "home": (32074, 32203, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Greetings, %N! Welcome to the Espgard Royal Post. I sell \'parcel\' (10 gp), \'label\' (1 gp), \'letter\' (5 gp), and \'backpack\' (10 gp)."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Just a second, %N, I am stamping a parcel!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Safe travels!"',
            '"bye" -> "Until next time, %N!", Idle',
            '"farewell" -> *',
            '"job" -> "I oversee all mail and courier dispatches across Espgard."',
            '"trade" -> "I sell parcels (10 gp), labels (1 gp), letters (5 gp), and backpacks (10 gp)."',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["parcel"], 3503, 10, "a parcel"),
                (["label"], 3507, 1, "a label"),
                (["letter"], 3505, 5, "a stamped letter"),
                (["backpack"], 2854, 10, "a brown backpack"),
            ],
        ),
    },

    # 5. Thargrim Ironhand (Master Blacksmith - Weapons)
    {
        "stem": "thargrim", "name": "Thargrim Ironhand", "sex": "male", "race": 1,
        "outfit": (131, 95, 38, 57, 115), "home": (32114, 32202, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Hail, %N! Welcome to the Ironhand Forge. Ask for my \'weapons\' if you want to buy or \'sell\' blades, axes, or clubs!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Hold your horses, %N! Can\'t you see the iron is hot?"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Don\'t let your blade rust!"',
            '"bye" -> "Strike true, %N!", Idle',
            '"farewell" -> *',
            '"job" -> "I forge the finest steel in Espgard—learned the craft in the deep Kazordoon halls to the west!"',
            '"weapons" -> "I sell and buy dagger, rapier, sabre, sword, longsword, spike sword, two handed sword, hand axe, hatchet, axe, battle axe, halberd, double axe, mace, morning star, battle hammer, and war hammer."',
            '"trade" -> *',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["dagger"], 3267, 5, "a dagger"),
                (["rapier"], 3272, 15, "a rapier"),
                (["sabre"], 3273, 25, "a sabre"),
                (["sword"], 3264, 85, "a sword"),
                (["longsword"], 3285, 160, "a longsword"),
                (["spike", "sword"], 3271, 800, "a spike sword"),
                (["two", "handed", "sword"], 3265, 950, "a two handed sword"),
                (["hand", "axe"], 3268, 8, "a hand axe"),
                (["hatchet"], 3276, 85, "a hatchet"),
                (["axe"], 3274, 20, "an axe"),
                (["battle", "axe"], 3266, 235, "a battle axe"),
                (["halberd"], 3269, 1200, "a halberd"),
                (["club"], 3270, 5, "a club"),
                (["mace"], 3286, 90, "a mace"),
                (["morning", "star"], 3282, 430, "a morning star"),
                (["battle", "hammer"], 3305, 350, "a battle hammer"),
            ],
            sell_items=[
                (["dagger"], 3267, 2, "a dagger"),
                (["rapier"], 3272, 5, "a rapier"),
                (["sabre"], 3273, 12, "a sabre"),
                (["sword"], 3264, 25, "a sword"),
                (["longsword"], 3285, 51, "a longsword"),
                (["two", "handed", "sword"], 3265, 450, "a two handed sword"),
                (["fire", "sword"], 3280, 4000, "a fire sword"),
                (["hand", "axe"], 3268, 4, "a hand axe"),
                (["hatchet"], 3276, 25, "a hatchet"),
                (["axe"], 3274, 7, "an axe"),
                (["battle", "axe"], 3266, 80, "a battle axe"),
                (["halberd"], 3269, 400, "a halberd"),
                (["double", "axe"], 3275, 260, "a double axe"),
                (["mace"], 3286, 30, "a mace"),
                (["morning", "star"], 3282, 100, "a morning star"),
                (["battle", "hammer"], 3305, 120, "a battle hammer"),
                (["war", "hammer"], 3279, 1200, "a war hammer"),
            ],
        ),
    },

    # 6. Brynhild Steelweaver (Master Armorer & Shieldsmith)
    {
        "stem": "brynhild", "name": "Brynhild Steelweaver", "sex": "female", "race": 1,
        "outfit": (139, 77, 76, 76, 95), "home": (32114, 32211, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Well met, %N! No adventurer survives the depths without sturdy \'armor\', \'helmets\', \'legs\', or \'shields\'. What do you need?"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Wait your turn, %N! I am fitting a breastplate."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Keep your shield raised!"',
            '"bye" -> "May your armor turn every blow, %N!", Idle',
            '"farewell" -> *',
            '"armor" -> "I buy and sell leather armor, studded armor, chain armor, brass armor, scale armor, plate armor, and knight armor."',
            '"helmets" -> "I trade leather helmet, chain helmet, iron helmet, and steel helmet."',
            '"legs" -> "I trade leather legs, studded legs, chain legs, brass legs, and plate legs."',
            '"shields" -> "I trade wooden shield, studded shield, brass shield, plate shield, dwarven shield, battle shield, guardian shield, and dragon shield."',
            '"trade" -> "Ask about \'armor\', \'helmets\', \'legs\', or \'shields\'!"',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["leather", "armor"], 3361, 25, "a leather armor"),
                (["studded", "armor"], 3378, 90, "a studded armor"),
                (["chain", "armor"], 3358, 200, "a chain armor"),
                (["brass", "armor"], 3359, 450, "a brass armor"),
                (["scale", "armor"], 3377, 260, "a scale armor"),
                (["plate", "armor"], 3357, 1200, "a plate armor"),
                (["leather", "helmet"], 3355, 12, "a leather helmet"),
                (["chain", "helmet"], 3352, 52, "a chain helmet"),
                (["iron", "helmet"], 3353, 390, "an iron helmet"),
                (["steel", "helmet"], 3351, 580, "a steel helmet"),
                (["leather", "legs"], 3552, 10, "leather legs"),
                (["studded", "legs"], 3362, 60, "studded legs"),
                (["chain", "legs"], 3558, 80, "chain legs"),
                (["brass", "legs"], 3372, 195, "brass legs"),
                (["wooden", "shield"], 3412, 15, "a wooden shield"),
                (["studded", "shield"], 3426, 50, "a studded shield"),
                (["brass", "shield"], 3411, 65, "a brass shield"),
                (["plate", "shield"], 3410, 125, "a plate shield"),
                (["dwarven", "shield"], 3425, 500, "a dwarven shield"),
            ],
            sell_items=[
                (["leather", "armor"], 3361, 10, "a leather armor"),
                (["studded", "armor"], 3378, 25, "a studded armor"),
                (["chain", "armor"], 3358, 70, "a chain armor"),
                (["brass", "armor"], 3359, 150, "a brass armor"),
                (["scale", "armor"], 3377, 75, "a scale armor"),
                (["plate", "armor"], 3357, 400, "a plate armor"),
                (["knight", "armor"], 3370, 5000, "a knight armor"),
                (["leather", "helmet"], 3355, 4, "a leather helmet"),
                (["chain", "helmet"], 3352, 17, "a chain helmet"),
                (["iron", "helmet"], 3353, 150, "an iron helmet"),
                (["steel", "helmet"], 3351, 293, "a steel helmet"),
                (["studded", "legs"], 3362, 15, "studded legs"),
                (["chain", "legs"], 3558, 25, "chain legs"),
                (["brass", "legs"], 3372, 49, "brass legs"),
                (["plate", "legs"], 3557, 115, "plate legs"),
                (["wooden", "shield"], 3412, 5, "a wooden shield"),
                (["studded", "shield"], 3426, 16, "a studded shield"),
                (["brass", "shield"], 3411, 25, "a brass shield"),
                (["plate", "shield"], 3410, 45, "a plate shield"),
                (["dwarven", "shield"], 3425, 100, "a dwarven shield"),
                (["battle", "shield"], 3413, 95, "a battle shield"),
                (["guardian", "shield"], 3415, 2000, "a guardian shield"),
                (["dragon", "shield"], 3416, 4000, "a dragon shield"),
            ],
        ),
    },

    # 7. Fletcher Vaelen (Distance Weapons & Ammunition)
    {
        "stem": "artemis", "name": "Fletcher Vaelen", "sex": "male", "race": 1,
        "outfit": (129, 95, 101, 120, 115), "home": (32125, 32202, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Swift winds, %N! I craft \'bow\', \'crossbow\', \'spear\', \'arrow\', \'poison arrow\', \'burst arrow\', \'bolt\', and \'power bolt\'."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "One moment, %N, I am fletching hawk feathers."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "May your arrows never miss!"',
            '"bye" -> "Aim for the heart, %N!", Idle',
            '"farewell" -> *',
            '"trade" -> "I sell bow (400 gp), crossbow (500 gp), spear (10 gp), arrow (2 gp), poison arrow (4 gp), burst arrow (15 gp), bolt (3 gp), and power bolt (8 gp). I also buy bows and crossbows."',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["bow"], 3350, 400, "a bow"),
                (["crossbow"], 3349, 500, "a crossbow"),
                (["spear"], 3277, 10, "a spear"),
                (["poison", "arrow"], 3448, 4, "a poison arrow"),
                (["burst", "arrow"], 3449, 15, "a burst arrow"),
                (["arrow"], 3447, 2, "an arrow"),
                (["power", "bolt"], 3450, 8, "a power bolt"),
                (["bolt"], 3446, 3, "a bolt"),
            ],
            sell_items=[
                (["bow"], 3350, 130, "a bow"),
                (["crossbow"], 3349, 160, "a crossbow"),
                (["spear"], 3277, 3, "a spear"),
            ],
        ),
    },

    # 8. Archmage Zephyra (Runes, Wands, Rods & Spellbooks)
    {
        "stem": "zephyra", "name": "Archmage Zephyra", "sex": "female", "race": 1,
        "outfit": (138, 95, 52, 71, 95), "home": (32083, 32187, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Greetings, seeker of arcane mysteries! I purvey \'runes\', \'wands\', \'rods\', and \'spellbook\' in Espgard."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Please wait, %N, I am binding an elemental crystal."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "The ley lines of Espgard hum with power."',
            '"bye" -> "May your mana never wane, %N.", Idle',
            '"farewell" -> *',
            '"runes" -> "I sell blank rune (10 gp), light magic missile rune (40 gp), heavy magic missile rune (85 gp), great fireball rune (180 gp), explosion rune (220 gp), sudden death rune (325 gp), intense healing rune (95 gp), ultimate healing rune (175 gp), destroy field rune (60 gp), and magic wall rune (250 gp)."',
            '"wands" -> "For Sorcerers, I offer wand of vortex (500 gp), wand of dragonbreath (1000 gp), wand of plague (5000 gp), wand of cosmic energy (10000 gp), and wand of inferno (15000 gp)."',
            '"rods" -> "For Druids, I offer snakebite rod (500 gp), moonlight rod (1000 gp), volcanic rod (5000 gp), quagmire rod (10000 gp), and tempest rod (15000 gp)."',
            '"trade" -> "Ask about \'runes\', \'wands\', \'rods\', or \'spellbook\'!"',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["blank", "rune"], 3147, 10, "a blank rune"),
                (["spellbook"], 3059, 150, "a spellbook"),
                (["light", "magic", "missile"], 3174, 40, "a light magic missile rune"),
                (["heavy", "magic", "missile"], 3198, 85, "a heavy magic missile rune"),
                (["hmm"], 3198, 85, "a heavy magic missile rune"),
                (["great", "fireball"], 3191, 180, "a great fireball rune"),
                (["gfb"], 3191, 180, "a great fireball rune"),
                (["explosion"], 3200, 220, "an explosion rune"),
                (["sudden", "death"], 3155, 325, "a sudden death rune"),
                (["sd"], 3155, 325, "a sudden death rune"),
                (["intense", "healing", "rune"], 3152, 95, "an intense healing rune"),
                (["ih"], 3152, 95, "an intense healing rune"),
                (["ultimate", "healing", "rune"], 3160, 175, "an ultimate healing rune"),
                (["uh"], 3160, 175, "an ultimate healing rune"),
                (["destroy", "field"], 3148, 60, "a destroy field rune"),
                (["magic", "wall"], 3180, 250, "a magic wall rune"),
                (["wand", "of", "vortex"], 3074, 500, "a wand of vortex"),
                (["wand", "of", "dragonbreath"], 3075, 1000, "a wand of dragonbreath"),
                (["wand", "of", "plague"], 3072, 5000, "a wand of plague"),
                (["wand", "of", "cosmic", "energy"], 3073, 10000, "a wand of cosmic energy"),
                (["wand", "of", "inferno"], 3071, 15000, "a wand of inferno"),
                (["snakebite", "rod"], 3066, 500, "a snakebite rod"),
                (["moonlight", "rod"], 3070, 1000, "a moonlight rod"),
                (["volcanic", "rod"], 3069, 5000, "a volcanic rod"),
                (["quagmire", "rod"], 3065, 10000, "a quagmire rod"),
                (["tempest", "rod"], 3067, 15000, "a tempest rod"),
            ],
            sell_items=[
                (["spellbook"], 3059, 50, "a spellbook"),
                (["wand", "of", "vortex"], 3074, 150, "a wand of vortex"),
                (["wand", "of", "dragonbreath"], 3075, 300, "a wand of dragonbreath"),
                (["wand", "of", "plague"], 3072, 1500, "a wand of plague"),
                (["wand", "of", "cosmic", "energy"], 3073, 3000, "a wand of cosmic energy"),
                (["wand", "of", "inferno"], 3071, 4500, "a wand of inferno"),
                (["snakebite", "rod"], 3066, 150, "a snakebite rod"),
                (["moonlight", "rod"], 3070, 300, "a moonlight rod"),
                (["volcanic", "rod"], 3069, 1500, "a volcanic rod"),
                (["quagmire", "rod"], 3065, 3000, "a quagmire rod"),
                (["tempest", "rod"], 3067, 4500, "a tempest rod"),
            ],
        ),
    },

    # 9. Alchemist Sylvara (Potions, Antidotes, Healing Runes & Herbs)
    {
        "stem": "sylvara", "name": "Alchemist Sylvara", "sex": "female", "race": 1,
        "outfit": (138, 120, 101, 101, 115), "home": (32074, 32187, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Welcome to the Botanical Conservatory, %N! I brew \'antidote\', \'healing\' runes, \'vial\', and buy rare herbs and empty vials."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Just a moment, %N, this distillation cannot boil over!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Mind the poisonous spores in the Green Mire!"',
            '"bye" -> "Stay healthy and vigilant, %N!", Idle',
            '"farewell" -> *',
            '"healing" -> "I sell antidote rune (65 gp), intense healing rune (95 gp), ultimate healing rune (175 gp), and life ring (900 gp)."',
            '"trade" -> "Ask for \'antidote\', \'intense healing\', \'ultimate healing\', \'life ring\', or sell me your empty \'vial\' (5 gp)."',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["antidote"], 3153, 65, "an antidote rune"),
                (["intense", "healing"], 3152, 95, "an intense healing rune"),
                (["ultimate", "healing"], 3160, 175, "an ultimate healing rune"),
                (["life", "ring"], 3052, 900, "a life ring"),
                (["ring", "of", "healing"], 3098, 2000, "a ring of healing"),
            ],
            sell_items=[
                (["vial"], 2874, 5, "an empty vial"),
                (["flask"], 2874, 5, "an empty flask"),
            ],
        ),
    },

    # 10. Prospector Diggory (Tools, Rope, Shovel, Pick, Fishing, Light)
    {
        "stem": "diggory", "name": "Prospector Diggory", "sex": "male", "race": 1,
        "outfit": (128, 95, 115, 38, 115), "home": (32125, 32211, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Howdy, %N! Never delve into Espgard\'s caves without a \'rope\', \'shovel\', \'pick\', \'machete\', \'fishing rod\', \'torch\', or \'backpack\'!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Hold on, %N, I\'m coiling a fresh hemp rope!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Always carry a spare rope!"',
            '"bye" -> "Happy delving, %N!", Idle',
            '"farewell" -> *',
            '"tools" -> "I sell rope (50 gp), shovel (20 gp), pick (50 gp), machete (35 gp), scythe (12 gp), fishing rod (150 gp), torch (2 gp), backpack (10 gp), bag (4 gp), and worm (1 gp)."',
            '"trade" -> *',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["rope"], 3003, 50, "a rope"),
                (["shovel"], 3457, 20, "a shovel"),
                (["pick"], 3456, 50, "a pick"),
                (["machete"], 3308, 35, "a machete"),
                (["scythe"], 3453, 12, "a scythe"),
                (["fishing", "rod"], 3483, 150, "a fishing rod"),
                (["torch"], 2920, 2, "a torch"),
                (["backpack"], 2854, 10, "a backpack"),
                (["bag"], 2853, 4, "a bag"),
                (["worm"], 3492, 1, "a worm"),
            ],
            sell_items=[
                (["rope"], 3003, 15, "a rope"),
                (["shovel"], 3457, 8, "a shovel"),
                (["pick"], 3456, 15, "a pick"),
                (["machete"], 3308, 6, "a machete"),
                (["fishing", "rod"], 3483, 40, "a fishing rod"),
            ],
        ),
    },

    # 11. Innkeeper Barnabas (The Golden Gryphon Tavern)
    {
        "stem": "barnabas", "name": "Barnabas", "sex": "male", "race": 1,
        "outfit": (128, 38, 40, 115, 95), "home": (32079, 32215, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Welcome to The Golden Gryphon Tavern, %N! Pull up a stool and ask for \'food\'—meat, ham, bread, cheese, fish, or apples!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Right with you, %N! Pouring a frosty mug first."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Come back when you\'re hungry!"',
            '"bye" -> "Full belly and safe roads, %N!", Idle',
            '"farewell" -> *',
            '"food" -> "I serve meat (6 gp), ham (8 gp), bread (3 gp), cheese (4 gp), fish (5 gp), salmon (10 gp), apple (2 gp), and brown mushroom (10 gp)."',
            '"trade" -> *',
            '"offer" -> *',
            '"rumors" -> "Folks say smugglers dug a secret tunnel beneath the old cellar grates, leading all the way down to a forgotten Ossuary and Dwarven Forge!"',
        ] + build_trade_rules(
            buy_items=[
                (["meat"], 3577, 6, "a piece of meat"),
                (["ham"], 3582, 8, "a ham"),
                (["bread"], 3600, 3, "a loaf of bread"),
                (["cheese"], 3607, 4, "a wedge of cheese"),
                (["fish"], 3578, 5, "a fresh fish"),
                (["salmon"], 3579, 10, "a piece of salmon"),
                (["apple"], 3585, 2, "a crisp apple"),
                (["brown", "mushroom"], 3725, 10, "a brown mushroom"),
            ],
        ),
    },

    # 12. Mira Harvestsong (Western Windmill & Bakery)
    {
        "stem": "mira", "name": "Mira Harvestsong", "sex": "female", "race": 1,
        "outfit": (136, 78, 96, 115, 95), "home": (32062, 32215, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Good day, %N! You can harvest wheat in our western fields, grind it on the millstone, or buy fresh \'bread\', \'roll\', \'carrot\', and \'grapes\' from me!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Just taking a tray of loaves out of the oven, %N!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Enjoy the country breeze!"',
            '"bye" -> "May the harvest bless you, %N!", Idle',
            '"farewell" -> *',
            '"trade" -> "I sell bread (2 gp), roll (1 gp), carrot (2 gp), grapes (3 gp), and scythe (10 gp). I also buy cheese (2 gp) and meat (2 gp)!"',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["bread"], 3600, 2, "a warm loaf of bread"),
                (["roll"], 3601, 1, "a fresh roll"),
                (["carrot"], 3595, 2, "a crunchy carrot"),
                (["grapes"], 3592, 3, "a bunch of grapes"),
                (["scythe"], 3453, 10, "a scythe"),
            ],
            sell_items=[
                (["cheese"], 3607, 2, "a piece of cheese"),
                (["meat"], 3577, 2, "a piece of meat"),
                (["ham"], 3582, 4, "a ham"),
            ],
        ),
    },

    # 13. Garrett the Tanner (Western Tannery & Novice Outfitter)
    {
        "stem": "garrett", "name": "Garrett", "sex": "male", "race": 1,
        "outfit": (134, 115, 95, 114, 115), "home": (32062, 32203, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Greetings, %N! I tan hides and trade starter leather gear. Ask for \'trade\' if you have rat corpses, skulls, or leather armor to sell!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Hang on, %N, stretching a bear pelt here."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Happy hunting in the woods!"',
            '"bye" -> "Watch out for wolves in the northern brush, %N!", Idle',
            '"farewell" -> *',
            '"trade" -> "I sell leather armor (18 gp), leather helmet (9 gp), leather legs (8 gp), and leather boots (5 gp). I buy dead rats (2 gp), skulls (5 gp), leather armor (10 gp), and studded armor (25 gp)."',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["leather", "armor"], 3361, 18, "a leather armor"),
                (["leather", "helmet"], 3355, 9, "a leather helmet"),
                (["leather", "legs"], 3552, 8, "leather legs"),
                (["leather", "boots"], 3552, 5, "leather boots"),
            ],
            sell_items=[
                (["rat"], 3994, 2, "a dead rat"),
                (["skull"], 3114, 5, "a skull"),
                (["leather", "armor"], 3361, 10, "a leather armor"),
                (["studded", "armor"], 3378, 25, "a studded armor"),
            ],
        ),
    },

    # 14. Jeweler Cassian (Royal Lapidary - Gems, Rings & Amulets)
    {
        "stem": "cassian", "name": "Cassian", "sex": "male", "race": 1,
        "outfit": (132, 0, 114, 0, 95), "home": (32114, 32187, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Ah, %N! Welcome to the Royal Lapidary of Espgard. I appraise \'gems\', \'pearls\', \'rings\', and \'amulets\'."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "A moment please, %N, I am inspecting a flawless sapphire."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "All that glitters in Espgard passes through my hands."',
            '"bye" -> "May fortune shine upon you, %N.", Idle',
            '"farewell" -> *',
            '"gems" -> "I buy and sell small diamond (600/300 gp), small sapphire (500/250 gp), small ruby (500/250 gp), small emerald (500/250 gp), small amethyst (400/200 gp), white pearl (320/160 gp), and black pearl (560/280 gp)."',
            '"rings" -> "I sell wedding ring (990 gp), time ring (2000 gp), stealth ring (3500 gp), sword ring (500 gp), axe ring (500 gp), club ring (500 gp), and dwarven ring (200 gp)."',
            '"amulets" -> "I sell protection amulet (700 gp), silver amulet (100 gp), platinum amulet (5000 gp), and amulet of loss (50000 gp)."',
            '"trade" -> "Ask about \'gems\', \'rings\', or \'amulets\'!"',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["small", "diamond"], 3028, 600, "a small diamond"),
                (["small", "sapphire"], 3029, 500, "a small sapphire"),
                (["small", "ruby"], 3030, 500, "a small ruby"),
                (["small", "emerald"], 3032, 500, "a small emerald"),
                (["small", "amethyst"], 3033, 400, "a small amethyst"),
                (["white", "pearl"], 3026, 320, "a white pearl"),
                (["black", "pearl"], 3027, 560, "a black pearl"),
                (["wedding", "ring"], 3004, 990, "a wedding ring"),
                (["time", "ring"], 3053, 2000, "a time ring"),
                (["stealth", "ring"], 3049, 3500, "a stealth ring"),
                (["sword", "ring"], 3091, 500, "a sword ring"),
                (["axe", "ring"], 3092, 500, "an axe ring"),
                (["club", "ring"], 3093, 500, "a club ring"),
                (["dwarven", "ring"], 3097, 200, "a dwarven ring"),
                (["protection", "amulet"], 3084, 700, "a protection amulet"),
                (["platinum", "amulet"], 3055, 5000, "a platinum amulet"),
                (["amulet", "of", "loss"], 3057, 50000, "an amulet of loss"),
            ],
            sell_items=[
                (["small", "diamond"], 3028, 300, "a small diamond"),
                (["small", "sapphire"], 3029, 250, "a small sapphire"),
                (["small", "ruby"], 3030, 250, "a small ruby"),
                (["small", "emerald"], 3032, 250, "a small emerald"),
                (["small", "amethyst"], 3033, 200, "a small amethyst"),
                (["white", "pearl"], 3026, 160, "a white pearl"),
                (["black", "pearl"], 3027, 280, "a black pearl"),
                (["scarab", "coin"], 3042, 100, "a scarab coin"),
            ],
        ),
    },

    # 15. Isolde Oakwright (House Furnishings, Tapestries & Trophies)
    {
        "stem": "isolde", "name": "Isolde Oakwright", "sex": "female", "race": 1,
        "outfit": (136, 77, 68, 95, 115), "home": (32125, 32187, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Welcome to Oakwright Furnishings, %N! Furnishing one of Espgard\'s eighteen houses? Ask for my \'furniture\' or \'tapestry\' selection!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "One moment, %N, I am polishing a mahogany chest."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Nothing makes a villa feel like home quite like a royal tapestry!"',
            '"bye" -> "Enjoy your home in Espgard, %N!", Idle',
            '"farewell" -> *',
            '"furniture" -> "I sell chest (100 gp), candlestick (25 gp), candelabra (50 gp), red tapestry (80 gp), blue tapestry (80 gp), green tapestry (80 gp), and golden goblet (250 gp)."',
            '"tapestry" -> *',
            '"trade" -> *',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["chest"], 2472, 100, "a sturdy wooden chest"),
                (["candlestick"], 2917, 25, "a brass candlestick"),
                (["candelabra"], 2912, 50, "a tall candelabra"),
                (["red", "tapestry"], 2653, 80, "a red tapestry"),
                (["blue", "tapestry"], 2656, 80, "a blue tapestry"),
                (["green", "tapestry"], 2647, 80, "a green tapestry"),
                (["golden", "goblet"], 2903, 250, "a golden goblet"),
            ],
        ),
    },

    # 16. Grandmaster Valerius (Knight Spell Trainer - Citadel)
    {
        "stem": "valerius", "name": "Grandmaster Valerius", "sex": "male", "race": 1,
        "outfit": (131, 0, 95, 95, 95), "home": (32114, 32175, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Stand tall, %N! I am Grandmaster Valerius of the Espgard Citadel. I train Knights in combat \'spells\'."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "At ease, %N! Wait until I finish instructing this recruit."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Discipline and steel win every war."',
            '"bye" -> "For the glory of Espgard, %N!", Idle',
            '"farewell" -> *',
            '"spells" -> "I teach \'light\' (100 gp), \'find person\' (80 gp), \'magic rope\' (200 gp), \'light healing\' (170 gp), \'antidote\' (150 gp), \'levitate\' (500 gp), \'great light\' (500 gp), \'haste\' (600 gp), \'challenge\' (2000 gp), and \'berserk\' (2500 gp)."',
        ] + build_spell_rules([
            (["light", "healing"], 1, 170, "Light Healing"),
            (["great", "light"], 11, 500, "Great Light"),
            (["light"], 10, 100, "Light"),
            (["find", "person"], 20, 80, "Find Person"),
            (["magic", "rope"], 76, 200, "Magic Rope"),
            (["antidote"], 29, 150, "Antidote"),
            (["levitate"], 81, 500, "Levitate"),
            (["haste"], 6, 600, "Haste"),
            (["challenge"], 93, 2000, "Challenge"),
            (["berserk"], 80, 2500, "Berserk"),
        ]),
    },

    # 17. Ranger-Captain Elowen (Paladin Spell Trainer - Citadel)
    {
        "stem": "elowen", "name": "Captain Elowen", "sex": "female", "race": 1,
        "outfit": (137, 77, 101, 120, 115), "home": (32125, 32175, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Keen eyes, %N! I am Ranger-Captain Elowen. Ask about \'spells\' to learn the sacred arts of the Paladins."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Hold your bow steady, %N, I will be right with you."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Walk lightly through the woods."',
            '"bye" -> "May the wind guide your shafts, %N!", Idle',
            '"farewell" -> *',
            '"spells" -> "I teach \'light\', \'find person\', \'magic rope\', \'light healing\', \'antidote\', \'intense healing\', \'levitate\', \'conjure arrow\', \'food\', \'haste\', \'magic shield\', \'poisoned arrow\', \'conjure bolt\', \'ultimate healing\', \'explosive arrow\', \'invisible\', and \'power bolt\'."',
        ] + build_spell_rules([
            (["light", "healing"], 1, 170, "Light Healing"),
            (["intense", "healing"], 2, 350, "Intense Healing"),
            (["ultimate", "healing"], 3, 1000, "Ultimate Healing"),
            (["great", "light"], 11, 500, "Great Light"),
            (["light"], 10, 100, "Light"),
            (["find", "person"], 20, 80, "Find Person"),
            (["magic", "rope"], 76, 200, "Magic Rope"),
            (["antidote"], 29, 150, "Antidote"),
            (["levitate"], 81, 500, "Levitate"),
            (["conjure", "arrow"], 51, 450, "Conjure Arrow"),
            (["poisoned", "arrow"], 48, 700, "Poisoned Arrow"),
            (["explosive", "arrow"], 49, 1000, "Explosive Arrow"),
            (["conjure", "bolt"], 79, 750, "Conjure Bolt"),
            (["power", "bolt"], 95, 2000, "Power Bolt"),
            (["food"], 42, 300, "Food"),
            (["haste"], 6, 600, "Haste"),
            (["magic", "shield"], 44, 450, "Magic Shield"),
            (["invisible"], 45, 2000, "Invisible"),
        ]),
    },

    # 18. Magister Solarius (Sorcerer Spell Trainer - Academy of Lore)
    {
        "stem": "solarius", "name": "Magister Solarius", "sex": "male", "race": 1,
        "outfit": (130, 79, 94, 79, 95), "home": (32074, 32175, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Greetings, %N! Within this tower of the Academy, I instruct Sorcerers in elemental and destructive \'spells\'."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Do not interrupt an incantation, %N! Wait a moment."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Knowledge is the truest flame."',
            '"bye" -> "Channel the arcane wisely, %N.", Idle',
            '"farewell" -> *',
            '"spells" -> "I teach strike spells (\'force strike\', \'energy strike\', \'flame strike\'), beams and waves (\'fire wave\', \'energy beam\', \'great energy beam\', \'energy wave\', \'ultimate explosion\'), rune spells (\'heavy magic missile\', \'great fireball\', \'explosion\', \'sudden death\', \'magic wall\'), and utility spells (\'light\', \'light healing\', \'intense healing\', \'ultimate healing\', \'magic shield\', \'haste\', \'strong haste\', \'invisible\', \'summon creature\')."',
        ] + build_spell_rules([
            (["light", "healing"], 1, 170, "Light Healing"),
            (["intense", "healing"], 2, 350, "Intense Healing"),
            (["ultimate", "healing"], 3, 1000, "Ultimate Healing"),
            (["great", "light"], 11, 500, "Great Light"),
            (["ultimate", "light"], 75, 1600, "Ultimate Light"),
            (["light"], 10, 100, "Light"),
            (["find", "person"], 20, 80, "Find Person"),
            (["magic", "rope"], 76, 200, "Magic Rope"),
            (["antidote"], 29, 150, "Antidote"),
            (["levitate"], 81, 500, "Levitate"),
            (["force", "strike"], 87, 600, "Force Strike"),
            (["energy", "strike"], 88, 800, "Energy Strike"),
            (["flame", "strike"], 89, 800, "Flame Strike"),
            (["strong", "haste"], 39, 1300, "Strong Haste"),
            (["haste"], 6, 600, "Haste"),
            (["magic", "shield"], 44, 450, "Magic Shield"),
            (["light", "magic", "missile"], 7, 500, "Light Magic Missile"),
            (["heavy", "magic", "missile"], 8, 1500, "Heavy Magic Missile"),
            (["fire", "field"], 25, 500, "Fire Field"),
            (["fireball"], 15, 800, "Fireball"),
            (["great", "fireball"], 16, 1200, "Great Fireball"),
            (["fire", "wave"], 19, 850, "Fire Wave"),
            (["great", "energy", "beam"], 23, 1800, "Great Energy Beam"),
            (["energy", "beam"], 22, 1000, "Energy Beam"),
            (["energy", "wave"], 13, 2500, "Energy Wave"),
            (["explosion"], 18, 1800, "Explosion"),
            (["sudden", "death"], 21, 3000, "Sudden Death"),
            (["ultimate", "explosion"], 24, 8000, "Ultimate Explosion"),
            (["magic", "wall"], 86, 2100, "Magic Wall"),
            (["summon", "creature"], 9, 2000, "Summon Creature"),
            (["invisible"], 45, 2000, "Invisible"),
        ]),
    },

    # 19. Archdruid Thalindra (Druid Spell Trainer - Academy of Lore)
    {
        "stem": "thalindra", "name": "Archdruid Thalindra", "sex": "female", "race": 1,
        "outfit": (138, 0, 101, 120, 101), "home": (32083, 32175, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "May the roots of the world sustain you, %N! I teach Druids the sacred \'spells\' of healing, nature, and rune crafting."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Peace, %N. Wait while I finish communing with this initiate."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Listen to the whispers of the leaves."',
            '"bye" -> "Walk in harmony with nature, %N.", Idle',
            '"farewell" -> *',
            '"spells" -> "I teach healing spells (\'light healing\', \'intense healing\', \'ultimate healing\', \'heal friend\', \'mass healing\', \'antidote\'), rune spells (\'intense healing rune\', \'ultimate healing rune\', \'antidote rune\', \'great fireball\', \'heavy magic missile\', \'convince creature\', \'chameleon\', \'wild growth\', \'paralyze\'), strikes (\'force strike\', \'energy strike\', \'flame strike\'), and \'poison storm\'."',
        ] + build_spell_rules([
            (["intense", "healing", "rune"], 4, 600, "Intense Healing Rune"),
            (["ultimate", "healing", "rune"], 5, 1500, "Ultimate Healing Rune"),
            (["antidote", "rune"], 31, 600, "Antidote Rune"),
            (["light", "healing"], 1, 170, "Light Healing"),
            (["intense", "healing"], 2, 350, "Intense Healing"),
            (["ultimate", "healing"], 3, 1000, "Ultimate Healing"),
            (["heal", "friend"], 84, 800, "Heal Friend"),
            (["mass", "healing"], 82, 2200, "Mass Healing"),
            (["antidote"], 29, 150, "Antidote"),
            (["light"], 10, 100, "Light"),
            (["great", "light"], 11, 500, "Great Light"),
            (["find", "person"], 20, 80, "Find Person"),
            (["magic", "rope"], 76, 200, "Magic Rope"),
            (["levitate"], 81, 500, "Levitate"),
            (["food"], 42, 300, "Food"),
            (["force", "strike"], 87, 600, "Force Strike"),
            (["energy", "strike"], 88, 800, "Energy Strike"),
            (["flame", "strike"], 89, 800, "Flame Strike"),
            (["strong", "haste"], 39, 1300, "Strong Haste"),
            (["haste"], 6, 600, "Haste"),
            (["magic", "shield"], 44, 450, "Magic Shield"),
            (["poison", "field"], 26, 300, "Poison Field"),
            (["convince", "creature"], 12, 800, "Convince Creature"),
            (["summon", "creature"], 9, 2000, "Summon Creature"),
            (["great", "fireball"], 16, 1200, "Great Fireball"),
            (["heavy", "magic", "missile"], 8, 1500, "Heavy Magic Missile"),
            (["chameleon"], 14, 1300, "Chameleon"),
            (["wild", "growth"], 94, 2000, "Wild Growth"),
            (["invisible"], 45, 2000, "Invisible"),
            (["poison", "storm"], 56, 6000, "Poison Storm"),
            (["paralyze"], 54, 1900, "Paralyze"),
        ]),
    },

    # 20. Chronicler Cornelius (Academy of Lore 2nd Floor, Z=6)
    {
        "stem": "cornelius", "name": "Chronicler Cornelius", "sex": "male", "race": 1,
        "outfit": (133, 0, 114, 95, 115), "home": (32078, 32175, 6), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Ah, a scholar! Welcome to the Grand Archive of Espgard, %N. Ask me about \'dungeons\', \'bosses\', \'biomes\', or \'quests\'!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "One moment, %N, I am translating an ancient Khephren hieroglyph."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Read the books on our shelves - knowledge saves lives!"',
            '"bye" -> "May wisdom light your path, %N.", Idle',
            '"farewell" -> *',
            '"dungeons" -> "Directly beneath Espgard City lie fifteen interconnected layers across floors Z=8 to Z=12: the Rat Sewers, Bug Cisterns, Spider Cellars, Smuggler Undercroft, Forgotten Ossuary, Ghoul Catacombs, Vampire Crypt, Beholder Lab, Dwarven Mines, Cultist Sanctum, and the Abyssal Vault!"',
            '"bosses" -> "Six legendary overlords rule the realm: Festerfang the Rat King in the Deep Sewers, Dread Captain Vance on the Ghostship, Warlord Grokka in the Eastern Orc Fortress, Archprelate Malakor in the Deep Cultist Sanctum, Pharaoh Khephren in the Southern Pyramid, and Ignis the Eternal in the Western Molten Abyss!"',
            '"biomes" -> "Beyond our city walls lie sixty hunting grounds spanning over half a million square meters: Whispering Woods and Frostpeak to the north, Elven Glade, Green Mire, and Tiquanda Jungle to the east, Minotaur Labyrinth and Sunscorch Desert to the south, and Dwarven Mines, Ghostlands, and Dragon Crags to the west."',
            '"quests" -> "Every major dungeon vault guards a treasure chest with unique ChestQuestNumber rewards - from starter steel helmets and spike swords to fire swords, knight armor, boots of haste, and magic plate armor!"',
        ],
    },

    # 21. Watchman Roland (North Gate Guard)
    {
        "stem": "roland", "name": "Watchman Roland", "sex": "male", "race": 1,
        "outfit": (131, 95, 76, 76, 95), "home": (32097, 32165, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Halt and well met, %N! I guard the North Gate of Espgard. Beyond lies the \'north\' wilderness - Whispering Woods, Goblin Hills, Frostpeak Glacier, and Mount Sternum."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Stand by, citizen!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Keep your eyes peeled for goblins and cyclopes!"',
            '"bye" -> "Stay safe in the northern wilds, %N!", Idle',
            '"farewell" -> *',
            '"north" -> "Just outside this gate you\'ll find deer, rabbits, and wolves. Follow the road north-west to Goblin Hills, north-east to Mount Sternum\'s cyclopes, or far north across the ice bridge to Frostpeak Glacier!"',
            '"heal", HP<40 -> "You look badly battered, soldier! Drink from my canteen!", HP=40, EffectOpp(13)',
            '"heal" -> "Head south along the main avenue to Priestess Seraphina in the Sanctuary if you need full healing."',
        ],
    },

    # 22. Shieldmaiden Freya (East Gate Guard)
    {
        "stem": "freya", "name": "Shieldmaiden Freya", "sex": "female", "race": 1,
        "outfit": (139, 78, 95, 76, 95), "home": (32140, 32206, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Hail, %N! I stand watch at the East Gate and Harbor Road. Ask about the \'east\' if you\'re heading into the Elven Glade, Green Mire Swamp, Orc Fortress, or Tiquanda Jungle."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Eyes on the road, citizen!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Beware the orc war drums in the east!"',
            '"bye" -> "Glory in battle, %N!", Idle',
            '"farewell" -> *',
            '"east" -> "South-east of this gate is Espgard Harbor where Captain Thorne\'s ship docks. Further east lie the Silverleaf Elven Glade, the venomous Green Mire Swamp, Warlord Grokka\'s Orc Fortress, and the deep Tiquanda Jungle."',
            '"heal", HP<40 -> "By the Valkyries, you\'re bleeding! Let me bind that wound!", HP=40, EffectOpp(13)',
            '"heal" -> "Seek Priestess Seraphina in the central Sanctuary for full healing."',
        ],
    },

    # 23. Sentinel Darius (South Gate Guard)
    {
        "stem": "darius", "name": "Sentinel Darius", "sex": "male", "race": 1,
        "outfit": (131, 115, 76, 76, 95), "home": (32097, 32245, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Greetings, %N! This is the South Gate of Espgard. Ask about the \'south\' before venturing into the Minotaur Outpost, Sunscorch Desert, or Corsair Cove!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Hold a moment, %N!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Don\'t get lost in the desert dunes!"',
            '"bye" -> "May your shield hold firm, %N!", Idle',
            '"farewell" -> *',
            '"south" -> "Follow the southern road across the river to reach the Minotaur Labyrinth. Beyond the canyon lies the vast Sunscorch Desert, the Scarab Caves, Pharaoh Khephren\'s Pyramid, and Corsair Cove on the southern coast."',
            '"heal", HP<40 -> "Here, let me patch up your wounds!", HP=40, EffectOpp(13)',
            '"heal" -> "Visit the Grand Sanctuary north of the square if you need a blessing."',
        ],
    },

    # 24. Warden Gideon (West Gate Guard)
    {
        "stem": "gideon", "name": "Warden Gideon", "sex": "male", "race": 1,
        "outfit": (131, 57, 76, 76, 95), "home": (32054, 32206, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Well met, %N! I guard the West Gate. Beyond our western farmlands lie the Dwarven Mines, the Cursed Ghostlands, Black Knight Keep, and the Brimstone Dragon Crags!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "One moment, traveler!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Mind the dragons in the western crags!"',
            '"bye" -> "Safe journey westward, %N!", Idle',
            '"farewell" -> *',
            '"west" -> "Just outside this gate are peaceful sheep pastures and Mira\'s windmill. Further west across the stone bridge lie Outpost Master Borin\'s camp, the Kazordoon Dwarven Mines, the Ghostlands, and the fiery Dragon Crags."',
            '"heal", HP<40 -> "Hang in there, %N! I\'ll staunch the bleeding!", HP=40, EffectOpp(13)',
            '"heal" -> "You look fit enough to reach the Sanctuary in the city center."',
        ],
    },

    # 25. Captain Thorne (Royal Ship Captain - Espgard Harbor)
    {
        "stem": "blackwake", "name": "Captain Thorne", "sex": "male", "race": 1,
        "outfit": (134, 0, 86, 0, 115), "home": (32148, 32222, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Ahoy, %N! Welcome aboard \'The Star of Espgard\'! Ask for a \'passage\' to sail to \'frostpeak\', \'oasis\', \'jungle\', or \'dragon crag\' for 50 gold!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Avast, %N! Wait till I chart this course!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Fair winds and following seas!"',
            '"bye" -> "Smooth sailing, %N!", Idle',
            '"farewell" -> *',
            '"passage" -> "Where shall we set sail for 50 gold coins: \'frostpeak\' (north), \'oasis\' (south desert), \'jungle\' (east Tiquanda), or \'dragon crag\' (west frontier)?"',
            '"sail" -> *',
            '"frostpeak" -> Price=50, "Shall we weigh anchor for Frostpeak Port in the icy north for 50 gold?", Topic=1',
            '"oasis" -> Price=50, "Shall we sail south to the Sunscorch Oasis Dock for 50 gold?", Topic=2',
            '"jungle" -> Price=50, "Shall we sail east to the Tiquanda Jungle Pier for 50 gold?", Topic=3',
            '"dragon", "crag" -> Price=50, "Shall we sail west to the Dragon Crag Frontier Landing for 50 gold?", Topic=4',
            'Topic=1, "yes", CountMoney>=Price -> "All hands on deck! Bound for Frostpeak!", DeleteMoney, Teleport(32096,32010,7), EffectOpp(11), Idle',
            'Topic=2, "yes", CountMoney>=Price -> "Anchors aweigh! Bound for the Southern Oasis!", DeleteMoney, Teleport(32135,32347,7), EffectOpp(11), Idle',
            'Topic=3, "yes", CountMoney>=Price -> "Trim the sails! Bound for Tiquanda!", DeleteMoney, Teleport(32250,32260,7), EffectOpp(11), Idle',
            'Topic=4, "yes", CountMoney>=Price -> "Full canvas! Bound for the Western Frontier!", DeleteMoney, Teleport(31960,32197,7), EffectOpp(11), Idle',
            'Topic>=1, "yes" -> "Ye don\'t have the 50 gold coins for passage, matey!"',
            'Topic>=1 -> "Suit yerself, landlubber!"',
        ],
    },

    # 26. Ferryman Finnick (Southern River Ferry & Novice Sanctuary Boat)
    {
        "stem": "finnick", "name": "Ferryman Finnick", "sex": "male", "race": 1,
        "outfit": (128, 115, 86, 115, 95), "home": (32068, 32234, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Good tide, %N! My river skiff can ferry you for free to \'rookhaven\' (the Novice Island Sanctuary), \'corsair cove\', or back to \'espgard\'!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Hold tight to the gunwale, %N!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Mind the river currents!"',
            '"bye" -> "Keep your boots dry, %N!", Idle',
            '"farewell" -> *',
            '"rookhaven" -> "Hop aboard! Rowing to Rookhaven Novice Island!", Teleport(32020,32240,7), EffectOpp(11), Idle',
            '"corsair", "cove" -> "Hold fast! Rowing south to Corsair Cove!", Teleport(32060,32355,7), EffectOpp(11), Idle',
            '"espgard" -> "Back to the heart of Espgard City you go!", Teleport(32097,32219,7), EffectOpp(11), Idle',
        ],
    },

    # 27. Outpost Master Borin (Western Frontier Outpost Trader)
    {
        "stem": "borin", "name": "Outpost Master Borin", "sex": "male", "race": 1,
        "outfit": (131, 95, 57, 57, 115), "home": (31960, 32195, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Hail from the Western Frontier, %N! I buy heavy dungeon loot, sell field supplies (\'trade\'), or can send you back to \'espgard\' by supply wagon or down to \'deepforge\' in the ore lift!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Wait a moment, %N, weighing a stack of dwarven shields!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Watch out for dwarf guards below and dragons above!"',
            '"bye" -> "Fight hard, %N!", Idle',
            '"farewell" -> *',
            '"espgard" -> "Climb onto the supply wagon! Back to Espgard City!", Teleport(32097,32219,7), EffectOpp(11), Idle',
            '"deepforge" -> "Into the old ore lift with you! Next stop: Deepforge, four floors down!", Teleport(0,0,11), EffectOpp(11), Idle',
            '"trade" -> "I sell ham (8 gp), rope (50 gp), torch (2 gp), heavy magic missile rune (85 gp), and ultimate healing rune (175 gp). I buy halberd (400 gp), double axe (260 gp), battle axe (80 gp), plate armor (400 gp), brass armor (150 gp), steel helmet (293 gp), dwarven shield (100 gp), and battle shield (95 gp)."',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["ham"], 3582, 8, "a ham"),
                (["rope"], 3003, 50, "a rope"),
                (["torch"], 2920, 2, "a torch"),
                (["heavy", "magic", "missile"], 3198, 85, "a heavy magic missile rune"),
                (["ultimate", "healing", "rune"], 3160, 175, "an ultimate healing rune"),
                (["uh"], 3160, 175, "an ultimate healing rune"),
            ],
            sell_items=[
                (["halberd"], 3269, 400, "a halberd"),
                (["double", "axe"], 3275, 260, "a double axe"),
                (["battle", "axe"], 3266, 80, "a battle axe"),
                (["plate", "armor"], 3357, 400, "a plate armor"),
                (["brass", "armor"], 3359, 150, "a brass armor"),
                (["steel", "helmet"], 3351, 293, "a steel helmet"),
                (["dwarven", "shield"], 3425, 100, "a dwarven shield"),
                (["battle", "shield"], 3413, 95, "a battle shield"),
            ],
        ),
    },

    # 28. Nomad Trader Zahra (Southern Desert & Jungle Oasis Outpost)
    {
        "stem": "zahra", "name": "Nomad Zahra", "sex": "female", "race": 1,
        "outfit": (138, 78, 94, 78, 115), "home": (32135, 32345, 7), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Salaam, %N! Rest in the shade of the Southern Oasis. Ask for \'trade\' to sell desert treasures or buy supplies, or say \'espgard\' to ride my caravan home!"',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Patience under the desert sun, %N."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "May the oasis waters refresh your spirit."',
            '"bye" -> "Walk softly upon the dunes, %N.", Idle',
            '"farewell" -> *',
            '"espgard" -> "Mount the caravan camel! Returning to Espgard City!", Teleport(32097,32219,7), EffectOpp(11), Idle',
            '"trade" -> "I sell ham (8 gp), salmon (10 gp), antidote rune (65 gp), great fireball rune (180 gp), and ultimate healing rune (175 gp). I buy scarab coin (100 gp), small emerald (250 gp), small amethyst (200 gp), black pearl (280 gp), two handed sword (450 gp), and plate armor (400 gp)."',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["ham"], 3582, 8, "a ham"),
                (["salmon"], 3579, 10, "a piece of salmon"),
                (["antidote"], 3153, 65, "an antidote rune"),
                (["great", "fireball"], 3191, 180, "a great fireball rune"),
                (["ultimate", "healing"], 3160, 175, "an ultimate healing rune"),
                (["uh"], 3160, 175, "an ultimate healing rune"),
            ],
            sell_items=[
                (["scarab", "coin"], 3042, 100, "a scarab coin"),
                (["small", "emerald"], 3032, 250, "a small emerald"),
                (["small", "amethyst"], 3033, 200, "a small amethyst"),
                (["black", "pearl"], 3027, 280, "a black pearl"),
                (["two", "handed", "sword"], 3265, 450, "a two handed sword"),
                (["plate", "armor"], 3357, 400, "a plate armor"),
            ],
        ),
    },

    # 29-31. Deepforge, the dwarven city four floors under the western wilds
    {
        "stem": "durin", "name": "Forgemaster Durin", "sex": "male", "race": 1,
        "outfit": (70, 0, 0, 0, 0), "home": (31963, 32167, 11), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Welcome to the forges of Deepforge, %N! Hammers, axes and shields, forged in the heat of the deep. Ask me to \'trade\'."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "The steel is hot, %N. Wait your turn!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Mind the lava on your way out."',
            '"bye" -> "May your blade never dull, %N.", Idle',
            '"farewell" -> *',
            '"deepforge" -> "The last free city of the dwarves in these lands. The lava channel keeps the forges hot."',
            '"abyss" -> "Under the city the rock burns. Something old and angry lives down there. Do not go without friends."',
            '"trade" -> "I sell battle hammer (350 gp), double axe (1300 gp), dwarven shield (500 gp), steel helmet (580 gp) and brass legs (195 gp). I buy battle hammer (120 gp), knight axe (500 gp), fire axe (8000 gp), crown armor (12000 gp) and plate shield (45 gp)."',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["battle", "hammer"], 3305, 350, "a battle hammer"),
                (["double", "axe"], 3275, 1300, "a double axe"),
                (["dwarven", "shield"], 3425, 500, "a dwarven shield"),
                (["steel", "helmet"], 3351, 580, "a steel helmet"),
                (["brass", "legs"], 3372, 195, "a pair of brass legs"),
            ],
            sell_items=[
                (["battle", "hammer"], 3305, 120, "a battle hammer"),
                (["knight", "axe"], 3318, 500, "a knight axe"),
                (["fire", "axe"], 3320, 8000, "a fire axe"),
                (["crown", "armor"], 3381, 12000, "a crown armor"),
                (["plate", "shield"], 3410, 45, "a plate shield"),
            ],
        ),
    },
    {
        "stem": "helga", "name": "Helga Stonebrew", "sex": "female", "race": 1,
        "outfit": (69, 0, 0, 0, 0), "home": (31976, 32168, 11), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Ho there, %N! Rope, picks, torches and a bite to eat - everything for the deep roads. Just say \'trade\'."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "One customer at a time, %N!"',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Come back when your pack is empty!"',
            '"bye" -> "Keep your torch lit, %N.", Idle',
            '"farewell" -> *',
            '"roads" -> "The deep roads run from here to the dragon pits, the orc warrens and the old mines. Stone golems patrol them."',
            '"trade" -> "I sell rope (50 gp), pick (50 gp), shovel (50 gp), torch (2 gp), ham (8 gp), brown mushroom (10 gp), ultimate healing rune (175 gp) and great fireball rune (180 gp)."',
            '"offer" -> *',
        ] + build_trade_rules(
            buy_items=[
                (["rope"], 3003, 50, "a rope"),
                (["pick"], 3456, 50, "a pick"),
                (["shovel"], 3457, 50, "a shovel"),
                (["torch"], 2920, 2, "a torch"),
                (["ham"], 3582, 8, "a ham"),
                (["mushroom"], 3725, 10, "a brown mushroom"),
                (["ultimate", "healing"], 3160, 175, "an ultimate healing rune"),
                (["uh"], 3160, 175, "an ultimate healing rune"),
                (["great", "fireball"], 3191, 180, "a great fireball rune"),
            ],
        ),
    },
    {
        "stem": "magnus", "name": "Warden Magnus", "sex": "male", "race": 1,
        "outfit": (70, 0, 0, 0, 0), "home": (31966, 32186, 11), "radius": 1,
        "rules": [
            'ADDRESS, "hello$", ! -> "Halt, %N. You stand in Deepforge. Ask me about the \'city\', the \'abyss\', or say \'espgard\' to take the ore lift up."',
            'ADDRESS, "hi$", ! -> *',
            'ADDRESS, ! -> Idle',
            'BUSY, "hello$", ! -> "Wait, %N. I am speaking."',
            'BUSY, "hi$", ! -> *',
            'BUSY, ! -> NOP',
            'VANISH -> "Stay out of trouble."',
            '"bye" -> "Stone keep you, %N.", Idle',
            '"farewell" -> *',
            '"city" -> "Deepforge has its forge, Helga\'s stores, a shrine and two halls for rent. The Great Stair leads up to a gatehouse in the western wilds."',
            '"abyss" -> "Behind the city a shaft drops to the Abyss - three floors of fire and demons, and Azgoroth below them all. Bring a rope to come back."',
            '"espgard" -> "Up the ore lift you go! Back to Espgard City!", Teleport(32097,32219,7), EffectOpp(11), Idle',
        ],
    },
]


# Teleport targets of the first Espgard, by the place they stood for; the
# world generator's layout.json says where those places are now.
OLD_TELEPORT_PLACES = {
    "32119,32180,7": "citadel", "32097,32211,8": "sewers", "32097,32145,7": "forest",
    "32097,32285,7": "desert", "32096,32010,7": "frostpeak", "32135,32347,7": "oasis",
    "32250,32260,7": "jungle", "31960,32197,7": "dragon crag", "32020,32240,7": "rookhaven",
    "32060,32355,7": "cove", "32097,32219,7": "espgard", "0,0,11": "deepforge",
}


def apply_layout(npcs):
    """Move NPC homes and travel targets to the generated world."""
    layout_path = ESPGARD_NPC.parent / "layout.json"
    if not layout_path.exists():
        return npcs
    import json
    import re
    layout = json.loads(layout_path.read_text(encoding="utf-8"))
    homes, places = layout.get("npcs", {}), layout.get("places", {})

    def retarget(match):
        place = OLD_TELEPORT_PLACES.get(match.group(1))
        if place and place in places:
            x, y, z = places[place]
            return "Teleport(%d,%d,%d)" % (x, y, z)
        return match.group(0)

    moved = []
    for npc in npcs:
        npc = dict(npc)
        if npc["stem"] in homes:
            npc["home"] = tuple(homes[npc["stem"]])
        npc["rules"] = [re.sub(r"Teleport\((\d+,\d+,\d+)\)", retarget, r) for r in npc["rules"]]
        moved.append(npc)
    return moved


def main():
    ESPGARD_NPC.mkdir(parents=True, exist_ok=True)
    for old in ESPGARD_NPC.glob("*.npc"):
        old.unlink()

    (ESPGARD_NPC / "gen-bank.ndb").write_text(GEN_BANK_NDB, encoding="ascii")

    seen_stems = set()
    seen_homes = set()
    for npc in apply_layout(NPCS):
        assert npc["stem"] not in seen_stems, f"Duplicate NPC stem: {npc['stem']}"
        assert npc["home"] not in seen_homes, f"Duplicate NPC home: {npc['home']}"
        seen_stems.add(npc["stem"])
        seen_homes.add(npc["home"])
        out_path = ESPGARD_NPC / f"{npc['stem']}.npc"
        out_path.write_text(render_npc(npc), encoding="ascii")

    print(f"Generated gen-bank.ndb and {len(NPCS)} fresh .npc files in {ESPGARD_NPC}")


if __name__ == "__main__":
    main()
