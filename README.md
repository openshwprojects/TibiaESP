# TibiaESP

A Tibia 7.7 server written in plain, old-style C++ (C++98, no STL, no heap,
no exceptions) so that it can later run on an ESP32. First milestone: a
**login server** that a stock Tibia 7.7 / 7.72 client can log into and get a
character list from.

```
loginserver/            the login server (PC build today, ESP32 later)
  config.h              port, test account, world name, game server IP, MOTD
  main.cpp              accept loop + --selftest (PC entry point)
  login_protocol.*      the 7.7 login handshake, socket independent
  netmsg.*              little-endian message reader/writer
  net.*                 tiny BSD-socket wrapper (Winsock / POSIX / lwIP)
  rsa.* rsa_keys.h      RSA-1024 decryption of the login block
  bignum.*              1024-bit integer with Montgomery mod-exp
  xtea.*                XTEA block cipher
  Makefile, build.bat   build with g++
tools/
  patch_client_ip.py    point a Tibia.exe at another login server address
  test_login.py         fake 7.72 client, logs in and prints the reply
  gen_rsa_keys.py       regenerates loginserver/rsa_keys.h from the primes
Tibia 7.7/              throwaway 7.72 client, already patched to 192.168.0.213
```

## Build and run (Windows, MSYS2/MinGW g++)

```bat
cd loginserver
build.bat
loginserver.exe --selftest
loginserver.exe
```

On Linux/macOS use `make` and `make test` instead. The server listens on
port 7171 on every interface and logs each connection:

```
[192.168.0.213] login request: version 772, os 2, account 1234, password "1234"
[192.168.0.213] -> accepted, sending character list (Test @ TibiaESP, game server 192.168.0.213:7172)
```

Test account is **1234 / 1234** (see `config.h`). Anything else is answered
with the usual "Please enter a valid account number and password." dialog.

## Testing without the real client

```bash
python tools/test_login.py                  # 192.168.0.213, account 1234 / 1234
python tools/test_login.py 127.0.0.1 1234 wrong
python tools/test_login.py 192.168.0.213 1234 1234 --version 760
```

The script builds the exact packet a 7.72 client sends (RSA with the
public key compiled into Tibia.exe) and decrypts the XTEA reply.

## Testing with the real client

1. Start `loginserver.exe`.
2. Run `Tibia 7.7/Tibia.exe`, enter account `1234`, password `1234`.
3. You should see the MOTD and then a character list with `Test` on
   world `TibiaESP`. Picking the character fails for now: there is no game
   server on port 7172 yet.

If a client on another machine cannot connect, allow `loginserver.exe`
through the Windows firewall (TCP 7171).

To point a client somewhere else:

```bash
python tools/patch_client_ip.py "Tibia 7.7/Tibia.exe" 192.168.0.42
```

It rewrites the four NUL-terminated login address strings inside the exe
in place and keeps a `Tibia.exe.bak` the first time.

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

Client -> server, one packet after a u16 length header:

| field            | size | note                              |
|------------------|------|-----------------------------------|
| opcode           | u8   | 0x01                              |
| client OS        | u16  | 1 Linux, 2 Windows                |
| client version   | u16  | 770 .. 772                        |
| file signatures  | 12   | .dat / .spr / .pic, ignored       |
| RSA block        | 128  | see below                         |

RSA block after decryption: `0x00`, four u32 XTEA key words, u32 account
number, password as u16 length + chars, random padding.

Server -> client: u16 length, then XTEA-encrypted
`u16 payload length, payload, padding to a multiple of 8`. The payload is
either `0x0A` + error string, or `0x14` + "motd number\nmotd text",
`0x64`, u8 count, count times { name, world, 4 IP bytes, u16 port },
u16 premium days. There is no Adler checksum in this protocol generation.

## ESP32 notes

The code was written with the port in mind, nothing has been flashed yet.

- `bignum`, `rsa`, `xtea`, `netmsg` and `login_protocol` use nothing but
  `<stdint.h>`, `<string.h>` and `printf`/`snprintf`/`sscanf`; they compile
  as-is in an ESP-IDF component.
- `net.cpp` already has an `ESP_PLATFORM` branch that uses `lwip/sockets.h`
  (lwIP implements the same BSD socket calls).
- `main.cpp` becomes `app_main()`: bring up Wi-Fi, then run the accept
  loop in a FreeRTOS task. Give the task at least 8 KB of stack; the RSA
  path keeps about 1.5 KB of temporaries on the stack, everything else is
  static.
- RSA-1024 with a full 1024-bit private exponent is roughly 1500 Montgomery
  products of 32 limbs. That is milliseconds on a PC and well under a
  second on a 240 MHz ESP32. If that ever matters, use CRT with the two
  primes (4x faster) or `mbedtls_rsa` which ships with ESP-IDF.
- Static RAM use is about 2.5 KB (two 1 KB packet buffers plus the key).

## References

- Leaked CipSoft 7.7 game server sources and the RealOTS login server
  (`W:\Tibia` on the development machine) - the ground truth for the
  protocol and the key material.
- The Forgotten Server / Nostalrius `protocollogin.cpp` for the same
  handshake in modern C++.
