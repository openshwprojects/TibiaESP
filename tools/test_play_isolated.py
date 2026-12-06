#!/usr/bin/env python3
"""Test /play and clean house maps on private ports without stopping a server."""

import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import uuid


ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "server"
SOURCES = """main.cpp miniz.c sha256.cpp perf.cpp save_queue.cpp accounts.cpp
player_store.cpp houses.cpp http_server.cpp spells.cpp fluids.cpp combat_model.cpp
monster_catalog.cpp npc_catalog.cpp login_protocol.cpp game_session.cpp inventory.cpp
world_map.cpp frame.cpp netmsg.cpp net.cpp rsa.cpp bignum.cpp xtea.cpp""".split()
PORTS = (17171, 17172, 18080)


def listening(port):
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=0.2):
            return True
    except OSError:
        return False


def main():
    for port in PORTS:
        if listening(port):
            raise RuntimeError("Private test port %d is already occupied" % port)
    work = Path(tempfile.gettempdir()) / ("tibiaesp-play-" + uuid.uuid4().hex)
    work.mkdir()
    print("Isolated build, state and logs: %s" % work, flush=True)
    compiler = shutil.which("g++")
    if not compiler:
        raise RuntimeError("g++ is required")
    build_env = os.environ.copy()
    build_env["PATH"] = str(Path(compiler).parent) + os.pathsep + build_env["PATH"]
    suffix = ".exe" if os.name == "nt" else ""
    candidate = SERVER / ("tibiaesp-next" + suffix)
    private_binary = work / ("tibiaesp-play-test" + suffix)
    override = work / "private_ports.h"
    override.write_text(
        '#include "%s"\n' % (SERVER / "config.h").as_posix()
        + "#undef LOGIN_PORT\n#define LOGIN_PORT 17171\n"
        + "#undef GAME_PORT\n#define GAME_PORT 17172\n"
        + "#undef HTTP_PORT\n#define HTTP_PORT 18080\n",
        encoding="ascii",
    )
    flags = [compiler, "-std=c++98", "-O2", "-Wall", "-Wextra", "-pedantic"]
    libraries = ["-lws2_32"] if os.name == "nt" else []
    for binary, extra in ((candidate, []), (private_binary, ["-include", str(override)])):
        print("Building %s" % binary, flush=True)
        subprocess.run(flags + extra + ["-o", str(binary)] + SOURCES + libraries,
                       cwd=SERVER, env=build_env, check=True)
    subprocess.run([str(candidate), "--selftest"], cwd=ROOT, env=build_env, check=True)
    from test_house_map import seed_legacy_house_items
    for map_name in ("realots-map", "espgard"):
        state = work / (map_name + "-state")
        state.mkdir()
        env = build_env.copy()
        env["TIBIAESP_MAP_ROOT"] = str(ROOT / "data" / map_name)
        env["TIBIAESP_STATE_ROOT"] = str(state)
        env["TIBIAESP_TRACE"] = "0"
        env["PYTHONUNBUFFERED"] = "1"
        env.pop("TIBIAESP_TEST_HOUSES", None)
        legacy_fixture = map_name == "realots-map"
        if legacy_fixture:
            seed_legacy_house_items(state)
        test_command = (
            "import sys; sys.path.insert(0, 'tools'); "
            "import test_game; test_game.GAME_PORT=17172; "
            "import test_multiplayer; test_multiplayer.GAME_PORT=17172; "
            "import test_house_map, test_play; "
            "assert test_house_map.run('127.0.0.1', %r) == 0; "
            "assert test_play.run('127.0.0.1') == 0; "
            "sys.exit(test_house_map.run('127.0.0.1', %r))"
        ) % (legacy_fixture, legacy_fixture)
        restart_command = (
            "import sys; sys.path.insert(0, 'tools'); "
            "import test_game; test_game.GAME_PORT=17172; "
            "import test_multiplayer; test_multiplayer.GAME_PORT=17172; "
            "import test_house_map; sys.exit(test_house_map.run('127.0.0.1', %r))"
        ) % legacy_fixture
        for phase, command in (("live", test_command), ("restart", restart_command)):
            log_path = work / (map_name + "-" + phase + "-server.log")
            print("Testing %s %s on port 17172" % (map_name, phase), flush=True)
            with log_path.open("wb") as log:
                proc = subprocess.Popen([str(private_binary)], cwd=ROOT, env=env,
                                        stdout=log, stderr=subprocess.STDOUT,
                                        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                try:
                    deadline = time.monotonic() + 45
                    while not all(listening(port) for port in PORTS[:2]):
                        if proc.poll() is not None:
                            raise RuntimeError("Test server exited; see %s" % log_path)
                        if time.monotonic() >= deadline:
                            raise RuntimeError("Test server did not boot; see %s" % log_path)
                        time.sleep(0.1)
                    subprocess.run([sys.executable, "-c", command], cwd=ROOT,
                                   env=env, check=True, timeout=600)
                finally:
                    if proc.poll() is None:
                        proc.terminate()
                        try:
                            proc.wait(timeout=10)
                        except subprocess.TimeoutExpired:
                            proc.kill()
                            proc.wait()
    print("PASS: both maps; production candidate: %s" % candidate, flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
