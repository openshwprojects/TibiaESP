#!/usr/bin/env python3
"""Regression tests for the version-locked Tibia 7.7 MC patcher."""

import struct
import unittest
from pathlib import Path
import uuid

import patch_client_mc as mc


def make_client(context=mc.ORIGINAL_CONTEXT):
    data = bytearray(mc.EXPECTED_SIZE)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x80)
    data[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<H", data, 0x84, 0x014C)
    end = mc.CONTEXT_OFFSET + len(context)
    data[mc.CONTEXT_OFFSET:end] = context
    return bytes(data)


class McPatcherTests(unittest.TestCase):
    def make_test_path(self):
        path = Path(__file__).parent / (".mc-patcher-test-%s.exe" % uuid.uuid4().hex)

        def cleanup():
            for candidate in (path, Path(str(path) + ".mc.bak")):
                try:
                    candidate.unlink()
                except FileNotFoundError:
                    pass

        self.addCleanup(cleanup)
        return path

    def test_detects_original_and_patched_signatures(self):
        self.assertEqual(mc.detect_state(make_client()), "original")
        self.assertEqual(mc.detect_state(make_client(mc.PATCHED_CONTEXT)), "patched")

    def test_rejects_unknown_signature(self):
        data = bytearray(make_client())
        data[mc.PATCH_OFFSET] = 0x90
        with self.assertRaises(mc.PatchError):
            mc.detect_state(bytes(data))

    def test_patch_is_one_byte_idempotent_and_backed_up(self):
        original = make_client()
        exe = self.make_test_path()
        exe.write_bytes(original)

        self.assertTrue(mc.patch(exe))
        first_result = exe.read_bytes()
        self.assertEqual(mc.detect_state(first_result), "patched")
        self.assertEqual(Path(str(exe) + ".mc.bak").read_bytes(), original)
        changed = [
            offset
            for offset, pair in enumerate(zip(original, first_result))
            if pair[0] != pair[1]
        ]
        self.assertEqual(changed, [mc.PATCH_OFFSET])

        self.assertFalse(mc.patch(exe))
        self.assertEqual(exe.read_bytes(), first_result)

    def test_existing_wrong_backup_blocks_patch(self):
        original = make_client()
        exe = self.make_test_path()
        exe.write_bytes(original)
        Path(str(exe) + ".mc.bak").write_bytes(b"not this client")

        with self.assertRaises(mc.PatchError):
            mc.patch(exe)
        self.assertEqual(exe.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
