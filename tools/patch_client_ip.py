#!/usr/bin/env python3
"""Point a Tibia 7.7x client at a different login server.

Usage:
    patch_client_ip.py <path/to/Tibia.exe> <new-address> [--from OLD] [--dry-run]

The 7.7 client keeps its login server addresses as NUL-terminated strings
inside Tibia.exe (originally "tibia1.cipsoft.com" and friends, in 20-byte
slots). This script finds every such string, by default any dotted IPv4
address or tibiaN.cipsoft.com / server.tibia.com / loginNN.tibia.com host
name, and overwrites it in place with the new address. Nothing else in the
file is touched.

A backup (Tibia.exe.bak) is written next to the exe if none exists yet.

No RSA patching is done: the server side supports the original CipSoft key
that an unpatched client carries, so only the address needs to change.
"""
import os
import re
import shutil
import sys

HOST_PATTERN = (
    rb"(?:\d{1,3}\.){3}\d{1,3}"
    rb"|tibia\d+\.cipsoft\.com"
    rb"|(?:server|login\d+)\.tibia\.com"
)
MAX_ADDRESS_LEN = 18  # length of the original "tibia1.cipsoft.com" slot content


def find_slots(data, old=None):
    pattern = re.escape(old.encode("ascii")) if old else HOST_PATTERN
    regex = re.compile(rb"(?<![0-9A-Za-z./:])(" + pattern + rb")\x00")
    return [(m.start(1), m.end(1) - m.start(1)) for m in regex.finditer(data)]


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    dry_run = "--dry-run" in argv
    old = None
    if "--from" in argv:
        old = argv[argv.index("--from") + 1]
        args = [a for a in args if a != old]
    if len(args) != 2:
        print(__doc__)
        return 2

    exe_path, new = args
    if len(new) > MAX_ADDRESS_LEN or not new.isascii() or not new.isprintable():
        print("new address must be printable ASCII, at most %d characters" % MAX_ADDRESS_LEN)
        return 2

    with open(exe_path, "rb") as f:
        data = bytearray(f.read())

    slots = find_slots(bytes(data), old)
    if not slots:
        print("no login server address found in", exe_path)
        return 1

    new_bytes = new.encode("ascii")
    for offset, length in slots:
        current = bytes(data[offset:offset + length]).decode("ascii")
        print("offset %d: %-20s -> %s" % (offset, current, new))
        if dry_run:
            continue
        span = max(length, len(new_bytes)) + 1          # include the NUL
        data[offset:offset + span] = new_bytes.ljust(span, b"\x00")

    if dry_run:
        print("dry run, file not modified")
        return 0

    backup = exe_path + ".bak"
    if not os.path.exists(backup):
        shutil.copyfile(exe_path, backup)
        print("backup written to", backup)

    with open(exe_path, "wb") as f:
        f.write(data)
    print("patched %d address slot(s) in %s" % (len(slots), exe_path))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
