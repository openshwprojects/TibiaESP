#!/usr/bin/env python3
"""Profile socketless player AI actors against an isolated local server.

The ordinary ``load_test.py`` measures real protocol clients.  This tool
instead logs in one controller, creates server-side ``/spawnbot`` or
``/botauto`` actors, drives an optional monster workload, and prints the
server's ``/api/perf`` report for only the measured interval.

Examples:

    python tools/profile_player_bots.py --bots 8 --seconds 30
    python tools/profile_player_bots.py --mode auto --bots 16 --seconds 60 \
        --combat-monsters 16 --combat-every 5
"""

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.request

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)

from run_tests import SERVER_EXE, build, port_open, start_server
from test_multiplayer import (
    ProtocolClient,
    TestFailure,
    pump_for,
    pump_until,
    send_words,
)


OPEN_SQUARE = (32097, 32219, 7)
PASSWORD = "profile"


class ProfileFailure(RuntimeError):
    pass


def http(path, body=None):
    data = json.dumps(body).encode("utf-8") if body is not None else None
    request = urllib.request.Request(
        "http://127.0.0.1:8080" + path,
        data=data,
        headers={"Content-Type": "application/json", "Accept": "text/plain"},
    )
    with urllib.request.urlopen(request, timeout=10) as response:
        return response.read().decode("utf-8", "replace")


def wait_for_http(process):
    deadline = time.time() + 15.0
    last_error = None
    while time.time() < deadline:
        if process.poll() is not None:
            raise ProfileFailure("server exited while its HTTP API was starting")
        try:
            reply = http("/api/perf")
            if reply.startswith("perf over "):
                return
        except OSError as exc:
            last_error = exc
        time.sleep(0.1)
    raise ProfileFailure("HTTP profiler did not become ready: %s" % last_error)


def register_controller():
    reply = json.loads(http("/api/register", {
        "account": 3900000001,
        "password": PASSWORD,
        "name": "Bot Profiler",
    }))
    if not reply.get("created"):
        raise ProfileFailure("controller registration failed: %r" % reply)
    return (
        int(reply["account"]),
        reply.get("character", "Bot Profiler"),
        int(reply["creature_id"]),
    )


def connect_controller():
    account, name, creature_id = register_controller()
    controller = ProtocolClient(
        "127.0.0.1", account, PASSWORD, name, creature_id
    )
    controller.connect()
    pump_until(
        [controller],
        lambda: (controller.player_id is not None and
                 controller.pos is not None and
                 controller.stats is not None),
        "profile controller login",
        timeout=10.0,
    )

    # Give the controller enough health to survive a heavy rat workload.  The
    # command runs before perf_reset(), so loadout construction is not charged
    # to the steady-state AI profile.
    send_words(controller, "/play 100 ek")
    pump_until(
        [controller],
        lambda: controller.stats is not None and controller.stats["level"] == 100,
        "level-100 controller setup",
        timeout=10.0,
    )
    send_words(controller, "/tp %d %d %d" % OPEN_SQUARE)
    pump_until(
        [controller],
        lambda: controller.pos == OPEN_SQUARE,
        "controller teleport to the profiling square",
        timeout=5.0,
    )
    return controller


def spawned_message(controller, start, name):
    prefix = "Spawned %s:" % name
    return any(text.startswith(prefix)
               for _, text in controller.text_messages[start:])


def create_owned_bots(controller, count, vocation, level):
    for index in range(count):
        name = "Profile %s" % chr(ord("A") + index)
        message_start = len(controller.text_messages)
        send_words(
            controller,
            "/spawnbot %s %d %s" % (vocation, level, name),
        )
        pump_until(
            [controller],
            lambda name=name, start=message_start: spawned_message(
                controller, start, name
            ),
            "%s spawn acknowledgement" % name,
            timeout=8.0,
        )
        if index + 1 < count:
            # /spawnbot intentionally rate-limits inventory-heavy actor setup.
            pump_for([controller], 3.05)
    send_words(controller, "/roam *")
    pump_for([controller], 0.5)
    return count


def autonomous_bot_count():
    # This is an isolated state with exactly one real controller.  Count from
    # the server status rather than the controller's visible-creature cache:
    # an early bot may legitimately roam outside the 7.7 viewport while a
    # large population is still being created.
    status = json.loads(http("/api/status"))
    return max(0, int(status.get("player_count", 0)) - 1)


def create_autonomous_bots(controller, count):
    send_words(controller, "/botauto %d" % count)
    timeout = 10.0 + max(0, count - 1) * 3.2
    pump_until(
        [controller],
        lambda: autonomous_bot_count() >= count,
        "%d autonomous bots" % count,
        timeout=timeout,
    )
    return autonomous_bot_count()


def section_cpu_percent(report, section):
    match = re.search(
        r"^%s\s+\d+\s+[0-9.]+\s+[0-9.]+\s+\d+\s+([0-9.]+)%%$" %
        re.escape(section),
        report,
        re.MULTILINE,
    )
    return float(match.group(1)) if match else None


def validate_perf(report, requested_bots, observed_bots, combat_monsters,
                  cpu_limits, require_frames=True):
    if not report.startswith("perf over "):
        raise ProfileFailure("/api/perf returned an invalid report")
    match = re.search(r"^player bot AI\s+(\d+)\s+", report, re.MULTILINE)
    if not match or int(match.group(1)) == 0:
        raise ProfileFailure("profile recorded no player-bot AI calls")
    frame_match = re.search(r"^perf over [^:]+:\s+(\d+) frames", report)
    if require_frames and (not frame_match or int(frame_match.group(1)) == 0):
        raise ProfileFailure("profile recorded no server frames")
    if observed_bots < requested_bots:
        raise ProfileFailure(
            "only %d of %d requested bots were observed" %
            (observed_bots, requested_bots)
        )
    if combat_monsters:
        perception = re.search(r"^bot perception:\s+(\d+) scans", report,
                               re.MULTILINE)
        if not perception or int(perception.group(1)) == 0:
            raise ProfileFailure("combat profile recorded no bot perception scans")
    for section, maximum in cpu_limits:
        if maximum is None:
            continue
        actual = section_cpu_percent(report, section)
        if actual is None:
            raise ProfileFailure("profile has no %r CPU row" % section)
        if actual > maximum:
            raise ProfileFailure(
                "%s CPU %.2f%% exceeded the %.2f%% budget" %
                (section, actual, maximum)
            )


def run_workload(controller, seconds, combat_monsters, combat_every, process):
    if combat_monsters:
        send_words(controller, "/spawn rat %d" % combat_monsters)
        pump_for([controller], 0.5)
    send_words(controller, "!fullheal")
    pump_for([controller], 0.2)

    # The reset endpoint returns the preceding window and resets afterward.
    # Discard that response so stdout contains only the measured window.
    http("/api/perf?reset=1")
    started = time.monotonic()
    deadline = started + seconds
    next_wave = started + combat_every
    next_heal = started + 2.0
    while True:
        now = time.monotonic()
        if now >= deadline:
            break
        if process.poll() is not None:
            raise ProfileFailure("server exited during the profiling window")
        if controller.closed:
            raise ProfileFailure("profile controller disconnected")
        if combat_monsters and now >= next_wave:
            send_words(controller, "/spawn rat %d" % combat_monsters)
            next_wave = now + combat_every
        if now >= next_heal:
            send_words(controller, "!fullheal")
            next_heal = now + 2.0
        pump_for([controller], min(0.1, deadline - now))
    return http("/api/perf")


def stop_process(process):
    if not process or process.poll() is not None:
        return
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=5)


def profile(args, workdir):
    if any(port_open(port) for port in (7171, 7172, 8080)):
        raise ProfileFailure(
            "ports 7171, 7172, or 8080 are already in use; stop the local "
            "server before running the isolated profile"
        )
    if not os.path.isfile(SERVER_EXE):
        raise ProfileFailure("server executable is missing; rerun with --build")

    state = os.path.join(workdir, "state")
    os.makedirs(state)
    log_path = os.path.join(workdir, "server.log")
    env = os.environ.copy()
    env["TIBIAESP_STATE_ROOT"] = state
    process = None
    log_file = None
    controller = None
    try:
        if args.mode == "world":
            log_file = open(log_path, "w", encoding="utf-8")
            cmd = [
                SERVER_EXE,
                "--fresh-world",
                "--preset", args.preset,
                "--sim-speed", str(args.sim_speed),
            ]
            process = subprocess.Popen(
                cmd,
                cwd=os.path.dirname(SERVER_EXE),
                env=env,
                stdout=log_file,
                stderr=subprocess.STDOUT,
            )
            wait_for_http(process)
            if args.bots < 1000:
                http("/api/ai/config", {
                    "enabled": 1,
                    "target_online": args.bots,
                    "sim_speed": args.sim_speed,
                })
            time.sleep(0.5)
            http("/api/perf?reset=1")
            deadline = time.monotonic() + args.seconds
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise ProfileFailure("server exited during the world profiling window")
                time.sleep(min(0.2, max(0.01, deadline - time.monotonic())))
            report = http("/api/perf")
            ai_info = json.loads(http("/api/ai"))
            observed = int(ai_info.get("online_count", 0))
            min_expected = max(1, int(args.bots * 0.90)) if args.preset == "distributed" else 1
            validate_perf(
                report,
                min_expected,
                observed,
                0,
                (
                    ("loop round", args.max_loop_cpu),
                    ("player bot AI", args.max_bot_ai_cpu),
                    ("bot pathfinding", args.max_bot_path_cpu),
                ),
                require_frames=False,
            )
            stats = ai_info.get("stats", {})
            print(
                "world-ai profile: preset=%s online=%d sim_speed=%dx duration=%.1fs "
                "trades=%d pk_atk=%d pk_def=%d" %
                (args.preset, observed, args.sim_speed, args.seconds,
                 int(stats.get("player_trades", 0)),
                 int(stats.get("pk_attacks", 0)),
                 int(stats.get("pk_defenses", 0)))
            )
            print(report.rstrip())
            return

        process, log_file = start_server(env, log_path)
        wait_for_http(process)
        controller = connect_controller()
        if args.mode == "owned":
            observed = create_owned_bots(
                controller, args.bots, args.vocation, args.level
            )
        else:
            observed = create_autonomous_bots(controller, args.bots)

        report = run_workload(
            controller,
            args.seconds,
            args.combat_monsters,
            args.combat_every,
            process,
        )
        validate_perf(
            report,
            args.bots,
            observed,
            args.combat_monsters,
            (
                ("loop round", args.max_loop_cpu),
                ("player bot AI", args.max_bot_ai_cpu),
                ("bot pathfinding", args.max_bot_path_cpu),
            ),
        )
        print(
            "player-bot profile: mode=%s bots=%d duration=%.1fs "
            "combat=%d rats every %.1fs" %
            (args.mode, args.bots, args.seconds,
             args.combat_monsters, args.combat_every)
        )
        print(report.rstrip())
    finally:
        if controller is not None and not controller.closed:
            try:
                send_words(
                    controller,
                    "/dismissbot *" if args.mode == "owned" else "/botauto 0",
                )
                pump_for([controller], 0.3)
                controller.send(b"\x14")
            except (OSError, TestFailure):
                pass
            controller.close()
        stop_process(process)
        if log_file is not None:
            log_file.close()


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--mode", choices=("owned", "auto", "world"), default="owned",
                        help="create /spawnbot actors, /botauto population, or persistent RealOTS world AI")
    parser.add_argument("--bots", type=int, default=None,
                        help="socketless actors to create (default: 4 for owned/auto, 1000 for world)")
    parser.add_argument("--preset", default="distributed",
                        choices=("distributed", "mixed", "mainland", "oracle"),
                        help="world-mode AI preset (default: distributed)")
    parser.add_argument("--sim-speed", type=int, default=1,
                        help="world-mode simulation time scale 1..100 (default: 1)")
    parser.add_argument("--seconds", type=float, default=20.0,
                        help="measured steady-state interval (default: 20)")
    parser.add_argument("--vocation", default="ek",
                        choices=("k", "ek", "p", "rp", "s", "ms", "d", "ed"),
                        help="owned-bot vocation (default: ek)")
    parser.add_argument("--level", type=int, default=35,
                        help="owned-bot level, 8..500 (default: 35)")
    parser.add_argument("--combat-monsters", type=int, default=0,
                        help="rats per recurring combat wave, 0..16 (default: 0)")
    parser.add_argument("--combat-every", type=float, default=8.0,
                        help="seconds between combat waves (default: 8)")
    parser.add_argument("--build", action="store_true",
                        help="rebuild the desktop server before profiling")
    parser.add_argument("--max-loop-cpu", type=float,
                        help="fail if total loop CPU exceeds this percentage")
    parser.add_argument("--max-bot-ai-cpu", type=float,
                        help="fail if player-bot AI CPU exceeds this percentage")
    parser.add_argument("--max-bot-path-cpu", type=float,
                        help="fail if bot pathfinding CPU exceeds this percentage")
    args = parser.parse_args(argv)
    if args.bots is None:
        args.bots = 1000 if args.mode == "world" else 4

    maximum = 1000 if args.mode == "world" else (8 if args.mode == "owned" else 16)
    if not 1 <= args.bots <= maximum:
        parser.error("--bots must be between 1 and %d in %s mode" %
                     (maximum, args.mode))
    if not 1 <= args.sim_speed <= 100:
        parser.error("--sim-speed must be between 1 and 100")
    if args.seconds < 1.0:
        parser.error("--seconds must be at least 1")
    if not 8 <= args.level <= 500:
        parser.error("--level must be between 8 and 500")
    if not 0 <= args.combat_monsters <= 16:
        parser.error("--combat-monsters must be between 0 and 16")
    if args.combat_every <= 0:
        parser.error("--combat-every must be greater than zero")
    for option, value in (
        ("--max-loop-cpu", args.max_loop_cpu),
        ("--max-bot-ai-cpu", args.max_bot_ai_cpu),
        ("--max-bot-path-cpu", args.max_bot_path_cpu),
    ):
        if value is not None and value < 0:
            parser.error("%s must be zero or greater" % option)
    return args


def main(argv=None):
    args = parse_args(argv)
    try:
        if args.build:
            build()
        with tempfile.TemporaryDirectory(prefix="tibiaesp-player-bot-profile-") as workdir:
            try:
                profile(args, workdir)
            except Exception as exc:
                log_path = os.path.join(workdir, "server.log")
                tail = ""
                try:
                    with open(log_path, "r", encoding="utf-8", errors="replace") as handle:
                        tail = "".join(handle.readlines()[-12:]).strip()
                except OSError:
                    pass
                if tail:
                    raise ProfileFailure("%s\nserver log tail:\n%s" % (exc, tail))
                raise
        return 0
    except (ProfileFailure, TestFailure, OSError, ValueError, json.JSONDecodeError) as exc:
        print("ERROR: %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
