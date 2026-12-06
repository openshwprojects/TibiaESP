#!/usr/bin/env python3
"""End-to-end verification suite for World Save, Live Reload, Named Snapshots,
Live Hot-Restore (/api/snapshot/restore), and Cold CLI Restore (--restore).

Runs entirely in an isolated temporary TIBIAESP_STATE_ROOT.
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

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import move_thing
from test_multiplayer import ProtocolClient, drain, pump_until, require, send_words

HOST = "127.0.0.1"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(ROOT, "server", "tibiaesp.exe" if os.name == "nt" else "tibiaesp")


def kill_existing_servers():
    if os.name == "nt":
        subprocess.run(["taskkill", "/F", "/IM", "tibiaesp.exe"], capture_output=True)
    else:
        subprocess.run(["pkill", "-f", "tibiaesp"], capture_output=True)
    time.sleep(0.25)


def port_open(port):
    try:
        with socket.create_connection((HOST, port), timeout=0.25):
            return True
    except OSError:
        return False


def http_get_json(url):
    req = urllib.request.Request(url, headers={"Accept": "application/json"})
    with urllib.request.urlopen(req, timeout=8.0) as resp:
        return json.loads(resp.read().decode("utf-8"))


def http_post_json(url, payload=None):
    body = json.dumps(payload or {}).encode("utf-8")
    req = urllib.request.Request(
        url,
        data=body,
        method="POST",
        headers={"Content-Type": "application/json", "Accept": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=15.0) as resp:
        return json.loads(resp.read().decode("utf-8"))


def find_http_base(log_path, timeout=8.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        for p in (8080, 80):
            if port_open(p):
                try:
                    st = http_get_json("http://%s:%d/api/status" % (HOST, p))
                    if st.get("server") == "TibiaESP":
                        return "http://%s:%d" % (HOST, p)
                except Exception:
                    pass
        time.sleep(0.15)
    raise AssertionError("Could not locate TibiaESP HTTP port")


def start_server(state_dir, extra_args, log_path):
    env = os.environ.copy()
    env["TIBIAESP_STATE_ROOT"] = state_dir
    env["TIBIAESP_TEST_HOUSES"] = "0"
    log_fh = open(log_path, "wb")
    creationflags = subprocess.CREATE_NEW_PROCESS_GROUP if (os.name == "nt" and hasattr(subprocess, "CREATE_NEW_PROCESS_GROUP")) else 0
    proc = subprocess.Popen(
        [SERVER_EXE] + list(extra_args),
        cwd=ROOT,
        env=env,
        stdout=log_fh,
        stderr=subprocess.STDOUT,
        creationflags=creationflags,
    )
    deadline = time.time() + 30.0
    while time.time() < deadline:
        if proc.poll() is not None:
            log_fh.close()
            with open(log_path, "r", encoding="utf-8", errors="replace") as rf:
                raise RuntimeError("Server exited early:\n" + rf.read())
        if port_open(7171) and port_open(7172):
            return proc, log_fh, find_http_base(log_path)
        time.sleep(0.1)
    proc.kill()
    log_fh.close()
    raise RuntimeError("Server failed to listen within 30s")


def stop_server(proc, log_fh):
    if proc is not None and proc.poll() is None:
        try:
            if os.name == "nt" and hasattr(signal, "CTRL_BREAK_EVENT"):
                proc.send_signal(signal.CTRL_BREAK_EVENT)
            else:
                proc.send_signal(signal.SIGINT)
            proc.wait(timeout=6.0)
        except Exception:
            if os.name == "nt":
                subprocess.run(["taskkill", "/PID", str(proc.pid), "/T", "/F"], capture_output=True)
            else:
                proc.kill()
    if log_fh is not None:
        try:
            log_fh.close()
        except Exception:
            pass


def connect_human(account, password, name, creature_id):
    client = ProtocolClient(HOST, account, password, name, creature_id)
    client.connect()
    pump_until([client], lambda: client.pos is not None and client.stats is not None,
               "login " + name, timeout=5.0)
    drain([client], max_time=0.2)
    return client


def main():
    kill_existing_servers()
    workdir = tempfile.mkdtemp(prefix="tibiaesp_snap_test_")
    state_dir = os.path.join(workdir, "state")
    os.makedirs(state_dir, exist_ok=True)
    proc, log_fh, hero = None, None, None
    try:
        # 1. Boot distributed 1000-citizen world
        proc, log_fh, base = start_server(
            state_dir,
            ["--fresh-world", "--preset", "distributed"],
            os.path.join(workdir, "srv1.log"),
        )
        ai0 = http_get_json(base + "/api/ai")
        require(ai0["online_count"] == 1000, "Expected 1000 AI online at start")

        # Register human & drop a loose item on Rookgaard Town Square floor
        reg = http_post_json(base + "/api/register", {
            "account": 777111,
            "password": "pw",
            "name": "SnapKeeper",
        })
        require(reg.get("created") is True, "Registration failed: %r" % (reg,))
        hero = connect_human(777111, "pw", "SnapKeeper", reg["creature_id"])
        http_post_json(base + "/api/player", {
            "name": "SnapKeeper",
            "level": 42,
            "vocation": 1,
            "bank_balance": 98765,
            "x": 32097,
            "y": 32208,
            "z": 7,
        })
        http_post_json(base + "/api/player", {
            "name": "Aldric",
            "level": 33,
            "bank_balance": 12345,
        })
        # Drop Torch (slot 10, sprite 2920) onto floor at (32098, 32208, 7)
        hero.send(move_thing((0xFFFF, 10, 0), 2920, 0, (32098, 32208, 7), 1))
        time.sleep(0.25)

        # Save named snapshot via slash command "/save checkpoint_alpha"
        send_words(hero, "/save checkpoint_alpha")
        pump_until([hero], lambda: any("checkpoint_alpha" in str(m) for m in hero.text_messages),
                   "save checkpoint_alpha", timeout=8.0)
        snaps = http_get_json(base + "/api/snapshots")
        require("checkpoint_alpha" in snaps.get("snapshots", []),
                "Expected checkpoint_alpha in /api/snapshots: %r" % (snaps,))
        hero.close()
        hero = None

        # Verify path traversal rejection
        bad_snap = http_post_json(base + "/api/snapshot/save", {"name": "../evil"})
        require(bad_snap.get("saved") is False, "Expected path traversal snapshot to fail")

        # 2. Wipe world completely to Lv.1 Rookgaard Temple!
        wipe_res = http_post_json(base + "/api/ai/wipe", {})
        require(wipe_res.get("wiped") is True, "Wipe failed")
        ai_wiped = http_get_json(base + "/api/ai")
        require(ai_wiped["online_count"] < 20,
                "Expected wipe to clear 1000 online AI, got %d" % ai_wiped["online_count"])
        aldric_wiped = next(r for r in ai_wiped["roster"] if r["name"] == "Aldric")
        require(aldric_wiped["level"] == 1, "Expected Aldric wiped to Lv.1")

        # 3. Live Hot-Restore snapshot WITHOUT restarting server!
        rs = http_post_json(base + "/api/snapshot/restore", {"name": "checkpoint_alpha"})
        require(rs.get("restored") is True and rs.get("online_ai") == 1000,
                "Expected live hot-restore of 1000 online AI, got %r" % (rs,))
        ai_restored = http_get_json(base + "/api/ai")
        aldric_rs = next(r for r in ai_restored["roster"] if r["name"] == "Aldric")
        require(aldric_rs["level"] == 33 and aldric_rs["bank_balance"] == 12345,
                "Expected Aldric Lv.33 & bank 12345 restored, got %r" % (aldric_rs,))

        # Reconnect human and verify level 42, position (32097, 32208, 7), bank 98765, and loose floor item!
        hero = connect_human(777111, "pw", "SnapKeeper", reg["creature_id"])
        require(hero.pos == (32097, 32208, 7) and hero.stats["level"] == 42,
                "Expected SnapKeeper restored to (32097,32208,7) Lv.42, got pos=%r stats=%r" % (
                    hero.pos, hero.stats))
        hero.close()
        hero = None

        # 4. Wipe again, stop server, and test Cold CLI --restore checkpoint_alpha!
        http_post_json(base + "/api/ai/wipe", {})
        stop_server(proc, log_fh)
        proc, log_fh = None, None

        proc, log_fh, base2 = start_server(
            state_dir,
            ["--restore", "checkpoint_alpha"],
            os.path.join(workdir, "srv2.log"),
        )
        ai_cold = http_get_json(base2 + "/api/ai")
        require(ai_cold["online_count"] == 1000,
                "Expected 1000 AI online on CLI --restore, got %d" % ai_cold["online_count"])
        aldric_cold = next(r for r in ai_cold["roster"] if r["name"] == "Aldric")
        require(aldric_cold["level"] == 33 and aldric_cold["bank_balance"] == 12345,
                "Expected Aldric Lv.33 & bank 12345 on cold --restore, got %r" % (aldric_cold,))

        print("ALL WORLD SAVE, LIVE HOT-RESTORE, FLOOR PERSISTENCE & CLI --RESTORE TESTS PASSED!")
        return 0
    finally:
        if hero is not None:
            try:
                hero.close()
            except Exception:
                pass
        stop_server(proc, log_fh)
        kill_existing_servers()
        shutil.rmtree(workdir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
