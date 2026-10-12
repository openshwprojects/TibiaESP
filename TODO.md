# TibiaESP - Project TODO & Roadmap

## 1. NPC Buy / Sell Trade System (Source Data Driven)
Implement native support for the original CipSoft `.npc` transaction grammar across Rookgaard merchants (`aldee.npc`, `dixi.npc`, `obi.npc`, `tom.npc`, `norma.npc`, `al_dee.npc`, etc.):

- [x] **Dialogue State & Variables**:
  - Track conversation state per NPC and player session (`topic`, `trade_type`, `trade_amount`, `trade_price`).
  - Support setting variables on matched pattern lines:
    - `Type=<item_id>`
    - `Amount=<count>` (supports expressions like `Amount=%1*6` from `%1,"worms"`)
    - `Price=<cost>` (supports expressions like `Price=10*%1`, `Price=Amount*10`)
    - `Topic=<n>`
  - Support string formatting expansions in replies:
    - `%P` -> current `Price`
    - `%A` -> current `Amount`
    - `%N` -> player name
    - `%T` -> world time

- [x] **Transaction Conditions**:
  - `CountMoney >= Price`: Calculate total gold in inventory (gold coins `3031`, platinum coins `3035`, crystal coins `3043`).
  - `Count(Type) >= Amount`: Count items matching `Type` in player equipment and nested containers.
  - Condition comparisons with expressions (e.g. `Amount>1`, `Count(NUM)>=NUM`, `%1`, `NUM<%1`, `%1>NUM`, `Topic=NUM`).

- [x] **Transaction Actions**:
  - `DeleteMoney`: Deduct `Price` gold from player coins across equipment/containers, handling coin conversions and change (platinum/gold).
  - `CreateMoney`: Add `Price` gold to inventory (or ground if full), automatically bundling into crystal, platinum, and gold coins.
  - `Create(Type)` / `Create(NUM)`: Add `Amount` of item to player's backpack/equipment, falling back to ground if full.
  - `Delete(Type)` / `Delete(NUM)`: Remove `Amount` of item from player's inventory/containers.
  - `Topic=0` / `Idle`: Reset conversation state when trade completes, player cancels, or player leaves range / times out.

---

## 2. Spells & Magic System Expansion

- [ ] **Instant Spells**:
  - Healing:
    - `exura vita` (Ultimate Healing, 160 mana)
    - `exana pox` (Antidote, 30 mana - clears poison condition)
  - Combat / Offensive:
    - `exori` (Berserk, 4 * level mana - knight physical radius)
    - `exevo flam hur` (Fire Wave)
    - `exevo vis lux` (Energy Beam)
    - `exevo gran vis lux` (Great Energy Beam)
    - `exevo mort hur` (Energy Wave)
    - `exevo gran mas vis` (Ultimate Explosion)
  - Support / Utility:
    - `utamo vita` (Magic Shield - damage drains mana before health)
    - `utana vid` (Invisibility)
    - `utevo res` (Summon Creature)
    - `exiva` (Find Person - compass direction & floor delta)
    - `adito grav` (Destroy Field)

- [ ] **Rune Conjuration**:
  - Blank Rune check (`ITEM_BLANK_RUNE` = 3147 in either hand).
  - Consume blank rune, deduct mana, and transform into charged rune:
    - `adori` -> Light Magic Missile (10 charges)
    - `adori gran` -> Heavy Magic Missile (5 charges)
    - `adori flam` -> Fireball (5 charges)
    - `adori gran flam` -> Great Fireball (4 charges)
    - `adori vita vis` -> Sudden Death (1-2 charges)
    - `adevo mas flam` -> Firebomb (2 charges)
    - `adevo mas hur` -> Explosion (3 charges)
    - `adevo grav pox/flam/vis` -> Poison/Fire/Energy Field runes
    - `adana pox` -> Antidote Rune
    - `adana mort` -> Intense Healing Rune
    - `adana vita` -> Ultimate Healing Rune
    - `adito grav` -> Destroy Field Rune

- [ ] **Rune Targeting (`use_with` Opcode 0x83)**:
  - Crosshair targeting for runes on players, monsters, and ground tiles.
  - Line-of-sight and reach validation.
  - Area-of-effect splash damage for GFB, Firebomb, and Explosion.
  - Magic field spawning on tiles (`TILE_THING_FLOOR` overlays).

---

## 3. World & Mechanics Enhancements

- [ ] **Fluid Containers & Potions**:
  - Water, beer, wine, slime, and blood mechanics.
  - Pouring fluids onto ground (creating fluid stains) and drinking from casks/wells.
- [ ] **Depot & Mail System**:
  - Town-specific depot lockers (Thais, Carlin, Venore, etc.).
  - Parcels and letter delivery via mailboxes.
- [ ] **Rookgaard Quests & Doors**:
  - Level doors (e.g. Minotaur Hell / Katana quest level doors).
  - Key doors (Key 4601, Key 4603, etc.).
  - Quest chest rewards (`Action=Create(...)` or static chest storage).

---

## 4. ESP32-S3 Hardware Porting

- [x] **Rookgaard-Only Dataset Preparation Tooling**:
  - [`tools/prepare_rookgaard_dataset.py`](file:///w:/GIT/TibiaESP/tools/prepare_rookgaard_dataset.py) and [`.bat`](file:///w:/GIT/TibiaESP/tools/prepare_rookgaard_dataset.bat): Filters full 344.3 MB RealOTS dataset down to **7.39 MB base** (13.69 MB with live snapshot map sectors):
    - 352 map sectors (`origmap/`)
    - 352 snapshot sectors (`map/`)
    - 22 Rookgaard monster species (`mon/`)
    - 19 Rookgaard NPCs (`npc/`)
    - 434 monster spawn homes (`dat/monster.db`, reduced from 560 KB to 26 KB)
    - Master item catalog (`dat/objects.srv`), `map.dat`, `moveuse.dat`
  - Perfectly sized to fit on an ESP32-S3 16MB SPI Flash LittleFS partition or micro-SD card.
- [ ] ESP-IDF component structure (`idf.py build`).
- [ ] PSRAM placement annotations (`EXT_RAM_BSS_ATTR`) for large tables.
- [ ] SD Card / LittleFS driver for original sector maps.
- [ ] FreeRTOS task and lwIP socket integration.
