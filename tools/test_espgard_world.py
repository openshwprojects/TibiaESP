#!/usr/bin/env python3
"""Offline check of the generated Espgard world (tools/espgard/validate_world.py):
every NPC, boss lair and quest chest must be reachable on foot from the
temple or a travel destination."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "espgard"))
import validate_world  # noqa: E402

if __name__ == "__main__":
    sys.argv = sys.argv[:1]
    sys.exit(validate_world.main())
