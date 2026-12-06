# TibiaESP

A Tibia 7.7 game server (OTS) written in plain, old-style C++ (C++98, no
STL, no exceptions; every large table is a fixed-size pool allocated once at
start-up). The same sources build a PC server and a firmware for an ESP32-S3
with 16 MB flash and 8 MB PSRAM, which runs the original Rookgaard map for up
to 36 players while drawing about 0.6 W from a 5 V supply. A stock Tibia
7.70 - 7.72 client logs in; only the server address in its executable has to
be changed.

Write-up with measurements and a video (Polish):
https://www.elektroda.pl/rtvforum/topic4189098.html

The original CipSoft data files (map, monsters, NPCs, item catalogue) are not
part of this repository; see "Build and run" for extracting them locally, or
build the generated Espgard world instead.

```
server/                 login + game server in one process
  config.h              ports, world, player defaults, MOTD
  accounts.*            fixed local account/character records
  spells.*              starter spell definitions and word matching
  fluids.*              logical fluid type -> 7.7 wire-colour mapping
  combat_model.*        deterministic classic combat + skill/XP curves
  monster_catalog.*     lazy .mon definitions + fixed Rook spawn-home index
  npc_catalog.*         fixed Rook index + on-demand original dialogue
  main.cpp              PC entry point: select() loop over listeners, players, web dashboard
  login_protocol.*      login handshake: MOTD + character list
  game_session.*        game world: login, map, walking, turning, talking
  world_map.*           cached original .sec map + objects.srv metadata
  frame.*               XTEA packet framing shared by both protocols
  netmsg.*              little-endian message reader/writer
  net.*                 tiny BSD-socket wrapper (Winsock / POSIX / lwIP)
  rsa.* rsa_keys.h      RSA-1024 decryption of the login block
  bignum.*              1024-bit integer with Montgomery mod-exp
  xtea.*                XTEA block cipher
  inventory.*           equipment and world-owned container pool
  player_store.*        character save files
  houses.*              houses, doors, rent
  http_server.*         web dashboard and JSON API
  save_queue.*          crash-safe file writes (background task on the ESP32)
  perf.*                section profiler behind /api/perf and the serial "perf"
  rookgaard_ai.*        persistent AI players and their director (ENABLE_AI)
  rookgaard_ai_stubs.inc  ENABLE_AI 0 replacement (ESP32 build)
  static_tile_cache.inc cached walk/hazard flags of static map tiles
  Makefile, build.bat   build with g++
tools/
  patch_client_ip.py    point a Tibia.exe at another login server address
  test_patch_client_ip.py  login-host matcher regression tests
  patch_client_mc.py    enable/verify multi-client with a guarded one-byte patch
  test_login.py         fake client: logs in, prints the character list
  test_game.py          fake client: enters the world, walks, talks, logs out
  test_multiplayer.py   four concurrent protocol clients + shared-world tests
  test_inventory_catalog.py objects.srv equipment, weight and container tests
  test_monster_catalog.py all original monster definitions + lazy-cache tests
  test_natural_spawns.py live source-driven Rookgaard monster-home regression
  test_npc_catalog.py   Rook NPC headers and source-dialogue evaluator tests
  test_npc_world.py     live NPC appearance and two-turn speech regression
  test_corpse_decay.py  deterministic object/corpse decay regression tests
  test_map_interactions.py original-map text, lamps, berries and floor changes
  test_combat_model.py  deterministic formula/progression regression tests
  test_slow_clients.py  fragmented-frame/nonblocking world-loop regression
  test_patch_client_mc.py  isolated MC patcher regression tests
  extract_origmap.ps1   extracts only the map files needed by this server
  gen_rsa_keys.py       regenerates server/rsa_keys.h from the primes
  run_tests.py          every suite against a fresh server and fresh state
  load_test.py          bot load test with the server's section profile
  profile_player_bots.py  isolated socketless player-AI profiler
  esp32_serial.py       ESP32 serial console (status, perf, load bots)
  map_viewer.py         Tibia.dat/.spr map renderer, minimap and web viewer
  espgard/              the Espgard world: learners, generator, validator,
                        site renderer (see "Espgard" below)
esp32/                  PlatformIO firmware for the ESP32-S3
Tibia 7.7/              your Tibia 7.70 client (not included, git-ignored)
```

## Build and run (Windows, MSYS2/MinGW g++)

First extract the local map data. The destination is ignored by Git, so the
roughly 180 MB of proprietary data never enters the repository:

```powershell
powershell -ExecutionPolicy Bypass -File tools\extract_origmap.ps1
```

Pass the path of `tibia-game.tarball.tar.gz` (the leaked 7.7 server files,
not included here) with `-Archive <path>`. The script creates
`data\realots-map\origmap`, `data\realots-map\mon`, the 19 Rookgaard
`.npc` scripts in `data\realots-map\npc`,
`data\realots-map\dat\map.dat`, `data\realots-map\dat\monster.db`,
`data\realots-map\dat\objects.srv`, and `data\realots-map\dat\moveuse.dat`.
Both archive and destination can be passed
as script arguments. The map, object metadata, and `mon` race definitions are
loaded today. Monster headers are indexed once; each complete definition is
parsed on its first lookup and then retained in a fixed-memory cache.
NPC identity, outfit and home metadata are indexed once; their dialogue stays
on disk and is scanned through a bounded buffer only when a nearby player
speaks.
The 434 Rookgaard records in `monster.db` are indexed into a compact fixed
array. Nearby homes are activated on demand, while their complete `.mon`
definition is still parsed only on first use and then kept in memory.

```bat
cd server
build.bat
tibiaesp.exe --selftest
tibiaesp.exe
```

From the repository root, `run_tibia_server.bat` starts the original Tibia
world and `run_espgard_server.bat` starts Espgard. Both launchers install a
staged `server/tibiaesp-next.exe` on the next start; close the existing server
first so Windows can replace its executable.

On Linux/macOS use `make` and `make test` instead. The server listens on
7171 (login) and 7172 (game) on every interface and logs what happens:

```
[127.0.0.1] login request: version 772, os 2, account 1234
[127.0.0.1] -> accepted, sending character list (Test @ TibiaESP, game server 127.0.0.1:7172)
[127.0.0.1] game login: version 772, os 2, account 1234, character "Test"
Original map loaded from ../data/realots-map
[127.0.0.1] -> Test enters the world at 32097,32219,7
```

Four local test accounts are defined in `accounts.cpp`; each password matches
its account number:

| account / password | character |
|--------------------|-----------|
| 1234 / 1234        | Test      |
| 1235 / 1235        | Test2     |
| 1236 / 1236        | Test3     |
| 1237 / 1237        | Test4     |

More accounts are made on the web dashboard (`http://<server>:8080/`, port 80
on the ESP32) or with `POST /api/register`. Character names follow the Tibia
rules (letters and spaces, every word capitalised, no GM/CM/God/Tutor-style
prefixes, no NPC or monster names) and each account holds one character.
Passwords are stored as salted SHA-256 (`$5$salt$hash`) in `accounts.dat`, which
is rewritten atomically; old plain-text entries are upgraded on load, and
registering an existing account never resets its password. A wrong password
gets the client's "Accountnumber or password is not correct." dialog. Five
failures disable an account for five minutes, fifteen from one address block
that address for thirty minutes, both with the original CipSoft messages, and
when the world is full the client is put on the waiting list.

Mutable state (`accounts.dat`, `players/`, `owners.dat`) lives next to the map
unless `TIBIAESP_STATE_ROOT` points elsewhere; the test runner gives every
suite its own fresh directory this way. `TIBIAESP_TRACE=1` (or `0`) switches
the per-action log lines on or off.

## Playing

1. Start `tibiaesp.exe`.
2. Run `Tibia 7.7/Tibia.exe`, log in with `1234` / `1234`, pick `Test`.
3. You start at the original `NewbieStart` in Rookgaard. The server streams
   the visible floors and map objects from the original 32x32 `.sec` sectors;
   walking respects basic `Unpass` collision. Turning, looking and talking
   work. Sample equipment fills all ten inventory
   slots; double-click the backpack to open it and its nested bag. Items can
   be dragged between equipment slots and open containers, including splitting
   and merging stacks. Body slots enforce their 7.7 item types, while both
   hands and the arrow slot retain the classic permissive behavior and accept
   any carried item. Slot compatibility, attack, defense, armor, range,
   container capacity and item weight come from the original `objects.srv`
   catalogue. Base combat values come from `mon/human.mon`. Vocations have
   470 oz capacity at level 8, then gain 25 oz per level for knights, 20 for
   paladins, and 10 for mages; promotions retain that growth. Characters with
   no vocation use the loaded race's capacity progression. Floor pickup
   enforces remaining capacity using the complete weight of nested containers.
   Carried items can also be dropped on an adjacent floor
   tile and picked up again; this small mutable floor overlay lasts for the
   current server run. Ordinary items, stacks, food and fluids on it are
   shared, so a nearby player can pick up an item another player dropped.
   Bags and backpacks retain their complete nested contents on the floor,
   while dragged between adjacent floor tiles, and when transferred to another
   player. Nearby players can open the same floor container, see live content
   changes, and navigate its nested bags; those windows close automatically on
   pickup or when the player walks out of range. Double-click the meat, apple
   or bread to eat it; food is removed
   from its stack, adds up to 20 minutes of regeneration time, and produces
   its traditional `Munch.`, `Yum.` or `Crunch.` speech. The backpack also
   contains a mana-fluid vial; it appears as fluid colour 7 on the wire,
   restores 50 mana, and remains as an empty vial (subtype 0). The nested bag
   also contains a torch and a magic light wand. Double-click either to follow
   its original `ChangeTarget` stage, then equip the lit item in a hand or the
   permissive arrow slot. Creature brightness/colour and each burn-out stage
   come from `objects.srv`; carried deadlines survive moves between equipment,
   containers and the floor. The strongest equipped source is combined with
   (rather than overwritten by) an active light spell.

   Several players can be online together. Nearby players see each other
   appear, move, turn and leave, and receive local say/whisper/yell speech.
   Starter mana is 100. For now every character can cast, without vocation or
   level requirements: `utevo lux` (20 mana), `utevo gran lux` (60), `exura`
   (25), `exura gran` (40), and `exori vis` (20). Successful casts have a
   one-second exhaustion; light decays over its 7.7 duration. `!hurt N` remains
   a test helper for exercising healing and health broadcasts.

   `/play <level> <vocation>` prepares a new hunting setup, for example
   `/play 25 ek` or `/play 60 elder druid`. Levels are 8–500; vocations accept
   `k`, `ek`, `p`, `rp`, `s`, `ms`, `d`, `ed`, full names, or IDs 1–8.
   This **replaces your carried equipment and backpack contents** with randomized,
   level-appropriate gear, charged runes, mana fluids, food, tools, and equipped
   and spare rings. Supply backpacks fill about 95% of calculated capacity,
   including equipment and backpack weight. Knights mainly receive IH below
   level 25 and UH from level 25; mages mainly receive offensive runes and
   mana fluids; paladins receive matching ammunition, healing, and mana.
   Everyone also gets supporting runes. Knights and mages carry an activated
   magic light wand in the arrow slot; paladins keep ammunition there and
   carry their wand in the tools backpack. It sets vocation-specific health and mana,
   trains the relevant combat skills, restores your condition, and teleports you
   near a suitable natural monster spawn on the loaded map. The destination is
   checked for a walkable route to the hunt. Repeating the command rerolls the
   setup. Invalid arguments or unavailable gear/hunts leave the character alone.

   Player-like AI actors use `/spawnbot <vocation> <level> [name]`, for example
   `/spawnbot ek 32 MyBot` or `/spawnbot ed 30`. They receive vocation- and
   level-appropriate equipment, supplies, skills, health, and mana, and use the
   normal player movement, combat, spells, damage, corpse, and creature packets.
   Say `follow me MyBot`, `attackme MyBot`, `roam MyBot`, or `stay MyBot`; the
   same orders are available as `/followbot`, `/attackbot`, `/roam`, and
   `/staybot`. A `*` target applies an order or greeting to every owned bot.
   Following bots assist the owner's target, ranged vocations keep distance,
   reload compatible ammunition from carried backpacks, abandon temporarily
   unreachable targets, and navigate nearby ladders and floor transitions
   without teleporting through a blocked route. Idle sorcerers and druids turn
   blank runes into vocation-appropriate runes. `/bots` lists them,
   `/dismissbot <name|*>` removes owned bots, and `/botauto <count>` maintains
   an autonomous roaming population while reserving slots for real clients.
   Owned-bot PvP is attributed to the controlling player, including fight
   lock, skulls, and frags; disconnecting the owner immediately clears assisted
   PvP. Autonomous targets are bounded by current bot/session capacity instead
   of retrying an impossible population. AI bodies are visual but non-lootable, preventing
   generated hunting kits from becoming an item or container-pool exploit.
   Nearby greetings and topics such as `job`, `level`, `vocation`, `gear`,
   `runes`, `help`, and `bye` receive contextual spoken replies.

   Slash commands use the same strict command form throughout: `/fx` displays
   six sample effects, `/fx all` shows all 25, `/fx 0-24` broadcasts one,
   `/tp x y z` teleports the caller to a valid free tile, and
   `/spawn <monster name> [1-16]` creates an exact, atomic batch of any indexed
   original monster on distinct free tiles within four squares. Omitting the
   count still creates exactly one. Its original outfit, health, speed, combat values,
   experience, corpse, and loot definitions come from the lazy-cached `.mon`
   record. Monsters enter the ordinary creature stack, can chase and fight,
   award experience, and leave an openable, movable corpse with source-style
   rolled loot after the protocol's normal health/remove sequence. Wild
   monsters acquire players in the classic ten-square awareness area, apply
   their source `Strategy` and `LoseTarget` values once per AI decision, and
   flee at or below `FleeThreshold`; passive animals therefore flee without
   dealing melee damage. They turn toward an adjacent target before resolving
   a melee swing. Rookgaard's original `monster.db` homes now populate
   themselves when a player approaches, use the source Amount/Radius/Regen
   fields, remain inside their square home leash, respawn one creature at a
   time after the original randomized half-to-full delay, and avoid visible
   respawn pop-in. A 32-record runtime pool reserves the 16-monster `/spawn`
   contract while streaming at most 12 natural residents; far homes release
   their runtime creatures and rolled loot trees without heap allocation.
   A corpse's
   `objects.srv` timer starts on death and follows it through floor moves,
   equipment, backpacks, and nested containers. Each expiry uses the original
   target and duration; shrinking corpse stages discard the excess tail, a
   container-to-plain stage recursively removes its remaining loot, and the
   final stage removes the corpse. Players can
   select and fight each other; attack, shield/weapon defense, armor, fight
   stance, skill tries, experience and level percentages use deterministic
   classic-style formulas. Secure mode blocks attacks on unmarked players;
   chase mode follows the target to an adjacent tile while manual walking
   remains authoritative. Lethal damage reaches zero health, applies the
   classic ten-percent cumulative experience/skill loss, creates the original
   human corpse with the 7.7 equipment-loss rolls, and enters the classic
   dead-session state. The zero-health player-data update drives the stock
   client's classic death flow; protocol 7.7 has no separate death opcode.
   Reconnecting respawns the character at the temple with
   full recalculated health and mana. Character state is written to `players/` in the
   state directory on logout and by the periodic autosave, so it survives a
   restart.

   Original-map actions now include sewer grates, ladders, stairs, rope spots,
   sign text through the classic LOOK action, FontSize-1 book text windows,
   blueberry bushes, and light-bearing `ChangeUse` lamps. Harvesting creates a
   shared three-blueberry floor stack which can be eaten in place; the bush
   regrows through its map metadata timer. All 19 original Rookgaard NPCs are
   placed at their source `Home` positions with their source names and outfits.
   Nearby `say` speech drives the original ADDRESS/DEFAULT/BUSY conversation
   states, including a 30-second focus timeout and source replies for greetings,
   names, jobs and other read-only topics. Trade, quest, travel, vocation and
   inventory-mutating behaviour actions are intentionally disabled until those
   transactions can be implemented atomically. Doors, NPC walking and monster
   spell/event AI remain future work.

The supplied `Tibia.exe` is now **multi-client patched**. The guarded patcher
changed only the second-instance branch and saved the pre-MC client as
`Tibia.exe.mc.bak`; it is safe to rerun and refuses unknown executables:

```bash
python tools/patch_client_mc.py "Tibia 7.7/Tibia.exe"
```

The fixed-pool event loop supports up to 1040 game sessions on the PC (36
on the ESP32, see below) plus 32 pending login connections (4 on the ESP32). Login and game sockets accumulate fragmented TCP
frames independently, so a client that sends only part of a packet cannot
hold walking, combat, map expiry or monster timers. Pending handshakes expire
after five seconds and every outgoing write has a short total deadline. This
is still a small local/friendly-LAN server rather than a hardened public host.

Set `TIBIAESP_MAP_ROOT` to a directory containing `origmap/`, `mon/`, `npc/`,
`dat/objects.srv`, and `dat/moveuse.dat` to use a different location.
`objects.srv` and `moveuse.dat` are required
because inventory, movement, and combat metadata depend on them; startup fails
explicitly when either cannot be read. The monster catalogue and a valid `human.mon` are also
required for player combat, capacity and corpse metadata; the 19 Rookgaard NPC
scripts are required for their source homes, appearances and dialogue. If the catalogues
exist but the starting map sector
does not, the server can still keep the old endless-grass world as a map
fallback. The canonical rat definition remains a safe fallback for an
individual missing rat lookup, not for a missing player race catalogue.

If a client on another machine cannot connect, allow `tibiaesp.exe` through
the Windows firewall (TCP 7171 and 7172).

To point a client somewhere else:

```bash
python tools/patch_client_ip.py "Tibia 7.7/Tibia.exe" 192.168.0.42
```

It rewrites the four NUL-terminated login address strings inside the exe in
place and keeps a `Tibia.exe.bak` the first time. Change `GAME_IP` in
`config.h` to match.

## Testing without the real client

The whole regression set runs with one command. Every suite gets a freshly
started server and its own empty state directory, so leftovers from a play
session can never make it fail; the real save files are backed up and
restored around the run:

```bash
python tools/run_tests.py                  # all 47 suites
python tools/run_tests.py test_espgard -v  # selected suites, full output on failure
python tools/run_tests.py --list
python tools/load_test.py --bots 32 --seconds 60   # bot load + /api/perf profile
python tools/profile_player_bots.py --bots 8 --seconds 30  # socketless /spawnbot AI
python tools/profile_player_bots.py --mode auto --bots 16 --seconds 60 \
    --combat-monsters 16 --combat-every 5 \
    --max-loop-cpu 5 --max-bot-ai-cpu 1           # profiled AI + CPU gate
```

All 59 client commands in the 7.7 dispatch table of CipSoft's game binary
are handled and sent by at least one suite; `test_protocol_coverage.py`
covers the ones no older suite sent (chat channels, use-on-creature, turning
furniture, tile refresh, reports) and checks the answers;
`test_login_hardening.py` covers wrong passwords, the account and address
lockouts, name rules and the waiting list. `GET /api/perf` (`?reset=1`)
returns the server's section profiler: loop, packets per opcode, world tick,
monster AI, player-bot AI/pathfinding, map descriptions and the output flush.
`profile_player_bots.py` starts its own server and temporary state, resets the
profile after actor setup, validates that AI work was measured, and removes the
server and state afterward. Optional `--max-*-cpu` budgets make it exit nonzero
on a performance regression. Stop any manually running local server first.

The individual suites can still be run against a server started by hand,
from the repository root:

```bash
python tools/test_login.py                  # character list from 127.0.0.1
python tools/test_login.py 127.0.0.1 1234 wrong
python tools/test_game.py                   # enter the world, walk, talk, log out
python tools/test_game.py 127.0.0.1 --v770 # attached stock 7.70 layout
python tools/test_multiplayer.py 127.0.0.1  # four simultaneous 7.70 clients
python tools/test_map_interactions.py       # real map actions and text windows
python tools/test_combat_model.py           # pure deterministic combat vectors
python tools/test_inventory_catalog.py      # original item/equipment/capacity data
python tools/test_player_store.py           # large inventories and rune charge persistence
python tools/test_player_bots.py 127.0.0.1  # dialogue, follow/ladders, runes, auto bots, attackme
python tools/test_house_catalog.py          # real houses, clean temple, and ESP cache migration
python tools/test_play_isolated.py          # build and test /play on both maps using private ports
python tools/test_monster_catalog.py        # all .mon files and lazy caching
python tools/test_npc_catalog.py            # Rook NPC metadata and dialogue
python tools/test_npc_world.py              # live Cipfried map + speech test
python tools/test_corpse_decay.py           # metadata chains, carried decay, wrap
python tools/test_slow_clients.py           # partial clients do not stall the world
python tools/test_patch_client_ip.py        # login-address patcher tests
python tools/test_patch_client_mc.py        # patch safety/idempotency tests
```

These scripts build the exact packets a 7.70/7.72 client sends (RSA with the
public key compiled into Tibia.exe) and decode the XTEA replies, including
the map description. The multiplayer suite covers all four accounts, mutual
visibility, speech, observed walking, shared floor pickup, health/mana/light,
portable source-backed lights,
world-owned nested containers, spells, fluid transfer and drinking, slash
commands, monsters/PvP combat, secure/chase modes, player death/respawn,
counted atomic spawning, autonomous monster acquisition/fleeing, monster and
player corpses, capacity rejection, target/cache cleanup, and
logout visibility. The monster-catalog suite parses every extracted `.mon`
definition and verifies that definitions load only on demand and remain cached.
The NPC-catalog suite checks the exact 19-member Rook index, human and item
outfits, source homes, greeting aliases, focus release, BUSY replies and
level/sex/premium conditions without loading dialogue trees into memory.
The map-action suite uses known objects in the bundled Rookgaard sectors, and
the slow-client suite verifies fragmented login, game-login and encrypted
in-world frames without blocking an unrelated connection.

## About the RSA key

The 7.7 client encrypts its login block with a 1024-bit RSA public key that
is compiled into Tibia.exe as a decimal string. The attached client still
carries CipSoft's original modulus (it was never RSA-patched). The matching
private primes are part of the leaked CipSoft server files and are also
what the RealOTS login server project uses, so this server decrypts the
block without any client patching. The classic OpenTibia key is included
too: define `RSA_USE_OTSERV_KEY` in `config.h` for clients patched by an OT
"IP changer".

## Protocol summary (7.70 - 7.72)

Every packet starts with a u16 length. After the login block everything is
XTEA encrypted: `u16 length, XTEA(u16 payload length, payload, padding to
a multiple of 8)`. There is no Adler checksum in this protocol generation.

**Login server.** Client sends `0x01, u16 OS, u16 version, 12 signature
bytes, 128-byte RSA block (0x00, u32 key[4], u32 account, str password)`.
Server answers `0x14 "motd"` and `0x64, u8 count, { str name, str world,
4 IP bytes, u16 port }, u16 premium days`, or `0x0A, str error`.

**Game server.** A 7.70 client (the attached one reports protocol 770)
sends `0x0A, RSA block (0x00, u32 key[4], u16 OS, u16 version, u8
gamemaster flag, u32 account, str character, str password)`. From 7.72 on
the OS and version sit in front of the RSA block instead; the server
accepts both. It answers with one frame holding:

| opcode | content                                                        |
|--------|----------------------------------------------------------------|
| 0x0A   | u32 player id, u16 beat (50), u8 can report bugs               |
| 0x64   | position, then the 18x14 map around it (see below)             |
| 0x6A   | position + item/creature: add a visible tile thing             |
| 0x6C   | position + stack position: remove a visible tile thing         |
| 0x6E   | u8 window, item, str name, u8 capacity/parent/count, items      |
| 0x78   | u8 slot, item: populated inventory slot                        |
| 0x79   | u8 slot: empty inventory slot, sent for slots 1..10            |
| 0xA0   | hp, max hp, cap (u16), exp (u32), level u16+u8, mana, max mana, magic level u8+u8, soul u8 |
| 0xA1   | 7 x (u8 skill level, u8 percent)                               |
| 0x82   | u8 world light level, u8 colour                                |
| 0x83   | position + u8 effect id: magic effect                          |
| 0x8C   | u32 creature id + u8 health percent                            |
| 0x8D   | u32 creature id, u8 light level, u8 colour                     |
| 0xB4   | u8 message type, str text                                      |

The map lists tiles column by column for every visible floor (7 down to 0
on the surface). A tile is a sequence of u16 item ids and creature
descriptions; it ends with `u8 skip, 0xFF`, where skip is the number of
empty tiles that follow. The same canonical stack builder is used for maps,
connected players, shared floor items and later move/pickup stack positions.
A creature is `u16 0x61, u32 id to forget, u32 id,
str name` (or `u16 0x62, u32 id` when known), then `u8 health %, u8
direction, u16 looktype, u8 head, body, legs, feet, u8 light level, u8
light colour, u16 speed, u8 skull, u8 party shield`.

Walking: client sends `0x65..0x68` (N/E/S/W), `0x6A..0x6D` (diagonals) or
`0x64, u8 count, directions` (click-to-walk); server answers `0x6D, old
position, u8 stack position, new position` followed by the newly visible
row (`0x65` north / `0x67` south, 18x1) or column (`0x66` east / `0x68`
west, 1x14). Turning is `0x6F..0x72` in, `0x6B, position, u8 stack, u16
0x63, u32 id, u8 direction` out. Local talking is `0x96, u8 type, str text`
in, `0xAA, u32 statement id, str name, u8 type, position, str text` out.
Types 1, 2 and 3 are say, whisper and yell respectively. `0x1E` is the ping in
both directions, `0x14` from the client is logout.

Inventory roots store the original 7.7 TypeID that is also sent on the wire.
The loaded `objects.srv` metadata decides whether a subtype byte is required;
stack counts are not inferred from whether the count happens to be nonzero.
A fixed world-owned
container pool gives every nested tree a stable handle, while sessions retain
only equipment and 16 validated client-window references. Dropping and pickup
move the root handle without heap allocation, remapping, or item-tree copying.
The same catalogue drives slot, combat, capacity and weight checks; a small
immutable override table carries only starter-item presentation and food
behavior. This keeps movement validation out of item-id switches in the
session handler.

## Espgard: a generated world

`data/espgard` is an original island world built from rules learned from the
7.7 map instead of copying it, so it can ship on the ESP32's flash. One command
rebuilds it (objects, monsters, world, NPCs, map metadata and the packed
`world.pak`); the server plays it with `TIBIAESP_MAP_ROOT=data/espgard`:

```bash
python tools/espgard/build_espgard.py
python tools/espgard/validate_world.py          # walk it like a player
python tools/espgard/render_sites.py            # look at it with the real sprites
```

How it is made (`tools/espgard/world_v2.py`):

- **Learned terrain.** `terrain_learn.py` records, for every tile of
  Rookgaard, the plains between Thais and Carlin, Kazordoon, Ab'Dendriel and
  the Darashia/Ankrahmun coasts, which ground and edge pieces CipSoft drew for
  each 8-neighbourhood of terrain classes, plus the ground variants and the
  scenery that grows inside each terrain. The generator paints its terrain
  classes with those rules, so shores, mountain sides and caps, cave walls and
  flora are the ones a 7.7 player knows.
- **Learned dungeon styles.** `style_learn.py` studies dungeons found by where
  their monsters live (the Kazordoon mines, Ulderek's orc tunnels, the Thais
  smuggler caves, Folda's frost troll caves, the Ankrahmun tombs, the fire devil
  pits and more): each style's floor mix, floor scenery and wall hangings, keyed
  by the wall's ground id so torches face the right way. Every hunting area's
  caves take after one of them; crypts and tombs are built as walled halls.
- **The surface.** A noise island with snow in the north and desert in the
  south, mountain ridges, rivers, lakes and swamps, a town of streets, shops,
  guilds, a depot and rentable houses around a temple, hamlets, an orc camp, a
  graveyard, an elven glade, ruins and two islets. Wide stretches of open land
  are measured and filled with groves, ponds, boulders, stone circles, camps,
  wells, knolls, graves, meadows and dens until no open area is wider than about
  two screens. Roads are 2-3 tiles wide like Rookgaard's. Some mountains
  have a walkable top reached by a ramp in their south face, and valleys
  walled in by ridges get a canyon cut through to the rest of the world.
- **Underground.** Seventeen hunting areas of one to five floors. On z8
  winding tunnels with caverns and side pockets join neighbouring areas (not
  all of them). Deepforge, a dwarven city in a lava-crossed cavern on z11, has
  a forge, stores, a warden, a shrine and two halls for rent; the Great Stair
  leads down to it from a gatehouse in the wilds, an ore lift from the western
  outpost. Deep roads on z11 tie the city to the dwarf mines and the dragon
  pits, and through the pits to the orc tunnels; a z12 road links the
  catacombs with the Abyss under the city, which goes down to z14.
- **A manifest.** `layout.json` lists NPC homes, houses, places, landmarks,
  bosses, quest chests, transitions, tunnels and spawn areas; the NPC, house
  and test generators read it instead of hard-coding coordinates.

`validate_world.py` floods the world from the surface the way a player moves
(diagonal steps, holes, rope spots, ladders, grates, stairs and ramps) and
fails when an NPC, boss lair, quest chest, area entrance, plateau or upper
storey cannot be reached; `test_espgard.py` walks every kind of transition on
the real server (the Great Stair, a town hall's stairs, the mine shaft, a
plateau ramp, the Abyss down to z14 and the rope back up);
`--show Z X1 Y1 X2 Y2` prints a floor region with the reachable tiles marked.
`seed_check.py 1 2 3` builds the world with other seeds into scratch datasets
and validates each, so rules that only break on some terrain show up.
`render_sites.py` renders an overview of every floor and every landmark,
travel place and hunting-area floor to `data/espgard/renders`, drawing the
floor above outdoors as the client does. `tools/map_viewer.py` renders any
region (`render`), an automap-style overview (`minimap`) or serves an
interactive viewer (`serve`) from `Tibia.dat`/`Tibia.spr`.

## ESP32-S3 firmware

`esp32/` is a PlatformIO project for an ESP32-S3 with 16 MB flash and 8 MB
PSRAM (N16R8). It compiles the same `server/` sources with `ESP_PLATFORM`,
opens a Wi-Fi access point (`TibiaESP`, password `tibia1234`, `192.168.4.1`;
login 7171, game 7172, dashboard on port 80) and reads its world from LittleFS
(a 12.9 MB partition). The large tables (map sector cache, container pool,
monsters, NPC scripts, houses, sessions) live in PSRAM. Saves go to a
background task on the other core through a 16-slot queue, so the game loop
does not wait for the flash.

Two environments build the same firmware:

| env | framework | lwIP sockets | players | first build |
|-----|-----------|--------------|---------|-------------|
| `esp32s3` (default) | Arduino, prebuilt libraries | 16 | 12 | a few minutes |
| `esp32s3_idf` | Arduino as an ESP-IDF 5.3 component (pioarduino) | 40 (`sdkconfig.tibiaesp`) | 36 | about 20 minutes, downloads ESP-IDF |

Every player holds one socket; the three listeners and one dashboard client
take four, so `MAX_GAME_SESSIONS` is `CONFIG_LWIP_MAX_SOCKETS - 4`. The ESP32
build sets `ENABLE_AI 0` (`server/config.h`): the AI players' navigation
tables need about 1.4 MB of static RAM, more than the internal SRAM, so
`rookgaard_ai_stubs.inc` replaces them. 128 monster records are available
(12 for natural spawns, the rest for `/spawn`).

Put local settings (COM port, a local ESP-IDF checkout) into the git-ignored
`esp32/platformio_local.ini`, for example:

```ini
[env:esp32s3_idf]
upload_port = COM5
platform_packages =
    framework-espidf @ symlink://../../esp-idf-v5.3.6
```

The LittleFS image is built from a data directory with `dat/`, `mon/`, `npc/`
and `world.pak`. Neither world ships with the repository:

```bash
# original Rookgaard, from the extracted data (see "Build and run")
python tools/prepare_rookgaard_dataset.py data/rookgaard data/realots-map
python tools/pack_map.py                  # data/rookgaard/origmap -> world.pak
mkdir esp32/data && cp -r data/rookgaard/{dat,mon,npc,world.pak} esp32/data/
# or the generated Espgard world (see "Espgard")
mkdir esp32/data_espgard && cp -r data/espgard/{dat,mon,npc,world.pak} esp32/data_espgard/

cd esp32
pio run -e esp32s3_idf -t upload                          # firmware
pio run -e esp32s3_idf -t uploadfs                        # esp32/data
PLATFORMIO_DATA_DIR=data_espgard pio run -e esp32s3_idf -t uploadfs   # Espgard
```

`tools/esp32_serial.py` talks to the board's serial console without resetting
it: `status`, `bench` (RSA timing), `perf`/`perfreset` (the section profiler),
`verbose`, and `load N S`, which runs N loopback bots for S seconds on the chip
itself.

Measured on Rookgaard:

- boot 6.9 s on the first start after flashing a world (it builds its index
  caches), about 0.7 s after that;
- RSA login decryption 9.8 ms (CRT + the hardware RSA accelerator via
  mbedTLS), a walk step 0.17 - 0.21 ms;
- 36 real-protocol clients connected over Wi-Fi from a PC
  (`esp32s3_idf`), each walking one step at a time and talking:

  | players | spread over the island: loop CPU / step p95 | all on one screen: loop CPU / step p95 |
  |---------|---------------------------------------------|----------------------------------------|
  | 12 | 4.8% / 55 ms | 7.4% / 38 ms |
  | 24 | 8.6% / 35 ms | 18.3% / 306 ms |
  | 36 | 14.4% / 42 ms | 37.2% / 1746 ms |

  The 37th client gets the waiting list. Power from the 5 V supply stays at
  0.6 - 0.7 W with 35 players (about 0.6 W idle).

Internal SRAM is the tight resource: under full load about 15-20 KB of heap
remain free, so the 32 KB server task is created before Wi-Fi starts.

## References

- [tibia-gameserver-unified](https://github.com/rodrigopaixaorj/tibia-gameserver-unified)
  is the primary source of truth for classic server behavior and for parsing
  the original data formats.
- The locally supplied 7.7 `dat/objects.srv` is used only as the authority on
  item ids, flags and map-instance metadata; `mon/*.mon` and
  `dat/monster.db` provide the original monster races/loot and spawn homes;
  the selected `npc/*.npc` files provide the Rookgaard NPC identities, homes,
  outfits and dialogue rules.
- The RealOTS login server (TFS based, protocol 7.72) for the login
  handshake and the CipSoft RSA primes.
- [Nostalrius protocolgame.cpp](https://github.com/Ezzz-dev/Nostalrius/blob/3c0a34e91e2afb17cbd85a75f5ab96171cd7d8d3/src/protocolgame.cpp)
  for 7.7 game packet layouts and spectator rules.
- [Nostalrius spell definitions](https://github.com/Ezzz-dev/Nostalrius/blob/3c0a34e91e2afb17cbd85a75f5ab96171cd7d8d3/data/spells/spells.xml)
  and action scripts for the starter spell/fluid values.
- [The Violet Project](https://github.com/joseluis2g/TVP-primeiro) and
  [OTHire](https://github.com/Ezzz-dev/OTHire), public GPL OpenTibia-family
  reimplementations used as clean-room references for classic combat,
  experience and skill progression. No proprietary server source is copied.

## License

TibiaESP is licensed under the GNU General Public License v3.0, see `LICENSE`.
`server/miniz.c` keeps its own MIT license. The Tibia client and the original
CipSoft data files are not part of this repository and are not covered by
this license.
