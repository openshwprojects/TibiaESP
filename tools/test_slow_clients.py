#!/usr/bin/env python3
"""Regression test: partial TCP frames must not pause the whole game world.

The server must already be running.  This deliberately leaves login and game
packets incomplete while unrelated clients connect, then completes each frame
to verify that normal TCP fragmentation is retained rather than rejected.
"""
import os
import random
import socket
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_game import GAME_PORT, build_game_login, frame  # noqa: E402
from test_login import N_CIPSOFT, build_login_packet, recv_exact  # noqa: E402


LOGIN_PORT = 7171
FAST_RESPONSE_SECONDS = 2.0


def connect(host, port):
    sock = socket.create_connection((host, port), timeout=2)
    sock.settimeout(FAST_RESPONSE_SECONDS)
    return sock


def receive_wire_frame(sock):
    (size,) = struct.unpack("<H", recv_exact(sock, 2))
    return recv_exact(sock, size)


def assert_fast_reply(sock, label, started):
    receive_wire_frame(sock)
    elapsed = time.monotonic() - started
    if elapsed >= FAST_RESPONSE_SECONDS:
        raise AssertionError("%s took %.3fs" % (label, elapsed))


def main(argv):
    host = argv[1] if len(argv) > 1 else "127.0.0.1"

    login_key_a = [random.getrandbits(32) for _ in range(4)]
    login_key_b = [random.getrandbits(32) for _ in range(4)]
    login_a = build_login_packet(1234, "1234", login_key_a, N_CIPSOFT, 770)
    login_b = build_login_packet(1235, "1235", login_key_b, N_CIPSOFT, 770)

    partial_login = connect(host, LOGIN_PORT)
    normal_login = None
    partial_game = None
    normal_game = None
    try:
        partial_login.sendall(login_a[:1])
        normal_login = connect(host, LOGIN_PORT)
        started = time.monotonic()
        normal_login.sendall(login_b)
        assert_fast_reply(normal_login, "login behind a partial login", started)

        partial_login.sendall(login_a[1:])
        receive_wire_frame(partial_login)
        print("partial login frame retained: OK")

        game_key_a = [random.getrandbits(32) for _ in range(4)]
        game_key_b = [random.getrandbits(32) for _ in range(4)]
        game_a = build_game_login(1234, "1234", "Test", game_key_a, v770=True)
        game_b = build_game_login(1235, "1235", "Test2", game_key_b, v770=True)

        partial_game = connect(host, GAME_PORT)
        partial_game.sendall(game_a[:1])
        normal_game = connect(host, GAME_PORT)
        started = time.monotonic()
        normal_game.sendall(game_b)
        assert_fast_reply(normal_game, "game login behind a partial game frame", started)

        partial_game.sendall(game_a[1:])
        receive_wire_frame(partial_game)
        print("partial game-login frame retained: OK")

        # Leave an encrypted in-world packet incomplete and prove that the
        # independent login service still advances through the same loop.
        ping = frame(b"\x1E", game_key_a)
        partial_game.sendall(ping[:1])
        probe_key = [random.getrandbits(32) for _ in range(4)]
        probe = build_login_packet(1236, "1236", probe_key, N_CIPSOFT, 770)
        with connect(host, LOGIN_PORT) as probe_login:
            started = time.monotonic()
            probe_login.sendall(probe)
            assert_fast_reply(probe_login,
                              "login behind a partial in-world frame", started)
        partial_game.sendall(ping[1:])
        print("partial in-world frame did not stall other clients: OK")
    finally:
        for sock in (normal_game, partial_game, normal_login, partial_login):
            if sock is not None:
                sock.close()

    print("slow/partial-client regression: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
