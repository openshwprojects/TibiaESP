#!/usr/bin/env python3
"""RealOTS Full-World Simulation Observer, 5-Minute Profiler & A/B Benchmark Suite.

Supports:
  1. Single-run observation & profiling (`--mode observe`, e.g. 300s 1000-bot RealOTS run)
  2. Head-to-head A/B testing (`--mode ab --exe-a <A.exe> --exe-b <B.exe>`)
  3. Live Save / Load / Restore verification (`--verify-save-restore`)

All runs execute in isolated temporary TIBIAESP_STATE_ROOT directories so user
save folders are never modified unless `--state-dir` is explicitly passed.
"""

import argparse
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_EXE = os.path.join(ROOT, "server", "tibiaesp.exe" if os.name == "nt" else "tibiaesp")
TEMPLATE_DIR = os.path.join(ROOT, "saves", "lived_in_world_template")
HOST = "127.0.0.1"


def kill_all_tibiaesp():
    if os.name == "nt":
        subprocess.run(
            ["taskkill", "/F", "/T", "/IM", "tibiaesp*.exe"],
            capture_output=True,
            timeout=10,
        )
        subprocess.run(
            ["taskkill", "/F", "/T", "/IM", "tibiaesp.exe"],
            capture_output=True,
            timeout=10,
        )
    else:
        subprocess.run(["pkill", "-9", "-f", "tibiaesp"], capture_output=True, timeout=10)
    time.sleep(0.25)


def kill_proc_tree(proc):
    if proc is None or proc.poll() is not None:
        return
    if os.name == "nt":
        subprocess.run(
            ["taskkill", "/PID", str(proc.pid), "/T", "/F"],
            capture_output=True,
            timeout=10,
        )
    else:
        proc.kill()
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        pass


def stop_gracefully(proc, log_fh=None):
    if proc is not None and proc.poll() is None:
        try:
            if os.name == "nt" and hasattr(signal, "CTRL_BREAK_EVENT"):
                proc.send_signal(signal.CTRL_BREAK_EVENT)
            else:
                proc.send_signal(signal.SIGINT)
            proc.wait(timeout=8.0)
        except Exception:
            kill_proc_tree(proc)
    if log_fh is not None:
        try:
            log_fh.close()
        except Exception:
            pass


def port_open(port):
    try:
        with socket.create_connection((HOST, port), timeout=0.25):
            return True
    except OSError:
        return False


def http_get_text(base_url, path, timeout=8.0):
    req = urllib.request.Request(
        base_url + path,
        headers={"User-Agent": "TibiaESP-WorldBench/1.0", "Accept": "text/plain"},
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read().decode("utf-8", errors="replace")


def http_get_json(base_url, path, timeout=10.0):
    req = urllib.request.Request(
        base_url + path,
        headers={"User-Agent": "TibiaESP-WorldBench/1.0", "Accept": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8", errors="replace"))


def http_post_json(base_url, path, payload=None, timeout=12.0):
    data = json.dumps(payload or {}).encode("utf-8")
    req = urllib.request.Request(
        base_url + path,
        data=data,
        headers={
            "User-Agent": "TibiaESP-WorldBench/1.0",
            "Content-Type": "application/json",
            "Accept": "application/json",
        },
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8", errors="replace"))


def wait_server_ready(proc, log_path, timeout=45.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if proc.poll() is not None:
            tail = ""
            if os.path.isfile(log_path):
                with open(log_path, "r", encoding="utf-8", errors="replace") as fh:
                    tail = "".join(fh.readlines()[-25:])
            raise RuntimeError(f"Server exited early (code {proc.returncode}):\n{tail}")
        if port_open(7171) and port_open(7172):
            for p in (8080, 80):
                if port_open(p):
                    base = f"http://{HOST}:{p}"
                    try:
                        st = http_get_json(base, "/api/status", timeout=2.5)
                        if st.get("server") == "TibiaESP":
                            return base
                    except Exception:
                        pass
        time.sleep(0.15)
    raise RuntimeError("Server failed to become ready on 7171/7172/HTTP within %.1fs" % timeout)


def parse_perf_report(text):
    out = {
        "window_s": 0.0,
        "frames": 0,
        "kb_sent": 0,
        "sections": {},
        "bfs_calls": 0,
        "bfs_nodes": 0,
        "bfs_nodes_per_call": 0.0,
        "bfs_found": 0,
        "bfs_failed": 0,
        "perception_scans": 0,
        "perception_candidates": 0,
        "perception_cand_per_scan": 0.0,
        "raw": text,
    }
    hdr = re.search(r"perf over ([0-9.]+) s:\s+(\d+) frames,\s+(\d+) KB sent", text)
    if hdr:
        out["window_s"] = float(hdr.group(1))
        out["frames"] = int(hdr.group(2))
        out["kb_sent"] = int(hdr.group(3))

    sec_re = re.compile(
        r"^(.{18})\s+(\d+)\s+([0-9.]+)\s+([0-9.]+)\s+(\d+)\s+([0-9.]+)%$",
        re.MULTILINE,
    )
    for m in sec_re.finditer(text):
        name = m.group(1).strip()
        out["sections"][name] = {
            "calls": int(m.group(2)),
            "total_ms": float(m.group(3)),
            "avg_us": float(m.group(4)),
            "max_us": int(m.group(5)),
            "cpu_pct": float(m.group(6)),
        }

    bfs_m = re.search(
        r"bot BFS:\s+(\d+) calls,\s+(\d+) nodes \(([0-9.]+)/call\),\s+(\d+) found,\s+(\d+) failed",
        text,
    )
    if bfs_m:
        out["bfs_calls"] = int(bfs_m.group(1))
        out["bfs_nodes"] = int(bfs_m.group(2))
        out["bfs_nodes_per_call"] = float(bfs_m.group(3))
        out["bfs_found"] = int(bfs_m.group(4))
        out["bfs_failed"] = int(bfs_m.group(5))

    perc_m = re.search(
        r"bot perception:\s+(\d+) scans,\s+(\d+) candidates \(([0-9.]+)/scan\)",
        text,
    )
    if perc_m:
        out["perception_scans"] = int(perc_m.group(1))
        out["perception_candidates"] = int(perc_m.group(2))
        out["perception_cand_per_scan"] = float(perc_m.group(3))

    return out


def summarize_roster(ai_json, status_json, prev_positions=None):
    roster = ai_json.get("roster", [])
    online = [r for r in roster if r.get("online")]
    goals = {}
    zones = {}
    vocs = {}
    floors = {}
    stalled = 0
    new_positions = {}

    for r in online:
        g = r.get("goal", "Unknown")
        goals[g] = goals.get(g, 0) + 1
        zname = r.get("zone", "Unknown")
        zones[zname] = zones.get(zname, 0) + 1
        voc = r.get("vocation", "None")
        vocs[voc] = vocs.get(voc, 0) + 1
        fz = str(r.get("z", 7))
        floors[fz] = floors.get(fz, 0) + 1
        pos = (r.get("x", 0), r.get("y", 0), r.get("z", 7))
        idx = r.get("roster_index")
        new_positions[idx] = pos
        if prev_positions and idx in prev_positions:
            if prev_positions[idx] == pos and g in ("Hunt EXP", "Hunt Food", "Heal @ Temple", "Heal @ Cipfried", "Sell / Shop"):
                if r.get("queue_pos", 0) == 0 and "Fighting" not in r.get("status_text", "") and "Kiting" not in r.get("status_text", "") and "Resting" not in r.get("status_text", ""):
                    stalled += 1

    total_levels = sum(int(r.get("level", 1)) for r in roster)
    total_wealth = sum(int(r.get("gold", 0)) + int(r.get("bank_balance", 0)) for r in roster)
    total_eq_score = sum(int(r.get("eq_score", 0)) for r in roster)
    skulled_online = sum(1 for r in online if int(r.get("skull", 0)) > 0)
    party_online = sum(1 for r in online if r.get("in_party"))

    top_zones = sorted(zones.items(), key=lambda kv: (-kv[1], kv[0]))[:12]

    return {
        "online_count": len(online),
        "monsters_active": status_json.get("monsters_active", 0),
        "houses_owned": status_json.get("houses_owned", 0),
        "uptime_seconds": status_json.get("uptime_seconds", 0),
        "total_levels_sum": total_levels,
        "total_wealth_gp": total_wealth,
        "total_eq_score": total_eq_score,
        "skulled_online": skulled_online,
        "party_online": party_online,
        "stalled_movers": stalled,
        "goals": goals,
        "vocations_online": vocs,
        "floors_online": floors,
        "top_zones": dict(top_zones),
        "stats": ai_json.get("stats", {}),
    }, new_positions


def run_single(exe_path, state_dir, boot_mode, target_online, seconds, sim_speed,
               sample_every, verify_save_restore, label="run"):
    kill_all_tibiaesp()
    os.makedirs(os.path.join(state_dir, "players"), exist_ok=True)
    if boot_mode == "template" and os.path.isdir(TEMPLATE_DIR):
        shutil.rmtree(state_dir, ignore_errors=True)
        shutil.copytree(TEMPLATE_DIR, state_dir)

    env = os.environ.copy()
    env["TIBIAESP_MAP_ROOT"] = os.path.join(ROOT, "data", "realots-map")
    env["TIBIAESP_STATE_ROOT"] = state_dir
    env["TIBIAESP_TEST_HOUSES"] = "0"
    env["TIBIAESP_TRACE"] = "0"

    boot_args = []
    if boot_mode == "distributed":
        boot_args = ["--fresh-world", "--preset", "distributed"]
    elif boot_mode == "fresh":
        boot_args = ["--fresh-world"]
    else:
        boot_args = ["--ai-world"]
    if sim_speed > 1:
        boot_args += ["--sim-speed", str(sim_speed)]

    log_path = os.path.join(state_dir, f"{label}_server.log")
    log_fh = open(log_path, "wb")
    creationflags = subprocess.CREATE_NEW_PROCESS_GROUP if (os.name == "nt" and hasattr(subprocess, "CREATE_NEW_PROCESS_GROUP")) else 0

    proc = subprocess.Popen(
        [exe_path] + boot_args,
        cwd=ROOT,
        env=env,
        stdout=log_fh,
        stderr=subprocess.STDOUT,
        creationflags=creationflags,
    )

    samples = []
    save_restore_report = None
    try:
        t_boot0 = time.monotonic()
        base_url = wait_server_ready(proc, log_path, timeout=45.0)
        boot_ms = (time.monotonic() - t_boot0) * 1000.0

        if target_online is not None:
            http_post_json(base_url, "/api/ai/config", {
                "enabled": 1,
                "target_online": target_online,
                "sim_speed": sim_speed,
            })

        # Short 1.0s settle, capture initial snapshot, then reset perf window
        time.sleep(1.0)
        init_status = http_get_json(base_url, "/api/status")
        init_ai = http_get_json(base_url, "/api/ai")
        init_summary, prev_pos = summarize_roster(init_ai, init_status)

        http_get_text(base_url, "/api/perf?reset=1")
        t_start = time.monotonic()
        t_end = t_start + seconds
        next_sample = t_start + sample_every if sample_every > 0 else t_end + 9999.0

        while True:
            now = time.monotonic()
            if now >= t_end:
                break
            if proc.poll() is not None:
                raise RuntimeError(f"Server crashed mid-simulation (exit {proc.returncode})!")
            if now >= next_sample and (t_end - now) >= 1.5:
                st_j = http_get_json(base_url, "/api/status")
                ai_j = http_get_json(base_url, "/api/ai")
                snap, prev_pos = summarize_roster(ai_j, st_j, prev_pos)
                snap["elapsed_wall_s"] = round(now - t_start, 1)
                samples.append(snap)
                next_sample = now + sample_every
            sleep_for = min(0.25, max(0.01, t_end - time.monotonic()))
            time.sleep(sleep_for)

        # Capture perf immediately BEFORE final /api/ai JSON dump so HTTP serialization doesn't skew perf
        perf_raw = http_get_text(base_url, "/api/perf")
        perf_data = parse_perf_report(perf_raw)

        final_status = http_get_json(base_url, "/api/status")
        final_ai = http_get_json(base_url, "/api/ai")
        final_summary, _ = summarize_roster(final_ai, final_status, prev_pos)

        if verify_save_restore:
            t_sv0 = time.monotonic()
            sv_res = http_post_json(base_url, "/api/save")
            sv_ms = (time.monotonic() - t_sv0) * 1000.0
            pre_online = final_summary["online_count"]
            pre_levels = final_summary["total_levels_sum"]
            pre_wealth = final_summary["total_wealth_gp"]
            pre_sample_chars = {
                r["name"]: (r["level"], r["vocation"], r["x"], r["y"], r["z"], r["gold"] + r["bank_balance"])
                for r in final_ai.get("roster", [])[:25]
            }

            stop_gracefully(proc, log_fh)
            proc, log_fh = None, None

            log2_path = os.path.join(state_dir, f"{label}_restore.log")
            log_fh = open(log2_path, "wb")
            t_rs0 = time.monotonic()
            proc = subprocess.Popen(
                [exe_path, "--ai-world"],
                cwd=ROOT,
                env=env,
                stdout=log_fh,
                stderr=subprocess.STDOUT,
                creationflags=creationflags,
            )
            base2 = wait_server_ready(proc, log2_path, timeout=45.0)
            rs_ms = (time.monotonic() - t_rs0) * 1000.0
            time.sleep(0.5)
            post_status = http_get_json(base2, "/api/status")
            post_ai = http_get_json(base2, "/api/ai")
            post_summary, _ = summarize_roster(post_ai, post_status)

            matched_chars = 0
            for r in post_ai.get("roster", [])[:25]:
                nm = r["name"]
                if nm in pre_sample_chars:
                    got = (r["level"], r["vocation"], r["x"], r["y"], r["z"], r["gold"] + r["bank_balance"])
                    if got[:2] == pre_sample_chars[nm][:2]:
                        matched_chars += 1

            save_restore_report = {
                "saved_players": sv_res.get("saved_players", 0),
                "save_ms": round(sv_ms, 1),
                "restore_boot_ms": round(rs_ms, 1),
                "pre_online": pre_online,
                "post_online_immediate": post_summary["online_count"],
                "pre_levels_sum": pre_levels,
                "post_levels_sum": post_summary["total_levels_sum"],
                "pre_wealth_gp": pre_wealth,
                "post_wealth_gp": post_summary["total_wealth_gp"],
                "matched_sample_25": matched_chars,
            }

        return {
            "label": label,
            "exe": exe_path,
            "boot_mode": boot_mode,
            "boot_ms": round(boot_ms, 1),
            "wall_seconds": seconds,
            "sim_speed": sim_speed,
            "initial": init_summary,
            "final": final_summary,
            "deltas": {
                "levels_gained": final_summary["total_levels_sum"] - init_summary["total_levels_sum"],
                "wealth_delta_gp": final_summary["total_wealth_gp"] - init_summary["total_wealth_gp"],
                "eq_score_delta": final_summary["total_eq_score"] - init_summary["total_eq_score"],
                "sim_seconds_elapsed": final_summary["uptime_seconds"] - init_summary["uptime_seconds"],
            },
            "samples": samples,
            "perf": perf_data,
            "save_restore": save_restore_report,
        }
    finally:
        stop_gracefully(proc, log_fh)
        kill_all_tibiaesp()


def print_single_summary(res):
    p = res["perf"]
    fin = res["final"]
    st = fin.get("stats", {})
    print(f"=== [{res['label']}] boot={res['boot_mode']} ({res['boot_ms']:.0f}ms) | wall={p['window_s']:.1f}s | sim_speed={res['sim_speed']}x (sim_dt={res['deltas']['sim_seconds_elapsed']}s) ===")
    print(f"Online AI: {fin['online_count']} | Active Monsters: {fin['monsters_active']} | Houses Owned: {fin['houses_owned']} | Stalled Movers: {fin['stalled_movers']}")
    print(f"Levels Sum: {res['initial']['total_levels_sum']} -> {fin['total_levels_sum']} ({res['deltas']['levels_gained']:+d}) | Total Wealth: {fin['total_wealth_gp']} gp ({res['deltas']['wealth_delta_gp']:+d} gp)")
    print(f"Goals: {json.dumps(fin['goals'], sort_keys=True)}")
    print(f"Top Zones: {json.dumps(fin['top_zones'])}")
    print(f"AI Telemetry: {json.dumps(st, sort_keys=True)}")
    if res["save_restore"]:
        print(f"Save/Restore: {json.dumps(res['save_restore'])}")
    print("--- PERF REPORT ---")
    print(p["raw"].rstrip())


def print_ab_comparison(res_a, res_b):
    pa, pb = res_a["perf"], res_b["perf"]
    print("\n================ HEAD-TO-HEAD A/B BENCHMARK ================")
    print(f"  A: {res_a['exe']} (window {pa['window_s']:.1f}s @ {res_a['sim_speed']}x)")
    print(f"  B: {res_b['exe']} (window {pb['window_s']:.1f}s @ {res_b['sim_speed']}x)")
    print("------------------------------------------------------------")
    print(f"{'Metric / Section':<24} {'A':>12} {'B':>12} {'Delta':>12}")
    print("-" * 62)

    key_secs = [
        "loop round", "world tick", "monster AI", "pathfinding",
        "session ticks", "player bot AI", "bot pathfinding",
        "ai:meta_goal", "ai:perception", "ai:floor_scan", "ai:loot_equip",
        "ai:rook_nav", "ai:rook_bfs", "ai:ml_nav", "ai:npc_shop",
        "ai:chat_social", "ai:director_tick", "sess:walk_step", "sess:combat",
        "world:bcast_move", "world:creat_find", "world:tile_walk",
        "world:mon_spawn", "world:floor_tick",
    ]
    for sec in key_secs:
        sa = pa["sections"].get(sec)
        sb = pb["sections"].get(sec)
        if not sa and not sb:
            continue
        ca = sa["cpu_pct"] if sa else 0.0
        cb = sb["cpu_pct"] if sb else 0.0
        diff = cb - ca
        pct = f"{(diff / ca * 100.0):+.1f}%" if ca > 0.005 else f"{diff:+.2f}pp"
        print(f"{sec + ' cpu%':<24} {ca:>11.2f}% {cb:>11.2f}% {pct:>12}")
        ua = sa["avg_us"] if sa else 0.0
        ub = sb["avg_us"] if sb else 0.0
        if ua >= 1.0 or ub >= 1.0:
            udiff = ((ub - ua) / ua * 100.0) if ua > 0.01 else 0.0
            print(f"{'  avg_us':<24} {ua:>11.1f}u {ub:>11.1f}u {udiff:>+11.1f}%")

    print("-" * 62)
    for label, va, vb in [
        ("BFS calls", pa["bfs_calls"], pb["bfs_calls"]),
        ("BFS nodes", pa["bfs_nodes"], pb["bfs_nodes"]),
        ("BFS failed", pa["bfs_failed"], pb["bfs_failed"]),
        ("Perception scans", pa["perception_scans"], pb["perception_scans"]),
        ("Perception cands", pa["perception_candidates"], pb["perception_candidates"]),
        ("Levels gained", res_a["deltas"]["levels_gained"], res_b["deltas"]["levels_gained"]),
        ("Wealth delta (gp)", res_a["deltas"]["wealth_delta_gp"], res_b["deltas"]["wealth_delta_gp"]),
        ("Player trades", res_a["final"]["stats"].get("player_trades", 0), res_b["final"]["stats"].get("player_trades", 0)),
        ("Chat replies", res_a["final"]["stats"].get("chat_replies", 0), res_b["final"]["stats"].get("chat_replies", 0)),
        ("NPC served", res_a["final"]["stats"].get("npc_queue_served", 0), res_b["final"]["stats"].get("npc_queue_served", 0)),
        ("Stalled movers", res_a["final"]["stalled_movers"], res_b["final"]["stalled_movers"]),
    ]:
        d = vb - va
        print(f"{label:<24} {va:>12} {vb:>12} {d:>+12}")
    print("============================================================\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--mode", choices=("observe", "ab"), default="observe")
    ap.add_argument("--exe", default=DEFAULT_EXE, help="Server binary for observe mode")
    ap.add_argument("--exe-a", default=DEFAULT_EXE, help="Baseline A binary for ab mode")
    ap.add_argument("--exe-b", default=DEFAULT_EXE, help="Candidate B binary for ab mode")
    ap.add_argument("--boot", choices=("distributed", "template", "fresh"), default="distributed")
    ap.add_argument("--target-online", type=int, default=None)
    ap.add_argument("--seconds", type=float, default=30.0)
    ap.add_argument("--sim-speed", type=int, default=1)
    ap.add_argument("--sample-every", type=float, default=30.0)
    ap.add_argument("--verify-save-restore", action="store_true")
    ap.add_argument("--json-out", default=None)
    args = ap.parse_args()

    workdir = tempfile.mkdtemp(prefix="tibiaesp-world-bench-")
    try:
        if args.mode == "observe":
            res = run_single(
                args.exe,
                os.path.join(workdir, "obs"),
                args.boot,
                args.target_online,
                args.seconds,
                args.sim_speed,
                args.sample_every,
                args.verify_save_restore,
                label="observe",
            )
            print_single_summary(res)
            if args.json_out:
                with open(args.json_out, "w", encoding="utf-8") as fh:
                    json.dump(res, fh, indent=2)
        else:
            res_a = run_single(
                args.exe_a,
                os.path.join(workdir, "run_a"),
                args.boot,
                args.target_online,
                args.seconds,
                args.sim_speed,
                args.sample_every,
                args.verify_save_restore,
                label="A",
            )
            res_b = run_single(
                args.exe_b,
                os.path.join(workdir, "run_b"),
                args.boot,
                args.target_online,
                args.seconds,
                args.sim_speed,
                args.sample_every,
                args.verify_save_restore,
                label="B",
            )
            print_ab_comparison(res_a, res_b)
            if args.json_out:
                with open(args.json_out, "w", encoding="utf-8") as fh:
                    json.dump({"A": res_a, "B": res_b}, fh, indent=2)
        return 0
    finally:
        kill_all_tibiaesp()
        shutil.rmtree(workdir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
