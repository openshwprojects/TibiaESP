#!/usr/bin/env python3
"""Live regression for source-driven Rookgaard monster homes."""

from __future__ import print_function

import sys

from test_multiplayer import (
    ACCOUNTS,
    ProtocolClient,
    TestFailure,
    drain,
    pack_string,
    pump_until,
)


SEWER_ENTRY = (32097, 32205, 8)
CANONICAL_RAT_HOME = (32097, 32211, 8)


def run(host):
    account, password, name, expected_id = ACCOUNTS[0]
    client = ProtocolClient(host, account, password, name, expected_id)
    clients = [client]
    try:
        client.connect()
        pump_until(
            clients,
            lambda: client.player_id == expected_id and client.pos is not None,
            "natural-spawn client login",
            timeout=8.0,
        )
        drain(clients)
        announcement_start = len(client.creature_announcements)
        command = "/tp %d %d %d" % SEWER_ENTRY
        client.send(b"\x96\x01" + pack_string(command))
        pump_until(
            clients,
            lambda: client.pos == SEWER_ENTRY,
            "teleport to the Rookgaard sewer",
            timeout=5.0,
        )

        def source_home_rats():
            result = []
            for creature_id, creature in client.creatures.items():
                position = creature.get("pos")
                if creature.get("name", "").lower() != "rat" or not position:
                    continue
                if position[2] == CANONICAL_RAT_HOME[2] and \
                        max(abs(position[0] - CANONICAL_RAT_HOME[0]),
                            abs(position[1] - CANONICAL_RAT_HOME[1])) <= 1:
                    result.append(creature_id)
            return result

        pump_until(
            clients,
            lambda: len(source_home_rats()) >= 2,
            "the canonical monster.db home's two automatic rats",
            timeout=4.0,
        )
        rats = source_home_rats()
        if len(set(rats)) != 2:
            raise TestFailure(
                "canonical Rat home produced %d creatures instead of two" %
                len(set(rats))
            )
        announced = set(
            creature_id for _, creature_id, creature_name, _ in
            client.creature_announcements[announcement_start:]
            if creature_name.lower() == "rat"
        )
        if not set(rats).issubset(announced):
            raise TestFailure("natural Rat appeared without creature announcement")
        print("PASS: monster.db automatically populated the Rookgaard sewer")
        return 0
    finally:
        if not client.closed:
            try:
                client.send(b"\x14")
            except (ConnectionError, OSError, TestFailure):
                pass
        client.close()


def main(argv):
    host = argv[1] if len(argv) > 1 else "127.0.0.1"
    try:
        return run(host)
    except (TestFailure, ConnectionError, OSError) as exc:
        print("FAIL: %s" % exc)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
