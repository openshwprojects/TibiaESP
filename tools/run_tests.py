#!/usr/bin/env python3
"""Run every TibiaESP regression suite against fresh server state.

Each live suite gets its own freshly started ``server/tibiaesp.exe`` whose
mutable state (accounts.dat, players/, owners.dat) lives in a throwaway
directory via ``TIBIAESP_STATE_ROOT``, so a leveled-up character from a
previous run or a manual play session can never make a suite fail.

    python tools/run_tests.py                 # everything
    python tools/run_tests.py test_batch10    # selected suites
    python tools/run_tests.py --list
    python tools/run_tests.py --build         # rebuild the server first

Suites that start their own server (``SELF``) inherit the same environment;
the real ``data/realots-map`` save files are backed up and restored around
the run because some of those suites delete them.
"""

import argparse
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
SERVER_DIR = os.path.join(ROOT, "server")
SERVER_EXE = os.path.join(SERVER_DIR, "tibiaesp.exe" if os.name == "nt" else "tibiaesp")
REAL_STATE = os.path.join(ROOT, "data", "realots-map")

# name -> (kind, extra argv). kind: LIVE = runner starts a server,
# SELF = suite starts its own server, OFFLINE = no server needed.
SUITES = [
    ("test_patch_client_ip", "OFFLINE", []),
    ("test_patch_client_mc", "OFFLINE", []),
    ("test_combat_model", "OFFLINE", []),
    ("test_corpse_decay", "OFFLINE", []),
    ("test_inventory_catalog", "OFFLINE", []),
    ("test_player_store", "OFFLINE", []),
    ("test_house_catalog", "OFFLINE", []),
    ("test_monster_catalog", "OFFLINE", []),
    ("test_npc_catalog", "OFFLINE", []),
    ("test_login", "LIVE", ["127.0.0.1"]),
    ("test_login_hardening", "LIVE", ["127.0.0.1"]),
    ("test_protocol_coverage", "LIVE", ["127.0.0.1"]),
    ("test_game", "LIVE", ["127.0.0.1"]),
    ("test_multiplayer", "LIVE", ["127.0.0.1"]),
    ("test_map_interactions", "LIVE", ["127.0.0.1"]),
    ("test_house_map", "LIVE", ["127.0.0.1"]),
    ("test_npc_world", "LIVE", ["127.0.0.1"]),
    ("test_npc_trade", "LIVE", ["127.0.0.1"]),
    ("test_natural_spawns", "LIVE", ["127.0.0.1"]),
    ("test_play", "LIVE", ["127.0.0.1"]),
    ("test_player_bots", "LIVE", ["127.0.0.1"]),
    ("test_slow_clients", "LIVE", ["127.0.0.1"]),
    ("test_new_features", "LIVE", ["127.0.0.1"]),
    ("test_latest_features", "LIVE", ["127.0.0.1"]),
    ("test_tasks_comprehensive", "LIVE", ["127.0.0.1"]),
    ("test_rings_and_amulets", "LIVE", ["127.0.0.1"]),
    ("test_status_conditions", "LIVE", ["127.0.0.1"]),
    ("test_monster_ai", "LIVE", ["127.0.0.1"]),
    ("test_pvp_party_vip", "LIVE", ["127.0.0.1"]),
    ("test_web_dashboard", "LIVE", ["127.0.0.1"]),
    ("test_batch1", "LIVE", ["127.0.0.1"]),
    ("test_batch2", "LIVE", ["127.0.0.1"]),
    ("test_batch3", "LIVE", ["127.0.0.1"]),
    ("test_batch4", "LIVE", ["127.0.0.1"]),
    ("test_batch5", "SELF", []),
    ("test_batch6", "SELF", []),
    ("test_batch7", "SELF", []),
    ("test_batch8", "LIVE", ["127.0.0.1"]),
    ("test_batch9", "LIVE", ["127.0.0.1"]),
    ("test_batch10", "LIVE", ["127.0.0.1"]),
    ("test_house_system", "SELF", []),
    ("test_player_persistence_live", "SELF", []),
    ("test_espgard", "SELF", []),
    ("test_espgard_world", "OFFLINE", []),
    ("test_rookgaard_ai", "SELF", []),
    ("test_world_save_restore", "SELF", []),
    ("test_ai_pk_economy_restore", "SELF", []),
]


def kill_servers():
    if os.name == "nt":
        subprocess.run(["taskkill", "/F", "/IM", "tibiaesp.exe"],
                       capture_output=True)
    else:
        subprocess.run(["pkill", "-f", "tibiaesp"], capture_output=True)
    time.sleep(0.3)


def port_open(port, host="127.0.0.1"):
    try:
        with socket.create_connection((host, port), timeout=0.3):
            return True
    except OSError:
        return False


def start_server(env, log_path):
    log = open(log_path, "wb")
    proc = subprocess.Popen([SERVER_EXE], cwd=ROOT, env=env, stdout=log,
                            stderr=subprocess.STDOUT)
    deadline = time.time() + 30
    while time.time() < deadline:
        if proc.poll() is not None:
            raise RuntimeError("server exited during boot, see %s" % log_path)
        if port_open(7172) and port_open(7171):
            return proc, log
        time.sleep(0.1)
    proc.kill()
    raise RuntimeError("server did not start listening, see %s" % log_path)


def build():
    cmd = ["cmd", "/c", os.path.join(SERVER_DIR, "build.bat")] if os.name == "nt" \
        else ["make", "-C", SERVER_DIR]
    print("building server ...", flush=True)
    result = subprocess.run(cmd, cwd=SERVER_DIR)
    if result.returncode != 0:
        sys.exit("build failed")


STATE_ARTIFACTS = (
    "players",
    "owners.dat",
    "accounts.dat",
    "house_items.dat",
    "world_floor.dat",
    "ai_world_state.dat",
    "snapshots",
    "deltas",
)


def backup_real_state(dest):
    for name in STATE_ARTIFACTS:
        src = os.path.join(REAL_STATE, name)
        if os.path.isdir(src):
            shutil.copytree(src, os.path.join(dest, name))
        elif os.path.isfile(src):
            shutil.copy2(src, os.path.join(dest, name))


def restore_real_state(src):
    for name in STATE_ARTIFACTS:
        saved = os.path.join(src, name)
        target = os.path.join(REAL_STATE, name)
        if os.path.isdir(target):
            shutil.rmtree(target, ignore_errors=True)
        elif os.path.isfile(target):
            os.remove(target)
        if os.path.isdir(saved):
            shutil.copytree(saved, target)
        elif os.path.isfile(saved):
            shutil.copy2(saved, target)


def run_suite(name, kind, extra, workdir, timeout):
    script = os.path.join(TOOLS, name + ".py")
    if not os.path.exists(script):
        return "MISSING", 0.0, ""
    state = os.path.join(workdir, name + "-state")
    os.makedirs(state, exist_ok=True)
    env = os.environ.copy()
    env["TIBIAESP_STATE_ROOT"] = state
    # These legacy suites deliberately exercise the synthetic house fixture.
    # It must never appear on a normal player's map.
    env["TIBIAESP_TEST_HOUSES"] = "1" if name in (
        "test_house_system", "test_batch6", "test_batch9") else "0"
    env["PYTHONUNBUFFERED"] = "1"
    server = None
    log = None
    kill_servers()
    t0 = time.time()
    try:
        if kind == "LIVE":
            server, log = start_server(env, os.path.join(workdir, name + "-server.log"))
        try:
            result = subprocess.run([sys.executable, script] + extra, cwd=ROOT,
                                    env=env, capture_output=True, timeout=timeout)
            out = (result.stdout + result.stderr).decode("utf-8", "replace")
            status = "PASS" if result.returncode == 0 else "FAIL"
        except subprocess.TimeoutExpired as exc:
            out = ((exc.stdout or b"") + (exc.stderr or b"")).decode("utf-8", "replace")
            status = "TIMEOUT"
    except RuntimeError as exc:
        out = str(exc)
        status = "ERROR"
    finally:
        if server is not None:
            server.kill()
            server.wait()
        if log is not None:
            log.close()
        kill_servers()
    return status, time.time() - t0, out


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("suites", nargs="*", help="suite names (default: all)")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("--verbose", "-v", action="store_true",
                        help="print the full output of failing suites")
    args = parser.parse_args()

    if args.list:
        for name, kind, _ in SUITES:
            print("%-30s %s" % (name, kind))
        return 0
    if args.build:
        build()

    wanted = [s for s in SUITES if not args.suites or s[0] in args.suites]
    unknown = set(args.suites) - set(s[0] for s in SUITES)
    if unknown:
        sys.exit("unknown suites: %s" % ", ".join(sorted(unknown)))

    workdir = tempfile.mkdtemp(prefix="tibiaesp-tests-")
    backup = os.path.join(workdir, "real-state-backup")
    os.makedirs(backup)
    backup_real_state(backup)
    results = []
    try:
        for name, kind, extra in wanted:
            print("%-30s ..." % name, end=" ", flush=True)
            status, elapsed, out = run_suite(name, kind, extra, workdir, args.timeout)
            results.append((name, status, elapsed))
            print("%-7s %6.1fs" % (status, elapsed), flush=True)
            if status != "PASS":
                lines = out.strip().splitlines()
                shown = lines if args.verbose else lines[-12:]
                for line in shown:
                    print("    | " + line)
                with open(os.path.join(workdir, name + ".out"), "w",
                          encoding="utf-8") as fh:
                    fh.write(out)
    finally:
        restore_real_state(backup)

    passed = sum(1 for _, s, _ in results if s == "PASS")
    print("\n%d/%d suites passed (logs in %s)" % (passed, len(results), workdir))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
