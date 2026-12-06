#!/usr/bin/env python3
"""House catalogues must not add test buildings to the playable map."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
import uuid


ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "server"
ORIGINAL = ROOT / "data" / "realots-map"
ESPGARD = ROOT / "data" / "espgard"

HARNESS = r'''
#include "houses.h"
#include <stdio.h>

int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    houses_init_with_state(argv[1], argv[2]);
    printf("count=%d\n", houses_count());
    printf("cache=%d\n", houses_loaded_from_cache());
    const unsigned short x[] = {32104, 32096, 32096};
    const unsigned short y[] = {32212, 32212, 32216};
    for (int i = 0; i < 3; ++i) {
        int door_index = -1;
        House* door = house_find_by_door(x[i], y[i], 7, &door_index);
        House* tile = house_find_by_tile(x[i], y[i], 7);
        printf("door%d=%u\n", i, door ? (unsigned)door->id : 0u);
        printf("tile%d=%u\n", i, tile ? (unsigned)tile->id : 0u);
        House* named = house_find_by_id(1001u + (unsigned)i);
        printf("name%d=%s\n", i, named ? named->name : "");
    }
    House* temple = house_find_by_tile(32097, 32219, 7);
    printf("temple=%u\n", temple ? (unsigned)temple->id : 0u);
    for (int i = 0; i < houses_count(); ++i) {
        House* house = house_get_by_index(i);
        printf("house=%u|%s\n", (unsigned)house->id, house->name);
    }
    return 0;
}
'''


def find_gxx():
    candidates = [os.environ.get("CXX"), shutil.which("g++")]
    candidates.extend(Path(root) / "bin" / "g++.exe" for root in (
        "C:/msys64/ucrt64", "C:/msys64/mingw64",
        "W:/TOOLS/msys64/ucrt64", "W:/TOOLS/msys64/mingw64",
    ))
    for candidate in candidates:
        if candidate:
            path = Path(shutil.which(str(candidate)) or candidate)
            if path.is_file():
                return path.resolve()
    return None


def source_houses(map_root):
    path = map_root / "dat" / "houses.dat"
    if not path.is_file():
        raise unittest.SkipTest("Missing map house catalogue: %s" % path)
    text = path.read_text(encoding="latin-1")
    return [int(value) for value in re.findall(r"^ID\s*=\s*(\d+)", text, re.M)]


class HouseCatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = find_gxx()
        if compiler is None:
            raise unittest.SkipTest("g++ is required for house catalogue tests")
        # mkdir's normal permissions also work with Windows Python versions
        # whose tempfile.mkdtemp ACL prevents the compiler writing children.
        cls.directory = Path(tempfile.gettempdir()) / ("tibia-house-" + uuid.uuid4().hex)
        cls.directory.mkdir()
        cls.addClassCleanup(shutil.rmtree, cls.directory)
        source = cls.directory / "house_catalog.cpp"
        source.write_text(HARNESS, encoding="utf-8")
        cls.binary = cls.directory / ("house_catalog.exe" if os.name == "nt" else "house_catalog")
        cls.environment = os.environ.copy()
        cls.environment.pop("TIBIAESP_TEST_HOUSES", None)
        cls.environment["PATH"] = str(compiler.parent) + os.pathsep + cls.environment.get("PATH", "")
        subprocess.run([
            str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra", "-pedantic",
            "-I", str(SERVER), str(source), str(SERVER / "houses.cpp"),
            "-o", str(cls.binary),
        ], check=True, cwd=ROOT, env=cls.environment)
        # Exercise the real ESP cache path without an ESP SDK or an SD card.
        (cls.directory / "esp_heap_caps.h").write_text(
            "#include <stdlib.h>\n"
            "#define MALLOC_CAP_SPIRAM 1\n"
            "#define MALLOC_CAP_8BIT 2\n"
            "static void* heap_caps_calloc(size_t n, size_t s, unsigned) "
            "{ return calloc(n, s); }\n", encoding="utf-8",
        )
        cls.esp_binary = cls.directory / ("house_esp.exe" if os.name == "nt" else "house_esp")
        subprocess.run([
            str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra", "-pedantic",
            "-DESP_PLATFORM", "-I", str(cls.directory), "-I", str(SERVER),
            str(source), str(SERVER / "houses.cpp"), "-o", str(cls.esp_binary),
        ], check=True, cwd=ROOT, env=cls.environment)

    def catalogue(self, map_root, test_houses=None, esp=False):
        environment = self.environment.copy()
        if test_houses is not None:
            environment["TIBIAESP_TEST_HOUSES"] = test_houses
        result = subprocess.run([
            str(self.esp_binary if esp else self.binary), str(map_root), str(self.directory),
        ], check=True, cwd=ROOT, env=environment, capture_output=True, text=True)
        rows = {}
        houses = {}
        for line in result.stdout.splitlines():
            key, value = line.split("=", 1)
            if key == "house":
                house_id, name = value.split("|", 1)
                houses[int(house_id)] = name
            else:
                rows[key] = value
        return rows, houses

    def test_original_world_preserves_source_houses_without_demo_overlays(self):
        expected = source_houses(ORIGINAL)
        rows, houses = self.catalogue(ORIGINAL)
        self.assertEqual(int(rows["count"]), len(expected))
        self.assertEqual(set(houses), set(expected))
        for index in range(3):
            self.assertEqual(rows["door%d" % index], "0")
            self.assertEqual(rows["tile%d" % index], "0")
            self.assertEqual(rows["name%d" % index], "")
        self.assertEqual(rows["temple"], "0")

    def test_original_demo_houses_require_explicit_test_opt_in(self):
        expected = source_houses(ORIGINAL)
        rows, houses = self.catalogue(ORIGINAL, "1")
        self.assertEqual(int(rows["count"]), len(expected) + 3)
        self.assertEqual(houses[1001], "Seaside Cottage")
        self.assertEqual(houses[1002], "Meadow Villa")
        self.assertEqual(houses[1003], "Harbour Haven")
        for index in range(3):
            self.assertEqual(rows["door%d" % index], str(1001 + index))
            self.assertEqual(rows["tile%d" % index], str(1001 + index))

    def test_espgard_retains_its_own_houses_even_when_tests_are_enabled(self):
        expected = source_houses(ESPGARD)
        self.assertIn(1001, expected)
        regular_rows, regular = self.catalogue(ESPGARD)
        fixture_rows, fixture = self.catalogue(ESPGARD, "1")
        self.assertEqual(int(regular_rows["count"]), len(expected))
        self.assertEqual(set(regular), set(expected))
        self.assertEqual(fixture_rows, regular_rows)
        self.assertEqual(fixture, regular)
        self.assertNotEqual(regular[1001], "Seaside Cottage")

    def test_missing_house_data_does_not_invent_houses(self):
        for value in (None, "0", "true"):
            with self.subTest(test_houses=value):
                rows, houses = self.catalogue(self.directory / "missing-map", value)
                self.assertEqual(rows["count"], "0")
                self.assertEqual(houses, {})
                for index in range(3):
                    self.assertEqual(rows["door%d" % index], "0")
                self.assertEqual(rows["temple"], "0")

    def test_esp_rebuilds_old_cache_and_never_enables_demo_houses(self):
        map_root = self.directory / "esp-map"
        dat = map_root / "dat"
        dat.mkdir(parents=True)
        source = dat / "houses.dat"
        source.write_text(
            'ID = 10001\nName = "Map House"\nExit = [100,100,7]\n'
            'Fields = {[101,100,7]}\n', encoding="ascii",
        )
        rows, houses = self.catalogue(map_root, "1", esp=True)
        self.assertEqual(rows["cache"], "0")
        self.assertEqual(houses, {10001: "Map House"})
        rows, houses = self.catalogue(map_root, "1", esp=True)
        self.assertEqual(rows["cache"], "1")

        # HSEIDX03 could include the temple fixtures. It must be discarded,
        # even when its structure is otherwise valid and its source changes.
        cache = map_root / "houses_idx.bin"
        saved = cache.read_bytes()
        self.assertEqual(saved[:8], b"HSEIDX04")
        cache.write_bytes(b"HSEIDX03" + saved[8:])
        source.write_text(
            'ID = 10002\nName = "Updated House"\nExit = [200,200,7]\n'
            'Fields = {[201,200,7]}\n', encoding="ascii",
        )
        rows, houses = self.catalogue(map_root, "1", esp=True)
        self.assertEqual(rows["cache"], "0")
        self.assertEqual(houses, {10002: "Updated House"})
        self.assertEqual(cache.read_bytes()[:8], b"HSEIDX04")


if __name__ == "__main__":
    unittest.main()
