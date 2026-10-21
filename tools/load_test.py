#!/usr/bin/env python3
"""Bot load test for a running TibiaESP server, with its section profile.

Registers N bot accounts over /api/register, logs them in with the real
7.70 protocol, then for D seconds lets them walk, talk, fight and keep
monsters spawned around Rookgaard while the server's /api/perf profiler is
running. Prints that profile at the end (the ESP32 runs the same scenario
on the chip with the serial command "load N S").

    python tools/load_test.py [--host 127.0.0.1] [--bots 32] [--seconds 60]
"""
import argparse
import json
import random
import select
import struct
import sys
import time
import urllib.request

sys.path.insert(0, __import__("os").path.dirname(__import__("os").path.abspath(__file__)))
from test_game import pack_string
from test_multiplayer import ProtocolClient, TestFailure

LETTERS = "abcdefghijklmnopqrstuvwxyz"


def bot_name(i):
    return "Loadbot " + LETTERS[i // 26 % 26].upper() + LETTERS[i % 26]


def http(host, port, path, body=None):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request("http://%s:%d%s" % (host, port, path), data=data,
                                 headers={"Content-Type": "application/json",
                                          "Accept": "application/json"})
    with urllib.request.urlopen(req, timeout=10) as resp:
        return resp.read().decode("utf-8", "replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--http-port", type=int, default=8080)
    parser.add_argument("--bots", type=int, default=32)
    parser.add_argument("--seconds", type=int, default=60)
    parser.add_argument("--spread", type=int, default=12,
                        help="bots start this many tiles apart around the temple")
    args = parser.parse_args()

    bots = []
    for i in range(args.bots):
        account = 950000 + i
        reply = json.loads(http(args.host, args.http_port, "/api/register",
                                {"account": account, "password": "loadbot",
                                 "name": bot_name(i)}))
        if not reply.get("created"):
            raise SystemExit("registering %s failed: %r" % (bot_name(i), reply))
        bot = ProtocolClient(args.host, account, "loadbot", bot_name(i),
                             reply["creature_id"])
        bot.connect()
        bots.append(bot)
        time.sleep(0.05)

    def pump(timeout):
        socks = [b.sock for b in bots if not b.closed]
        if not socks:
            return
        ready, _, _ = select.select(socks, [], [], timeout)
        for b in bots:
            if b.sock in ready:
                try:
                    b.receive()
                except (TestFailure, struct.error, IndexError):
                    pass     # the strict test decoder may not know every packet

    deadline = time.time() + 10
    while time.time() < deadline and any(b.pos is None for b in bots):
        pump(0.05)
    logged_in = sum(1 for b in bots if b.pos is not None)
    print("%d/%d bots in the world" % (logged_in, len(bots)))

    # spread the bots over Rookgaard so they see different map sectors
    for i, bot in enumerate(bots):
        dx = (i % 6 - 3) * args.spread
        dy = (i // 6 % 6 - 3) * args.spread
        bot.send(b"\x96\x01" + pack_string("/tp %d %d 7" % (32097 + dx, 32219 + dy)))
        bot.send(b"\x96\x01" + pack_string("!fullheal"))
    pump(0.5)
    http(args.host, args.http_port, "/api/perf?reset=1")

    walk_ops = [b"\x65", b"\x66", b"\x67", b"\x68"]
    next_step = [0.0] * len(bots)
    next_talk = [0.0] * len(bots)
    next_spawn = [0.0] * len(bots)
    end = time.time() + args.seconds
    while time.time() < end:
        now = time.time()
        for i, bot in enumerate(bots):
            if bot.closed:
                continue
            if now >= next_step[i]:
                bot.send(random.choice(walk_ops))
                next_step[i] = now + random.uniform(0.35, 0.7)
            if now >= next_talk[i]:
                bot.send(b"\x96\x01" + pack_string(random.choice(
                    ["hi", "exura", "anyone selling a sword?", "utevo lux"])))
                next_talk[i] = now + random.uniform(2.5, 6)
            if i % 4 == 0 and now >= next_spawn[i]:
                bot.send(b"\x96\x01" + pack_string("/spawn rat 2"))
                bot.send(b"\x96\x01" + pack_string("!fullheal"))
                next_spawn[i] = now + 10
        pump(0.02)

    print(http(args.host, args.http_port, "/api/perf"))
    for bot in bots:
        if not bot.closed:
            try:
                bot.send(b"\x14")
            except OSError:
                pass
            bot.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
