#!/usr/bin/env python3
"""Live 7.70 regression for source-backed Rookgaard NPC integration.

The server must already be running from a fresh process.  The test logs the
first account in at NewbieStart, verifies Cipfried's source identity/outfit/
home in the initial map description, and exercises ADDRESS then DEFAULT speech.
"""
import sys

from test_multiplayer import (  # pylint: disable=wrong-import-position
    MAX_HEALTH,
    MAX_MANA,
    ProtocolClient,
    TestFailure,
    pump_until,
    require,
    send_words,
    stats_are,
)


CIPFRIED_HOME = (32097, 32217, 7)


def wait_for_reply(client, start, expected):
    pump_until(
        [client],
        lambda: any(
            speaker == "Cipfried" and talk_type == 0x01 and text == expected
            for _, speaker, talk_type, text in client.speech[start:]
        ),
        "Cipfried reply %r" % expected,
    )


def main():
    host = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
    client = ProtocolClient(host, 1234, "1234", "Test", 0x10000001)
    try:
        client.connect()
        pump_until(
            [client],
            lambda: (client.player_id is not None and client.pos is not None and
                     client.stats is not None and len(client.inventory) == 10),
            "initial game state",
        )
        require(stats_are(client, MAX_HEALTH, MAX_MANA),
                "unexpected initial player stats")

        # NPC ids follow the spatially sorted world-wide NPC index, so the
        # NPC is identified by its source name rather than a fixed id.
        cipfried = next((c for cid, c in client.creatures.items()
                         if c.get("name") == "Cipfried" and cid >= 0x40000000), None)
        require(cipfried is not None,
                "Cipfried is absent from the initial map description")
        require(cipfried["name"] == "Cipfried",
                "unexpected NPC name %r" % cipfried["name"])
        require(cipfried["pos"] == CIPFRIED_HOME,
                "Cipfried is at %r, expected %r" %
                (cipfried["pos"], CIPFRIED_HOME))
        require(cipfried["looktype"] == 57,
                "Cipfried has looktype %r, expected 57" %
                cipfried["looktype"])

        start = len(client.speech)
        send_words(client, "hi")
        wait_for_reply(client, start,
                       "Hello, Test! Feel free to ask me for help.")

        start = len(client.speech)
        send_words(client, "job")
        wait_for_reply(
            client, start,
            "I am just a humble monk. Ask me if you need help or healing.",
        )
        print("NPC WORLD TEST PASSED")
        return 0
    except (OSError, TestFailure) as exc:
        print("NPC WORLD TEST FAILED: %s" % exc, file=sys.stderr)
        return 1
    finally:
        client.close()


if __name__ == "__main__":
    raise SystemExit(main())
