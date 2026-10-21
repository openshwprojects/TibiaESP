"""Where suites that start their own server may delete save files.

tools/run_tests.py points TIBIAESP_STATE_ROOT at a throwaway directory; the
server then keeps accounts.dat, players/ and owners.dat there, and only that
directory is cleaned. Without it the suites fall back to their historical
patterns, which delete the real characters below data/.
"""
import os


def save_file_patterns(legacy_patterns):
    root = os.environ.get("TIBIAESP_STATE_ROOT")
    if not root:
        return legacy_patterns
    return [
        os.path.join(root, "players", "*.dat"),
        os.path.join(root, "players", "*.tmp"),
        os.path.join(root, "owners.dat"),
        os.path.join(root, "accounts.dat"),
    ]
