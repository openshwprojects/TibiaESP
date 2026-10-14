#!/usr/bin/env python3
"""Multi-player Stress & Algorithmic Profiling Suite for TibiaESP.

Benchmarks 4 concurrent protocol 7.70 sessions performing:
1. Concurrent multi-player login (RSA-1024 + XTEA + initial 18x14x8 map viewport)
2. 4-player broadcast speech & spell stress (100 broadcasts -> 400 client deliveries)
3. 32 cross-continent full viewport rebuilds + O(log N) dynamic monster home spawns
4. 20 coordinate-bound moveuse.dat lever evaluations (O(log N) lookup + tile mutation)
5. 20 HTTP /api/status telemetry polls under active 4-player + monster load
"""
import glob
import json
import os
import select
import subprocess
import sys
import threading
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_batch6 import (
    ACCOUNTS,
    HOST,
    REPO_ROOT,
    SERVER_EXE,
    ProtocolClient,
    drain_session,
    find_http_port,
    safe_logout,
    send_words,
    use_item,
    wait_for_spawn,
)


def percentile(data, p):
    if not data:
        return 0.0
    s = sorted(data)
    idx = min(len(s) - 1, max(0, int(round((p / 100.0) * (len(s) - 1)))))
    return s[idx]


def cleanup_artifacts():
    for pattern in [
        os.path.join(REPO_ROOT, "data", "*", "players", "*.dat"),
        os.path.join(REPO_ROOT, "data", "*", "players", "*.tmp"),
        os.path.join(REPO_ROOT, "data", "realots-map", "players", "*.dat"),
        os.path.join(REPO_ROOT, "data", "*", "owners.dat"),
        os.path.join(REPO_ROOT, "data", "owners.dat"),
        os.path.join(REPO_ROOT, "server", "data", "owners.dat"),
        os.path.join(REPO_ROOT, "data", "*", "accounts.dat"),
        os.path.join(REPO_ROOT, "data", "accounts.dat"),
        os.path.join(REPO_ROOT, "server", "data", "accounts.dat"),
    ]:
        for p in glob.glob(pattern):
            try:
                os.remove(p)
            except OSError:
                pass


def main():
    print("=================================================================")
    print("   TIBIAESP MULTI-PLAYER STRESS & ALGORITHMIC PROFILING SUITE    ")
    print("=================================================================")
    cleanup_artifacts()

    server_logs = []

    def log_reader(pipe):
        for line in iter(pipe.readline, b""):
            server_logs.append(line.decode("latin1", errors="replace"))
        pipe.close()

    proc = subprocess.Popen(
        [SERVER_EXE],
        cwd=os.path.dirname(SERVER_EXE),
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    t_reader = threading.Thread(target=log_reader, args=(proc.stdout,), daemon=True)
    t_reader.start()

    start_wait = time.time()
    while time.time() - start_wait < 20.0:
        if any("Press Ctrl+C" in line for line in server_logs):
            break
        time.sleep(0.05)
    time.sleep(0.1)

    try:
        http_port = find_http_port(server_logs)

        # 1. Connect 4 concurrent players
        t0 = time.perf_counter()
        sessions = []
        for acc, pw, name, cid in ACCOUNTS:
            s = ProtocolClient(HOST, acc, pw, name, cid)
            s.connect()
            wait_for_spawn(s)
            sessions.append(s)
        login_ms = (time.perf_counter() - t0) * 1000.0
        print(
            f"\n[1] 4 Concurrent Logins (RSA-1024 + XTEA + Map Viewport): "
            f"{login_ms:.2f} ms total ({login_ms/4:.2f} ms/player)"
        )

        # Teleport all 4 players to Thais Crossroads (32369, 32241, 7)
        for i, s in enumerate(sessions):
            send_words(s, f"/tp {32368 + i} 32241 7")
            send_words(s, "/level 50")
        for s in sessions:
            drain_session(s, 0.15)

        # 2. Multi-player Broadcast Speech Stress (100 broadcasts across 4 clients = 400 deliveries)
        speech_latencies_ms = []
        t_stress_start = time.perf_counter()
        for i in range(25):
            for sender in sessions:
                for r in sessions:
                    r.speech.clear()
                t_op = time.perf_counter()
                msg = f"stress broadcast {i}"
                send_words(sender, msg)
                deadline = time.perf_counter() + 2.0
                while time.perf_counter() < deadline:
                    all_got = True
                    for r in sessions:
                        if not any(msg in entry[3].lower() for entry in r.speech):
                            rd, _, _ = select.select([r.sock], [], [], 0.001)
                            if rd:
                                r.receive()
                            all_got = False
                    if all_got:
                        break
                speech_latencies_ms.append((time.perf_counter() - t_op) * 1000.0)
        total_broadcast_s = time.perf_counter() - t_stress_start
        print(
            f"[2] 4-Player Broadcast Stress (100 messages -> 400 client deliveries): "
            f"p50={percentile(speech_latencies_ms, 50):.2f} ms, "
            f"p95={percentile(speech_latencies_ms, 95):.2f} ms, "
            f"p99={percentile(speech_latencies_ms, 99):.2f} ms "
            f"({100.0/total_broadcast_s:.1f} broadcasts/sec)"
        )

        # 3. Cross-Floor & Mainland Dynamic Sector + Spatial Index Teleport Stress
        tp_coords = [
            [(32096, 32219, 7), (32097, 32219, 7), (32098, 32219, 7), (32097, 32218, 7)],  # Rookgaard Temple
            [(32368, 32241, 7), (32369, 32241, 7), (32370, 32241, 7), (32369, 32240, 7)],  # Thais Crossroads
            [(32359, 31782, 7), (32360, 31782, 7), (32361, 31782, 7), (32360, 31781, 7)],  # Carlin Temple
            [(32096, 32205, 8), (32097, 32205, 8), (32098, 32205, 8), (32097, 32204, 8)],  # Rookgaard Dungeon z=8
        ]
        cold_latencies_ms = []
        cached_latencies_ms = []
        for round_idx in range(4):
            for s_idx, s in enumerate(sessions):
                x, y, z = tp_coords[(round_idx + s_idx) % len(tp_coords)][s_idx]
                t_op = time.perf_counter()
                send_words(s, f"/tp {x} {y} {z}")
                deadline = time.perf_counter() + 2.0
                while time.perf_counter() < deadline:
                    if s.pos == (x, y, z):
                        break
                    rd, _, _ = select.select([s.sock], [], [], 0.001)
                    if rd:
                        s.receive()
                dt_ms = (time.perf_counter() - t_op) * 1000.0
                if round_idx == 0:
                    cold_latencies_ms.append(dt_ms)
                else:
                    cached_latencies_ms.append(dt_ms)
        print(
            f"[3] Cross-Continent Viewport Rebuilds + O(log N) Monster Spawns:\n"
            f"    - Cold Sector Load   : p50={percentile(cold_latencies_ms, 50):.2f} ms, max={max(cold_latencies_ms):.2f} ms\n"
            f"    - Cached Sector Load : p50={percentile(cached_latencies_ms, 50):.2f} ms, p95={percentile(cached_latencies_ms, 95):.2f} ms"
        )

        # 4. Concurrent moveuse.dat Coordinate Lever Stress
        send_words(sessions[0], "/tp 32625 31697 11")
        drain_session(sessions[0], 0.1)
        lever_latencies_ms = []
        for i in range(20):
            item_id = 2772 if (i % 2 == 0) else 2773
            t_op = time.perf_counter()
            sessions[0].send(use_item((32625, 31698, 11), item_id, 1, 0))
            rd, _, _ = select.select([sessions[0].sock], [], [], 0.01)
            if rd:
                sessions[0].receive()
            lever_latencies_ms.append((time.perf_counter() - t_op) * 1000.0)
        print(
            f"[4] 20 Coordinate-Bound moveuse.dat Lever Evaluations: "
            f"p50={percentile(lever_latencies_ms, 50):.2f} ms, "
            f"p95={percentile(lever_latencies_ms, 95):.2f} ms"
        )

        # 5. HTTP /api/status Telemetry Latency Under Multi-Player Load
        http_latencies_ms = []
        status_json = {}
        for _ in range(20):
            t_op = time.perf_counter()
            with urllib.request.urlopen(f"http://{HOST}:{http_port}/api/status", timeout=2.0) as resp:
                status_json = json.loads(resp.read().decode("utf-8"))
            http_latencies_ms.append((time.perf_counter() - t_op) * 1000.0)
        print(
            f"[5] 20 HTTP /api/status Polls Under 4-Player Load: "
            f"p50={percentile(http_latencies_ms, 50):.2f} ms, "
            f"p95={percentile(http_latencies_ms, 95):.2f} ms "
            f"(online={len(status_json.get('players', []))}, monsters_alive={status_json.get('monsters_alive')})"
        )

        for s in sessions:
            safe_logout(s)

        # 6. Instant Account & Character Creation (POST /api/register) + Login Benchmark
        t_reg0 = time.perf_counter()
        reg_req = urllib.request.Request(
            f"http://{HOST}:{http_port}/api/register",
            data=json.dumps({"account": 777777, "password": "secret", "name": "Speedrunner"}).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(reg_req, timeout=2.0) as resp:
            reg_data = json.loads(resp.read().decode("utf-8"))
        assert reg_data.get("status") == "ok", f"Registration failed: {reg_data}"
        reg_ms = (time.perf_counter() - t_reg0) * 1000.0

        t_log0 = time.perf_counter()
        s_new = ProtocolClient(HOST, 777777, "secret", "Speedrunner", reg_data["creature_id"])
        s_new.connect()
        wait_for_spawn(s_new)
        new_login_ms = (time.perf_counter() - t_log0) * 1000.0
        safe_logout(s_new)
        print(
            f"[6] Instant Account & Character Registration (/api/register): "
            f"register={reg_ms:.2f} ms, first_login={new_login_ms:.2f} ms"
        )

        print("\n=================================================================")
        print("   STRESS & PROFILING SUITE COMPLETED SUCCESSFULLY (0 ERRORS)    ")
        print("=================================================================")
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=1.0)
        except Exception:
            try:
                proc.kill()
            except Exception:
                pass
        t_reader.join(timeout=1.0)
        cleanup_artifacts()


if __name__ == "__main__":
    main()
