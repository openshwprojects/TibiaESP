#!/usr/bin/env python3
"""Disable the single-client guard in the bundled Tibia 7.7 executable.

Usage:
    patch_client_mc.py <path/to/Tibia.exe> [--dry-run]

This is deliberately a narrow, version-specific patcher.  It accepts only
the bundled 1,507,328-byte PE32 client and validates the complete instruction
sequence around the second-instance branch at file offset 0xA9D5C.  The sole
change is JLE (0x7E) to JMP (0xEB), which skips the "already running" error
path regardless of the EnumWindows result.

Before the first real change, the current executable is preserved as
Tibia.exe.mc.bak.  An existing backup is never overwritten.  Running the
tool again against an already-patched executable is a successful no-op.
"""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile


EXPECTED_SIZE = 1507328
CONTEXT_OFFSET = 0xA9D5A
BRANCH_OFFSET_IN_CONTEXT = 2
PATCH_OFFSET = CONTEXT_OFFSET + BRANCH_OFFSET_IN_CONTEXT

# cmp eax, ebx; jle normal_start ... MessageBox("already running") ... ret
ORIGINAL_CONTEXT = bytes.fromhex(
    "3bc37e2c6a3068508f520068f88e52006a00ff15d8645100"
    "e8699cfdff33c08b4df464890d000000005f5e5b8be55dc3"
)
PATCHED_CONTEXT = (
    ORIGINAL_CONTEXT[:BRANCH_OFFSET_IN_CONTEXT]
    + b"\xEB"
    + ORIGINAL_CONTEXT[BRANCH_OFFSET_IN_CONTEXT + 1 :]
)


class PatchError(Exception):
    pass


def sha256(data):
    return hashlib.sha256(data).hexdigest().upper()


def validate_pe(data):
    if len(data) != EXPECTED_SIZE:
        raise PatchError(
            "unexpected file size: %d bytes (expected %d)"
            % (len(data), EXPECTED_SIZE)
        )
    if data[:2] != b"MZ" or len(data) < 0x40:
        raise PatchError("not a DOS/PE executable")
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    if pe_offset + 6 > len(data) or data[pe_offset : pe_offset + 4] != b"PE\0\0":
        raise PatchError("missing PE signature")
    machine = struct.unpack_from("<H", data, pe_offset + 4)[0]
    if machine != 0x014C:
        raise PatchError("unexpected PE machine 0x%04X (expected i386)" % machine)


def detect_state(data):
    validate_pe(data)
    end = CONTEXT_OFFSET + len(ORIGINAL_CONTEXT)
    actual = data[CONTEXT_OFFSET:end]
    if actual == ORIGINAL_CONTEXT:
        if data.count(ORIGINAL_CONTEXT) != 1:
            raise PatchError("original MC signature is not unique")
        return "original"
    if actual == PATCHED_CONTEXT:
        if data.count(PATCHED_CONTEXT) != 1:
            raise PatchError("patched MC signature is not unique")
        return "patched"
    raise PatchError(
        "MC signature mismatch at file offset 0x%X; refusing to modify this client"
        % CONTEXT_OFFSET
    )


def create_backup(exe_path, data):
    backup_path = Path(str(exe_path) + ".mc.bak")
    if backup_path.exists():
        if not backup_path.is_file():
            raise PatchError("backup path is not a regular file: %s" % backup_path)
        if backup_path.read_bytes() != data:
            raise PatchError(
                "existing backup differs from the current unpatched executable; "
                "refusing to overwrite it: %s" % backup_path
            )
        print("backup already matches", backup_path)
        return backup_path

    try:
        with backup_path.open("xb") as backup:
            backup.write(data)
            backup.flush()
            os.fsync(backup.fileno())
        shutil.copystat(str(exe_path), str(backup_path))
    except Exception:
        try:
            backup_path.unlink()
        except OSError:
            pass
        raise

    print("backup written to", backup_path)
    return backup_path


def replace_atomically(exe_path, data):
    temp_name = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="wb",
            prefix=exe_path.name + ".mc-",
            suffix=".tmp",
            dir=str(exe_path.parent),
            delete=False,
        ) as temporary:
            temp_name = temporary.name
            temporary.write(data)
            temporary.flush()
            os.fsync(temporary.fileno())
        shutil.copystat(str(exe_path), temp_name)
        os.replace(temp_name, str(exe_path))
        temp_name = None
    finally:
        if temp_name is not None:
            try:
                os.unlink(temp_name)
            except OSError:
                pass


def patch(exe_path, dry_run=False):
    if not exe_path.is_file():
        raise PatchError("executable not found: %s" % exe_path)

    data = exe_path.read_bytes()
    state = detect_state(data)
    print("input SHA-256:", sha256(data))

    if state == "patched":
        print("already MC-patched at file offset 0x%X; no changes made" % PATCH_OFFSET)
        return False

    patched = bytearray(data)
    patched[PATCH_OFFSET] = 0xEB
    patched = bytes(patched)
    if detect_state(patched) != "patched":
        raise PatchError("internal verification of patched bytes failed")

    print("validated JLE -> JMP patch at file offset 0x%X" % PATCH_OFFSET)
    print("output SHA-256:", sha256(patched))
    if dry_run:
        print("dry run, file and backup not modified")
        return False

    create_backup(exe_path, data)
    replace_atomically(exe_path, patched)

    written = exe_path.read_bytes()
    if written != patched or detect_state(written) != "patched":
        raise PatchError("post-write verification failed")
    print("MC patch applied and verified in", exe_path)
    return True


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path, help="path to the bundled Tibia.exe")
    parser.add_argument(
        "--dry-run", action="store_true", help="validate and report without writing"
    )
    return parser.parse_args(argv)


def main(argv=None):
    args = parse_args(argv)
    try:
        patch(args.exe, args.dry_run)
    except (OSError, PatchError) as error:
        print("error:", error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
