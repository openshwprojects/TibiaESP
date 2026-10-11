# TibiaESP

A Tibia 7.7 server written in plain, old-style C++ (C++98, no STL, no heap,
no exceptions) so that it can later run on an ESP32. Today it is one small
PC binary that a stock Tibia 7.7 / 7.72 client can log into and walk around
in. It reads the original Tibia 7.7 text-sector map directly and starts the
test character in Rookgaard.

```
server/                 login + game server in one process
  config.h              ports, test account, world, player, MOTD
  main.cpp              select() loop over both listeners and the player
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
  test_login.py         fake client: logs in, prints the character list
  test_game.py          fake client: enters the world, walks, talks, logs out
  extract_origmap.ps1   extracts only the map files needed by this server
  gen_rsa_keys.py       regenerates server/rsa_keys.h from the primes
Tibia 7.7/              Tibia 7.70 client, already patched to 192.168.0.213
```

## Build and run (Windows, MSYS2/MinGW g++)

First extract the local map data. The destination is ignored by Git, so the
roughly 180 MB of proprietary data never enters the repository:

```powershell
powershell -ExecutionPolicy Bypass -File tools\extract_origmap.ps1
```

By default the script reads `W:\Tibia\tibia-game.tarball.tar.gz` and creates
`data\realots-map\origmap`, `data\realots-map\dat\map.dat`, and
`data\realots-map\dat\objects.srv`. Both archive and destination can be passed
as script arguments.

```bat
cd server
build.bat
tibiaesp.exe --selftest
tibiaesp.exe
```

On Linux/macOS use `make` and `make test` instead. The server listens on
7171 (login) and 7172 (game) on every interface and logs what happens:

```
[192.168.0.213] login request: version 772, os 2, account 1234, password "1234"
[192.168.0.213] -> accepted, sending character list (Test @ TibiaESP, game server 192.168.0.213:7172)
[192.168.0.213] game login: version 772, os 2, account 1234, character "Test", password "1234"
Original map loaded from ../data/realots-map
[192.168.0.213] -> Test enters the world at 32097,32219,7
```

Test account is **1234 / 1234** (see `config.h`). Anything else is answered
with the usual "Please enter a valid account number and password." dialog.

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
   any carried item. Carried items can also be dropped on an adjacent floor
   tile and picked up again; this small mutable floor overlay lasts for the
   current session. Double-click the meat, apple or bread to eat it; food is
   removed from its stack, adds up to 20 minutes of regeneration time, and
   produces its traditional `Munch.`, `Yum.` or `Crunch.` speech. Say
   `!effects` to display six sample magic effects, `!effects all` for all 25
   effects in a grid, or `!effect 0-24` to inspect one effect. Original map
   objects remain read-only: stairs, teleports, doors, NPCs, monsters and
   other players are not implemented yet. One session is active at a time,
   and a new connection replaces the previous one.

Set `TIBIAESP_MAP_ROOT` to a directory containing `origmap/` and
`dat/objects.srv` to use a different location. If no valid map is found, the
server keeps the old endless-grass world as a safe fallback.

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

```bash
python tools/test_login.py                  # character list from 192.168.0.213
python tools/test_login.py 127.0.0.1 1234 wrong
python tools/test_game.py                   # enter the world, walk, talk, log out
python tools/test_game.py 127.0.0.1 --v770 # attached stock 7.70 layout
```

Both scripts build the exact packets a 7.72 client sends (RSA with the
public key compiled into Tibia.exe) and decode the XTEA replies, including
the map description.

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
| 0x6E   | u8 window, item, str name, u8 capacity/parent/count, items      |
| 0x78   | u8 slot, item: populated inventory slot                        |
| 0x79   | u8 slot: empty inventory slot, sent for slots 1..10            |
| 0xA0   | hp, max hp, cap (u16), exp (u32), level u16+u8, mana, max mana, magic level u8+u8, soul u8 |
| 0xA1   | 7 x (u8 skill level, u8 percent)                               |
| 0x82   | u8 world light level, u8 colour                                |
| 0x8D   | u32 creature id, u8 light level, u8 colour                     |
| 0xB4   | u8 message type, str text                                      |

The map lists tiles column by column for every visible floor (7 down to 0
on the surface). A tile is a sequence of u16 item ids and creature
descriptions; it ends with `u8 skip, 0xFF`, where skip is the number of
empty tiles that follow. A creature is `u16 0x61, u32 id to forget, u32 id,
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

Items use two identifiers. The static sample inventory stores the OpenTibia
server id for game logic and the mapped 7.70 client id sent on the wire. Its
metadata also decides whether a subtype byte is required; stack counts are not
inferred from whether the count happens to be nonzero. Each session owns about
171 bytes of fixed-size item/container state in total, including its 16 client
window ids; no heap allocation or item-tree copying is used while moving items.
The same immutable item table carries equipment-slot and food metadata, keeping
movement and use-item validation data-driven rather than duplicating item-id
switches in the session handler.

## ESP32 notes

The code was written with the port in mind, nothing has been flashed yet.

- `bignum`, `rsa`, `xtea`, `frame`, `netmsg`, `login_protocol` and
  `game_session` use nothing but `<stdint.h>`, `<string.h>` and
  `printf`/`snprintf`/`sscanf`; they compile as-is in an ESP-IDF component.
- `net.cpp` already has an `ESP_PLATFORM` branch that uses `lwip/sockets.h`
  and `esp_timer` (lwIP implements the same BSD socket calls and select).
- `main.cpp` becomes `app_main()`: bring up Wi-Fi, then run the same loop
  in a FreeRTOS task. Give the task at least 8 KB of stack; the RSA path
  keeps about 1.5 KB of temporaries on the stack, everything else is
  static.
- RSA-1024 with a full 1024-bit private exponent is roughly 1500 Montgomery
  products of 32 limbs. That is milliseconds on a PC and well under a
  second on a 240 MHz ESP32. If that ever matters, use CRT with the two
  primes (4x faster) or `mbedtls_rsa` which ships with ESP-IDF.
- With the original map enabled, static RAM is roughly 140 KB: a two-sector
  LRU cache, item metadata/offsets, the longest-sector-line buffer, packet
  buffers, key and session. Two slots avoid repeatedly reopening sectors as
  an 18x14 view crosses a boundary.
- The extracted map is about 180 MB, so an ESP32 port will need external flash
  or an SD card plus a filesystem adapter. Without it, the endless-grass
  fallback still needs no map storage.

## References

- Leaked CipSoft 7.7 game server files (`W:\Tibia` on the development
  machine): `dat/objects.srv` is the authority on item ids and flags; the
  server itself is only a binary, no source.
- The RealOTS login server (TFS based, protocol 7.72) for the login
  handshake and the CipSoft RSA primes.
- Nostalrius / The Forgotten Server 7.72 `protocolgame.cpp` for the game
  packet layouts.
