# TibiaESP

A Tibia 7.7 server written in plain, old-style C++ (C++98, no STL, no heap,
no exceptions) so that it can later run on an ESP32. Today it is one small
PC binary that a stock Tibia 7.7 / 7.72 client can log into and walk around
in. It reads the original Tibia 7.7 text-sector map directly and starts the
test character in Rookgaard.

```
server/                 login + game server in one process
  config.h              ports, world, player defaults, MOTD
  accounts.*            fixed local account/character records
  spells.*              starter spell definitions and word matching
  fluids.*              logical fluid type -> 7.7 wire-colour mapping
  combat_model.*        deterministic classic combat + skill/XP curves
  monster_catalog.*     lazy .mon definitions + fixed Rook spawn-home index
  npc_catalog.*         fixed Rook index + on-demand original dialogue
  main.cpp              select() loop over both listeners and four players
  login_protocol.*      login handshake: MOTD + character list
  game_session.*        game world: login, map, walking, turning, talking
  world_map.*           cached original .sec map + objects.srv metadata
  frame.*               XTEA packet framing shared by both protocols
  netmsg.*              little-endian message reader/writer
  net.*                 tiny BSD-socket wrapper (Winsock / POSIX / lwIP)
  rsa.* rsa_keys.h      RSA-1024 decryption of the login block
  bignum.*              1024-bit integer with Montgomery mod-exp
  xtea.*                XTEA block cipher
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
Tibia 7.7/              Tibia 7.70 client, patched for this server and MC
```

## Build and run (Windows, MSYS2/MinGW g++)

First extract the local map data. The destination is ignored by Git, so the
roughly 180 MB of proprietary data never enters the repository:

```powershell
powershell -ExecutionPolicy Bypass -File tools\extract_origmap.ps1
```

By default the script reads `W:\Tibia\tibia-game.tarball.tar.gz` and creates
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

On Linux/macOS use `make` and `make test` instead. The server listens on
7171 (login) and 7172 (game) on every interface and logs what happens:

```
[192.168.0.213] login request: version 772, os 2, account 1234
[192.168.0.213] -> accepted, sending character list (Test @ TibiaESP, game server 192.168.0.213:7172)
[192.168.0.213] game login: version 772, os 2, account 1234, character "Test"
Original map loaded from ../data/realots-map
[192.168.0.213] -> Test enters the world at 32097,32219,7
```

Four local test accounts are defined in `accounts.cpp`; each password matches
its account number:

| account / password | character |
|--------------------|-----------|
| 1234 / 1234        | Test      |
| 1235 / 1235        | Test2     |
| 1236 / 1236        | Test3     |
| 1237 / 1237        | Test4     |

Anything else is answered with the usual "Please enter a valid account number
and password." dialog.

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
   catalogue. The character's base combat values and 400 oz base capacity
   come from `mon/human.mon`; capacity grows by 10 oz per level. Floor pickup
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

   All four players can be online together. Nearby players see each other
   appear, move, turn and leave, and receive local say/whisper/yell speech.
   Starter mana is 100. For now every character can cast, without vocation or
   level requirements: `utevo lux` (20 mana), `utevo gran lux` (60), `exura`
   (25), `exura gran` (40), and `exori vis` (20). Successful casts have a
   one-second exhaustion; light decays over its 7.7 duration. `!hurt N` remains
   a test helper for exercising healing and health broadcasts.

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
   full recalculated health and mana. Character state persists across reconnects
   for the current server run, but it is not written to disk yet.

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

The fixed-pool event loop supports four simultaneous game sessions plus four
pending login connections. Login and game sockets accumulate fragmented TCP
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

Start the server first, then run any of these from the repository root:

```bash
python tools/test_login.py                  # character list from 192.168.0.213
python tools/test_login.py 127.0.0.1 1234 wrong
python tools/test_game.py                   # enter the world, walk, talk, log out
python tools/test_game.py 127.0.0.1 --v770 # attached stock 7.70 layout
python tools/test_multiplayer.py 127.0.0.1  # four simultaneous 7.70 clients
python tools/test_map_interactions.py       # real map actions and text windows
python tools/test_combat_model.py           # pure deterministic combat vectors
python tools/test_inventory_catalog.py      # original item/equipment/capacity data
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

## ESP32-S3 target status

The architecture is still intended for an ESP32-S3 with 16 MB PSRAM, but the
current repository is a PC prototype, not an ESP-IDF firmware image. There is
no component build, partition table, Wi-Fi startup, LittleFS mount, or
`app_main()` yet. In particular, an 8 MB flash part cannot hold the complete
original map.

- `bignum`, `rsa`, `xtea`, `frame`, `netmsg`, `login_protocol` and
  `game_session` use nothing but `<stdint.h>`, `<string.h>` and
  `printf`/`snprintf`/`sscanf`; they compile as-is in an ESP-IDF component.
- `net.cpp` already has an `ESP_PLATFORM` branch that uses `lwip/sockets.h`
  and `esp_timer` (lwIP implements the same BSD socket calls and select).
- `main.cpp` becomes `app_main()`: bring up Wi-Fi, then run the same loop
  in a FreeRTOS task. Start with a measured 12-16 KB task stack; the RSA path,
  newlib parsing/formatting and filesystem calls all contribute. Container
  tree cleanup is iterative and bounded rather than recursive.
- RSA-1024 with a full 1024-bit private exponent is roughly 1500 Montgomery
  products of 32 limbs. That is milliseconds on a PC and well under a
  second on a 240 MHz ESP32. If that ever matters, use CRT with the two
  primes (4x faster) or `mbedtls_rsa` which ships with ESP-IDF.
- The current MinGW link reports **618,112 bytes (603.63 KiB) of `.bss`**.
  The largest users are the fixed monster-definition cache, two map-sector
  caches, item metadata/offsets, shared inventory/world state, and packet/file
  buffers. This is deliberately bounded and application code performs no
  explicit heap allocation, but it does **not** fit usable internal SRAM once
  ESP-IDF, Wi-Fi and lwIP are present. The large catalog, map cache and world
  arrays must be explicitly placed in the 16 MB PSRAM (for example with
  `EXT_RAM_BSS_ATTR` and the matching ESP-IDF configuration); PSRAM does not
  receive ordinary C++ static storage automatically. Keep latency-sensitive
  network buffers internal. libc, VFS/LittleFS and lwIP may still allocate.
- The extracted runtime tree is **181,148,118 bytes (172.76 MiB)** across
  10,071 files; `origmap/` alone is 179,665,578 bytes. It cannot fit an 8 MB
  LittleFS partition, even before firmware and filesystem overhead. A full
  world therefore needs SD or larger external storage and preferably a packed,
  indexed sector format. An internal-flash demo can instead ship a cropped
  3x3 or 5x5 sector area plus `objects.srv` and the 159 `.mon` definitions.
  the selected 19 Rookgaard `.npc` scripts add 135,111 bytes on disk and about
  3 KiB of resident header metadata, with dialogue read into a 512-byte bounded
  line buffer on demand;
  absent sectors are already treated as impassable. The endless-grass fallback
  needs no map storage.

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
