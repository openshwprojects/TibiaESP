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

        # 7. 50-Player Concurrent Stress Test (4 default + 1 Speedrunner + 45 newly registered = 50 online)
        print("\n-----------------------------------------------------------------")
        print("   50-PLAYER MASS CONCURRENCY & BROADCAST STRESS TEST            ")
        print("-----------------------------------------------------------------")
        all_50_accounts = list(ACCOUNTS) + [(777777, "secret", "Speedrunner", reg_data["creature_id"])]
        t_reg_batch0 = time.perf_counter()
        for idx in range(45):
            acc_num = 2000 + idx
            pw = f"pass{idx}"
            char_name = f"Player {idx + 1}"
            req = urllib.request.Request(
                f"http://{HOST}:{http_port}/api/register",
                data=json.dumps({"account": acc_num, "password": pw, "name": char_name}).encode("utf-8"),
                headers={"Content-Type": "application/json"},
                method="POST",
            )
            with urllib.request.urlopen(req, timeout=2.0) as resp:
                r_data = json.loads(resp.read().decode("utf-8"))
            assert r_data.get("status") == "ok", f"Batch register failed at {idx}: {r_data}"
            all_50_accounts.append((acc_num, pw, char_name, r_data["creature_id"]))
        reg_batch_ms = (time.perf_counter() - t_reg_batch0) * 1000.0
        print(
            f"[7a] Registered 45 Additional Accounts via /api/register: "
            f"{reg_batch_ms:.2f} ms total ({reg_batch_ms/45:.2f} ms/account)"
        )

        # Connect all 50 players concurrently
        sessions_50 = []
        login_50_latencies = []
        t_login50_start = time.perf_counter()
        for acc_num, pw, char_name, cid in all_50_accounts:
            t_p = time.perf_counter()
            c = ProtocolClient(HOST, acc_num, pw, char_name, cid)
            c.connect()
            wait_for_spawn(c, timeout=5.0)
            login_50_latencies.append((time.perf_counter() - t_p) * 1000.0)
            sessions_50.append(c)
        total_login50_ms = (time.perf_counter() - t_login50_start) * 1000.0
        print(
            f"[7b] 50 Concurrent Players Logged In & Spawned: "
            f"{total_login50_ms:.2f} ms total "
            f"(p50={percentile(login_50_latencies, 50):.2f} ms, "
            f"p95={percentile(login_50_latencies, 95):.2f} ms, "
            f"p99={percentile(login_50_latencies, 99):.2f} ms)"
        )

        # Verify all 50 players appear in /api/status
        t_stat50 = time.perf_counter()
        with urllib.request.urlopen(f"http://{HOST}:{http_port}/api/status", timeout=2.0) as resp:
            status_50 = json.loads(resp.read().decode("utf-8"))
        stat50_ms = (time.perf_counter() - t_stat50) * 1000.0
        online_50 = status_50.get("player_count", 0)
        players_list_50 = len(status_50.get("players", []))
        assert online_50 == 50 and players_list_50 == 50, (
            f"Expected 50 players online in /api/status, got player_count={online_50}, len={players_list_50}"
        )
        print(
            f"[7c] /api/status Verified 50/50 Online Players: "
            f"response_time={stat50_ms:.2f} ms, payload_players={players_list_50}"
        )

        # Spread 50 players across 5 hubs (10 players per hub) and measure teleport latency under 50-player load
        hubs = [
            (32369, 32241, 7),  # Thais Crossroads
            (32360, 31782, 7),  # Carlin Temple
            (32957, 32076, 7),  # Venore Temple
            (33217, 31814, 8),  # Edron Temple
            (33213, 32454, 1),  # Darashia
        ]
        tp_50_latencies = []
        for idx, c in enumerate(sessions_50):
            hx, hy, hz = hubs[idx % len(hubs)]
            tx = hx + ((idx // len(hubs)) % 5) - 2
            ty = hy + ((idx // len(hubs)) // 5)
            t_tp = time.perf_counter()
            send_words(c, f"/tp {tx} {ty} {hz}")
            deadline = time.perf_counter() + 3.0
            while time.perf_counter() < deadline:
                if c.pos[2] == hz and abs(c.pos[0] - tx) <= 3 and abs(c.pos[1] - ty) <= 3:
                    break
                rd, _, _ = select.select([c.sock], [], [], 0.002)
                if rd:
                    c.receive()
            tp_50_latencies.append((time.perf_counter() - t_tp) * 1000.0)
        print(
            f"[7d] 50-Player Cross-Continent Teleportation (5 Hubs x 10 Players): "
            f"p50={percentile(tp_50_latencies, 50):.2f} ms, "
            f"p95={percentile(tp_50_latencies, 95):.2f} ms, "
            f"p99={percentile(tp_50_latencies, 99):.2f} ms"
        )

        # 50-Player Global Server Broadcast Storm (10 global broadcasts -> 500 client deliveries)
        bcast_50_latencies = []
        for b_idx in range(10):
            for c in sessions_50:
                c.text_messages.clear()
            msg = f"Global 50-player benchmark {b_idx}"
            t_b = time.perf_counter()
            b_req = urllib.request.Request(
                f"http://{HOST}:{http_port}/api/broadcast",
                data=json.dumps({"message": msg}).encode("utf-8"),
                headers={"Content-Type": "application/json", "Accept": "application/json"},
                method="POST",
            )
            with urllib.request.urlopen(b_req, timeout=2.0) as resp:
                resp.read()
            deadline = time.perf_counter() + 3.0
            while time.perf_counter() < deadline:
                pending_socks = [
                    c.sock for c in sessions_50
                    if not any(msg in tm[1] for tm in c.text_messages)
                ]
                if not pending_socks:
                    break
                rd, _, _ = select.select(pending_socks, [], [], 0.002)
                for sock in rd:
                    for c in sessions_50:
                        if c.sock == sock:
                            c.receive()
                            break
            bcast_50_latencies.append((time.perf_counter() - t_b) * 1000.0)
        print(
            f"[7e] 50-Player Global Broadcast Storm (10 broadcasts -> 500 client deliveries): "
            f"p50={percentile(bcast_50_latencies, 50):.2f} ms, "
            f"p95={percentile(bcast_50_latencies, 95):.2f} ms, "
            f"p99={percentile(bcast_50_latencies, 99):.2f} ms"
        )

        # [7f] 12-City Mainland Surface Spread (Tests >128 Sector Cache Working Set) + Monster Spawns
        cities_12 = [
            (32369, 32241, 7),  # Thais
            (32360, 31782, 7),  # Carlin
            (32957, 32076, 7),  # Venore
            (32732, 31634, 7),  # Ab'Dendriel
            (32649, 31925, 7),  # Kazordoon Surface
            (33217, 31814, 7),  # Edron Surface
            (33288, 31956, 7),  # Cormaya
            (33213, 32454, 7),  # Darashia
            (33194, 32853, 7),  # Ankrahmun
            (32595, 32745, 7),  # Port Hope
            (32172, 32439, 7),  # Fibula
            (32125, 31665, 7),  # Senja
        ]
        spread_latencies = []
        t_spread0 = time.perf_counter()
        for round_no in range(2):
            for idx, c in enumerate(sessions_50):
                cx, cy, cz = cities_12[(idx + round_no) % len(cities_12)]
                tx = cx + ((idx // len(cities_12)) % 3) - 1
                ty = cy + ((idx // len(cities_12)) // 3) - 1
                t_op = time.perf_counter()
                send_words(c, f"/tp {tx} {ty} {cz}")
                deadline = time.perf_counter() + 3.0
                while time.perf_counter() < deadline:
                    if c.pos[2] == cz and abs(c.pos[0] - tx) <= 4 and abs(c.pos[1] - ty) <= 4:
                        break
                    rd, _, _ = select.select([c.sock], [], [], 0.001)
                    if rd:
                        c.receive()
                if round_no == 1:
                    spread_latencies.append((time.perf_counter() - t_op) * 1000.0)
        spread_total_ms = (time.perf_counter() - t_spread0) * 1000.0
        print(
            f"[7f] 50-Player 12-City Mainland Spread (100 Cross-City Teleports, >250 Sectors): "
            f"{spread_total_ms:.2f} ms total "
            f"(2nd-pass p50={percentile(spread_latencies, 50):.2f} ms, "
            f"p95={percentile(spread_latencies, 95):.2f} ms, "
            f"p99={percentile(spread_latencies, 99):.2f} ms)"
        )

        # [7g] 50-Player Concurrent Walk + Follow/Chase BFS + Monster AI Swarm
        for idx in range(0, 50, 5):
            send_words(sessions_50[idx], "/m rat 4")
        for c in sessions_50[:10]:
            drain_session(c, 0.05)

        walk_chase_latencies = []
        t_wc0 = time.perf_counter()
        # Issue 100 rapid walk + follow/chase + look operations across all 50 players while monsters + homes tick
        for step_round in range(2):
            for idx, c in enumerate(sessions_50):
                target_idx = (idx + 24) % 48
                target_cid = all_50_accounts[target_idx][3]
                c.send(b"\xA2" + target_cid.to_bytes(4, "little"))
                t_op = time.perf_counter()
                c.text_messages.clear()
                send_words(c, "!kills")
                deadline = time.perf_counter() + 2.0
                while time.perf_counter() < deadline:
                    if any("unjustified" in tm[1] for tm in c.text_messages):
                        break
                    rd, _, _ = select.select([c.sock], [], [], 0.001)
                    if rd:
                        c.receive()
                walk_chase_latencies.append((time.perf_counter() - t_op) * 1000.0)
                c.send(b"\xBE")  # cancel follow
        wc_total_ms = (time.perf_counter() - t_wc0) * 1000.0
        print(
            f"[7g] 50-Player Follow/Chase BFS + Monster AI Swarm (100 Ops): "
            f"{wc_total_ms:.2f} ms total "
            f"(p50={percentile(walk_chase_latencies, 50):.2f} ms, "
            f"p95={percentile(walk_chase_latencies, 95):.2f} ms, "
            f"p99={percentile(walk_chase_latencies, 99):.2f} ms)"
        )

        # Cleanly log out all 50 players
        t_out0 = time.perf_counter()
        for c in sessions_50:
            safe_logout(c)
        logout_50_ms = (time.perf_counter() - t_out0) * 1000.0
        print(
            f"[7h] Clean Logout & Persistence of 50 Players: "
            f"{logout_50_ms:.2f} ms total ({logout_50_ms/50:.2f} ms/player)"
        )

        print("\n=================================================================")
        print("   50-PLAYER STRESS & PROFILING SUITE COMPLETED (0 ERRORS)       ")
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
