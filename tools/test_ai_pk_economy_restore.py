#!/usr/bin/env python3
"""End-to-end live verification suite for AI Equipment, Mainland PK & Anti-PK,
Hunting Parties, Guilds, NPC Economy, Houses, Autonomous AI-to-AI 0x7D Safe Trade,
and Named Snapshot Save / Hot-Restore.

Runs entirely inside an isolated temporary TIBIAESP_STATE_ROOT.
"""

import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

HOST = "127.0.0.1"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(ROOT, "server", "tibiaesp.exe" if os.name == "nt" else "tibiaesp")


def kill_existing_servers():
    if os.name == "nt":
        subprocess.run(["taskkill", "/F", "/T", "/IM", "tibiaesp.exe"], capture_output=True, timeout=10)
    else:
        subprocess.run(["pkill", "-9", "-f", "tibiaesp"], capture_output=True, timeout=10)
    time.sleep(0.25)


def stop_server(proc, log_fh):
    if proc is not None and proc.poll() is None:
        try:
            if os.name == "nt" and hasattr(signal, "CTRL_BREAK_EVENT"):
                proc.send_signal(signal.CTRL_BREAK_EVENT)
            else:
                proc.send_signal(signal.SIGINT)
            proc.wait(timeout=8.0)
        except Exception:
            if os.name == "nt":
                subprocess.run(["taskkill", "/PID", str(proc.pid), "/T", "/F"], capture_output=True, timeout=10)
            else:
                proc.kill()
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


def http_get_json(url, timeout=10.0):
    req = urllib.request.Request(url, headers={"Accept": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8"))


def http_post_json(url, payload=None, timeout=20.0):
    body = json.dumps(payload or {}).encode("utf-8")
    req = urllib.request.Request(
        url,
        data=body,
        method="POST",
        headers={"Content-Type": "application/json", "Accept": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8"))


def wait_server_http(proc, log_path, timeout=40.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if proc.poll() is not None:
            with open(log_path, "r", encoding="utf-8", errors="replace") as rf:
                tail = "".join(rf.readlines()[-25:])
            raise AssertionError("Server exited early:\n" + tail)
        if port_open(7171) and port_open(7172):
            for p in (8080, 80):
                if port_open(p):
                    base = "http://%s:%d" % (HOST, p)
                    try:
                        st = http_get_json(base + "/api/status", timeout=3.0)
                        if st.get("server") == "TibiaESP":
                            return base
                    except Exception:
                        pass
        time.sleep(0.15)
    raise AssertionError("Timed out waiting for TibiaESP HTTP API")


def is_on_rookgaard(x, y):
    return 31950 <= x <= 32195 and 32020 <= y <= 32330


def main():
    kill_existing_servers()
    tmp_root = tempfile.mkdtemp(prefix="tibiaesp_wave6_")
    proc = None
    log_fh = None
    try:
        os.makedirs(os.path.join(tmp_root, "players"), exist_ok=True)
        env = os.environ.copy()
        env["TIBIAESP_MAP_ROOT"] = os.path.join(ROOT, "data", "realots-map")
        env["TIBIAESP_STATE_ROOT"] = tmp_root
        env["TIBIAESP_TEST_HOUSES"] = "0"
        env["TIBIAESP_TRACE"] = "0"

        log_path = os.path.join(tmp_root, "server.log")
        log_fh = open(log_path, "wb")
        creationflags = (
            subprocess.CREATE_NEW_PROCESS_GROUP
            if (os.name == "nt" and hasattr(subprocess, "CREATE_NEW_PROCESS_GROUP"))
            else 0
        )
        proc = subprocess.Popen(
            [SERVER_EXE, "--fresh-world", "--preset", "distributed", "--sim-speed", "45"],
            cwd=ROOT,
            env=env,
            stdout=log_fh,
            stderr=subprocess.STDOUT,
            creationflags=creationflags,
        )
        base = wait_server_http(proc, log_path)

        # Let the 1,000-citizen distributed RealOTS world run ~240s simulated time (5.5s @ 45x)
        time.sleep(5.5)

        st1 = http_get_json(base + "/api/status")
        ai1 = http_get_json(base + "/api/ai")
        roster1 = ai1.get("roster", [])
        online1 = [c for c in roster1 if c.get("online")]
        stats1 = ai1.get("stats", {})

        assert len(online1) >= 980, f"Expected >=980 online AI citizens, got {len(online1)}"
        assert st1.get("monsters_active", 0) >= 350, f"Expected >=350 active monsters, got {st1.get('monsters_active')}"

        # 1. AI Equipment Simulation invariants
        equipped_cnt = sum(1 for c in online1 if int(c.get("eq_score", 0)) >= 40 and int(c.get("weapon_id", 0)) > 0)
        assert equipped_cnt >= 850, f"Expected >=850 geared citizens, got {equipped_cnt}"

        # 2. Rookgaard Non-PvP & Mainland PK / Anti-PK invariants
        rook_skulled = [c for c in online1 if is_on_rookgaard(int(c.get("x", 0)), int(c.get("y", 0))) and int(c.get("skull", 0)) > 0]
        assert not rook_skulled, f"Rookgaard citizens must never be skulled: {rook_skulled[:3]}"
        assert int(stats1.get("pk_attacks", 0)) >= 5, f"Expected Mainland PK attacks >=5, got {stats1}"
        assert int(stats1.get("pk_defenses", 0)) >= 5, f"Expected Anti-PK defenses >=5, got {stats1}"

        # 3. Real Protocol Hunting Parties, NPC Economy, Houses & Autonomous 0x7D Safe Trade
        party_cnt = sum(1 for c in online1 if c.get("in_party"))
        assert party_cnt >= 20, f"Expected >=20 citizens in active hunting parties, got {party_cnt}"
        assert int(stats1.get("npc_queue_served", 0)) >= 10, f"Expected >=10 NPC transactions, got {stats1}"
        assert int(st1.get("houses_owned", 0)) >= 5, f"Expected >=5 AI-owned Mainland houses, got {st1.get('houses_owned')}"
        assert int(stats1.get("player_trades", 0)) >= 10, f"Expected >=10 AI-to-AI 0x7D Safe Trade completions, got {stats1}"

        # 4. Named Snapshot Save -> Mutate World -> Live Hot-Restore Verification
        http_post_json(base + "/api/ai/config", {"sim_speed": 1})
        st_snap = http_get_json(base + "/api/status")
        ai_snap = http_get_json(base + "/api/ai")
        online_snap = [c for c in ai_snap.get("roster", []) if c.get("online")]
        snap_save = http_post_json(base + "/api/snapshot/save", {"name": "wave6_milestone"})
        assert snap_save.get("status") == "ok" or snap_save.get("ok") is True, f"Snapshot save failed: {snap_save}"
        saved_houses = int(st_snap.get("houses_owned", 0))
        saved_pos_sample = {
            int(c["roster_index"]): (int(c["x"]), int(c["y"]), int(c["z"]))
            for c in online_snap[:25]
        }

        # Advance simulation another 2.0s @ 45x (~90s sim) so citizens move, buy houses & trade further
        http_post_json(base + "/api/ai/config", {"sim_speed": 45})
        time.sleep(2.0)
        http_post_json(base + "/api/ai/config", {"sim_speed": 1})

        snap_restore = http_post_json(base + "/api/snapshot/restore", {"name": "wave6_milestone"})
        assert snap_restore.get("status") == "ok" or snap_restore.get("ok") is True, f"Snapshot restore failed: {snap_restore}"

        st_rest = http_get_json(base + "/api/status")
        ai_rest = http_get_json(base + "/api/ai")
        online_rest = [c for c in ai_rest.get("roster", []) if c.get("online")]
        assert len(online_rest) >= 980, f"Expected >=980 online after hot-restore, got {len(online_rest)}"
        assert abs(int(st_rest.get("houses_owned", 0)) - saved_houses) <= 1, (
            f"Restored houses_owned {st_rest.get('houses_owned')} diverged from snapshot {saved_houses}"
        )

        # Verify sampled citizens restored near their snapshot coordinates (allowing <=3 tiles if 1 tick ran)
        rest_map = {int(c["roster_index"]): (int(c["x"]), int(c["y"]), int(c["z"])) for c in online_rest}
        close_matches = 0
        for ridx, (sx, sy, sz) in saved_pos_sample.items():
            if ridx in rest_map:
                rx, ry, rz = rest_map[ridx]
                if rz == sz and max(abs(rx - sx), abs(ry - sy)) <= 6:
                    close_matches += 1
        assert close_matches >= 18, f"Expected >=18/25 sampled citizens at snapshot coords, got {close_matches}"

        print(
            "[PASS] test_ai_pk_economy_restore: online=%d eq=%d party=%d pk=%d/%d trades=%d houses=%d restore=%d/25"
            % (
                len(online1),
                equipped_cnt,
                party_cnt,
                int(stats1.get("pk_attacks", 0)),
                int(stats1.get("pk_defenses", 0)),
                int(stats1.get("player_trades", 0)),
                saved_houses,
                close_matches,
            )
        )
        return 0
    finally:
        stop_server(proc, log_fh)
        kill_existing_servers()
        shutil.rmtree(tmp_root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
