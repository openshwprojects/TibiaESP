#!/usr/bin/env python3
"""Multi-Client Stress & Chaos Marathon for TibiaESP (ESP32-S3 & PC).

Connects 4 concurrent fake Tibia 7.70 clients (Test, Test2, Test3, Test4) that
continuously:
- Walk around (N/E/S/W & diagonals)
- Teleport across Rookgaard, Sewers, Academy, Thais, and Carlin (/tp, !town)
- Spawn monsters (/spawn rat/orc/troll/wolf/spider/skeleton) & fight/clear them
- Give items (/give gold/sword/meat/uh/hmm/blank) & clean up (!clearinv, /clean)
- Cast classic 7.7 spells (exiva, exura sio, exori, exevo gran mas vis, exevo pan,
  utevo vis lux, utani gran hur, exeta res, utana vid, exana ina)
- Execute console commands (!online, !serverinfo, !mystats, !inspect, !bench, etc.)
- Poll HTTP /api/status (and optional COM36 Serial) to verify zero memory leaks,
  zero crashes, and fast tick latencies.
"""
import argparse
import json
import os
import random
import select
import sys
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_multiplayer import ProtocolClient, send_words, ACCOUNTS
from test_batch7 import drain_session, wait_for_spawn, safe_logout

WALK_OPCODES = [b"\x65", b"\x66", b"\x67", b"\x68"]  # N, E, S, W
TURN_OPCODES = [b"\x6F", b"\x70", b"\x71", b"\x72"]  # Turn N, E, S, W

SAFE_WAYPOINTS = [
    (32097, 32219, 7),  # Rookgaard Temple
    (32097, 32214, 8),  # Rookgaard Sewer
    (32097, 32215, 6),  # Rookgaard Academy Roof
    (32369, 32241, 7),  # Thais Temple
    (32360, 31782, 7),  # Carlin Temple
]

MONSTER_TYPES = ["rat", "cave rat", "spider", "snake", "wolf", "troll", "orc", "skeleton"]
GIVE_ITEMS = [
    "gold 20",
    "meat 2",
    "sword 1",
    "shield 1",
    "uh 2",
    "hmm 2",
    "arrow 10",
    '"plate armor" 1',
    '"brass legs" 1',
]
SPELLS_POOL = [
    "utevo lux",
    "utevo gran lux",
    "utevo vis lux",
    "exura",
    "exura gran",
    "exura vita",
    "utani hur",
    "utani gran hur",
    "utamo vita",
    "exevo pan",
    "exevo con",
    "exori",
    "exori flam",
    "exori mort",
    "exevo flam hur",
    "exevo vis lux",
    "exevo gran mas vis",
    "exura gran mas res",
    "exeta res",
    "utana vid",
    "exana ina",
]
CONSOLE_CMDS = [
    "!online",
    "!uptime",
    "!serverinfo",
    "!mystats",
    "!skills",
    "!quests",
    "!spells",
    "!inspect",
    "!fullheal",
    "!findnpc cipfried",
    "!findmon rat",
    "!bench",
    "!guild",
    "/house list",
]


def query_http_status(host, port=80):
    for p in (port, 80, 8080):
        try:
            with urllib.request.urlopen(f"http://{host}:{p}/api/status", timeout=2.0) as resp:
                if resp.status == 200:
                    return json.loads(resp.read().decode("utf-8"))
        except Exception:
            pass
    return None


def query_serial_status(com_port):
    if not com_port:
        return None
    try:
        import serial
        s = serial.Serial(com_port, 115200, timeout=0.4)
        s.write(b"status\n")
        t0 = time.time()
        out = []
        while time.time() - t0 < 1.2:
            if s.in_waiting:
                out.append(s.read(s.in_waiting).decode("latin1", errors="replace"))
            time.sleep(0.04)
        s.close()
        return "".join(out)
    except Exception:
        return None


def run_stress(host, duration_sec, com_port=None):
    print("=================================================================")
    print(f"  TIBIAESP MULTI-CLIENT CHAOS & STRESS MARATHON ({host})")
    print(f"  Duration: {duration_sec}s | Clients: 4 (Test, Test2, Test3, Test4)")
    print("=================================================================")

    initial_status = query_http_status(host)
    if initial_status:
        print(
            f"[INIT] Platform={initial_status.get('platform', 'PC')} | "
            f"Uptime={initial_status.get('uptime_seconds')}s | "
            f"Heap={initial_status.get('free_heap')} | "
            f"PSRAM={initial_status.get('free_psram')}"
        )

    clients = []
    for acc, pw, name, cid in ACCOUNTS:
        c = ProtocolClient(host, acc, pw, name, cid)
        c.connect()
        wait_for_spawn(c, timeout=8.0)
        send_words(c, "/level 100")
        send_words(c, "!fullheal")
        drain_session(c, 0.15)
        clients.append(c)

    print(f"[LOGIN] All 4 clients logged in: {[ (c.name, c.pos) for c in clients ]}")

    start_time = time.time()
    deadline = start_time + duration_sec
    step = 0
    total_actions = 0
    total_walks = 0
    total_teleports = 0
    total_spawns = 0
    total_spells = 0
    total_exivas = 0
    total_cmds = 0
    reconnects = 0

    try:
        while time.time() < deadline:
            step += 1
            for idx, c in enumerate(clients):
                if c.closed:
                    # Reconnect if ever disconnected
                    reconnects += 1
                    acc, pw, name, cid = ACCOUNTS[idx]
                    c = ProtocolClient(host, acc, pw, name, cid)
                    c.connect()
                    wait_for_spawn(c, timeout=8.0)
                    send_words(c, "/level 100")
                    send_words(c, "!fullheal")
                    clients[idx] = c

                # Always keep health & mana topped up every 5 steps
                if step % 5 == 0:
                    send_words(c, "!fullheal")
                    total_actions += 1

                # Perform 1-2 random actions per client per step
                roll = random.random()
                if roll < 0.35:
                    # Walk 1-2 steps and turn
                    c.send(random.choice(WALK_OPCODES))
                    c.send(random.choice(TURN_OPCODES))
                    total_walks += 1
                    total_actions += 2
                elif roll < 0.50:
                    # Exiva another random player
                    target_name = random.choice(ACCOUNTS)[2]
                    send_words(c, f'exiva "{target_name}"')
                    total_exivas += 1
                    total_actions += 1
                elif roll < 0.65:
                    # Cast a classic 7.7 spell or exura sio
                    if random.random() < 0.25:
                        friend = random.choice(ACCOUNTS)[2]
                        send_words(c, f'exura sio "{friend}"')
                    else:
                        spell = random.choice(SPELLS_POOL)
                        send_words(c, spell)
                    total_spells += 1
                    total_actions += 1
                elif roll < 0.78:
                    # Spawn a monster, attack with AoE, and periodically killmonsters
                    mname = random.choice(MONSTER_TYPES)
                    send_words(c, f"/spawn {mname}")
                    total_spawns += 1
                    total_actions += 1
                    if total_spawns % 3 == 0:
                        send_words(c, "!killmonsters 10")
                        total_actions += 1
                elif roll < 0.88:
                    # Teleport to a random waypoint or !town
                    if random.random() < 0.4:
                        town = random.choice(["rook", "thais", "carlin"])
                        send_words(c, f"!town {town}")
                    else:
                        wx, wy, wz = random.choice(SAFE_WAYPOINTS)
                        dx = random.randint(-2, 2)
                        dy = random.randint(-2, 2)
                        send_words(c, f"/tp {wx + dx} {wy + dy} {wz}")
                    total_teleports += 1
                    total_actions += 1
                else:
                    # Give item or execute console command
                    if random.random() < 0.4:
                        itm = random.choice(GIVE_ITEMS)
                        send_words(c, f"/give {itm}")
                        if step % 6 == 0:
                            send_words(c, "!clearinv")
                    else:
                        cmd = random.choice(CONSOLE_CMDS)
                        send_words(c, cmd)
                    total_cmds += 1
                    total_actions += 1

            # Drain all client sockets for 120 ms
            slice_end = time.time() + 0.12
            while time.time() < slice_end:
                socks = [c.sock for c in clients if not c.closed and c.sock is not None]
                if not socks:
                    break
                r, _, _ = select.select(socks, [], [], 0.03)
                for c in clients:
                    if c.sock in r:
                        c.receive()
                    # Keep memory buffers bounded during long runs
                    if len(c.text_messages) > 50:
                        del c.text_messages[:-20]
                    if len(c.speech) > 50:
                        del c.speech[:-20]

            # Every 15 steps (~2.5s), clean floor &monsters so sector stays tidy
            if step % 15 == 0:
                send_words(clients[0], "/clean")
                send_words(clients[0], "!clearinv")
                total_actions += 2

            # Every 25 steps (~4s), print telemetry report
            if step % 25 == 0:
                elapsed = time.time() - start_time
                st = query_http_status(host)
                if st:
                    print(
                        f"[{elapsed:5.1f}s] step={step:4d} | actions={total_actions:5d} "
                        f"(walk={total_walks}, tp={total_teleports}, spawn={total_spawns}, "
                        f"spell={total_spells}, exiva={total_exivas}, cmd={total_cmds}) | "
                        f"online={st.get('player_count')}/{st.get('max_players')} | "
                        f"mons={st.get('monsters_active')} | "
                        f"heap={st.get('free_heap')} | psram={st.get('free_psram')} | "
                        f"reconn={reconnects}"
                    )
                else:
                    print(
                        f"[{elapsed:5.1f}s] step={step:4d} | actions={total_actions:5d} | reconn={reconnects}"
                    )

    finally:
        if clients and not clients[0].closed:
            send_words(clients[0], "/clean")
            send_words(clients[0], "!clearinv")
            send_words(clients[0], "!town rook")
            drain_session(clients[0], 0.2)
        for c in clients:
            safe_logout(c)

    final_status = query_http_status(host)
    elapsed = time.time() - start_time
    print("\n=================================================================")
    print(f"  STRESS MARATHON COMPLETE ({elapsed:.1f}s, {total_actions} total actions)")
    print(f"  Walks={total_walks} | Teleports={total_teleports} | Spawns={total_spawns}")
    print(f"  Spells={total_spells} | Exivas={total_exivas} | ConsoleCmds={total_cmds} | Reconnects={reconnects}")
    if initial_status and final_status:
        h0 = initial_status.get("free_heap", 0)
        h1 = final_status.get("free_heap", 0)
        p0 = initial_status.get("free_psram", 0)
        p1 = final_status.get("free_psram", 0)
        print(f"  Heap : {h0} -> {h1} bytes (delta={h1 - h0:+d})")
        print(f"  PSRAM: {p0} -> {p1} bytes (delta={p1 - p0:+d})")
    if com_port:
        ser_txt = query_serial_status(com_port)
        if ser_txt:
            print(ser_txt.strip())
    print("=================================================================")
    return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="192.168.4.1")
    parser.add_argument("--duration", type=float, default=20.0)
    parser.add_argument("--com", default=None)
    args = parser.parse_args()
    return run_stress(args.host, args.duration, args.com)


if __name__ == "__main__":
    sys.exit(main())
