#!/usr/bin/env python3
"""Focused regression tests for the lazy original ``.mon`` catalogue.

The catalogue intentionally exposes only its production API.  As with the
combat-model test, this module builds a small C++98 harness in the system
temporary directory and checks the real definitions copied under
``data/realots-map/mon``.
"""

import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
import uuid


REPO_ROOT = Path(__file__).resolve().parents[1]
SERVER_ROOT = REPO_ROOT / "server"
CATALOG_SOURCE = SERVER_ROOT / "monster_catalog.cpp"
MAP_ROOT = REPO_ROOT / "data" / "realots-map"


HARNESS_SOURCE = r"""
#include "monster_catalog.h"

#include <stdlib.h>
#include <iostream>
#include <string.h>

static unsigned same_definition(const MonsterDefinition* left,
                                const MonsterDefinition* right)
{
    return left != 0 && left == right ? 1u : 0u;
}

int main(int argc, char** argv)
{
    if (argc == 4 && strcmp(argv[1], "--home-check") == 0) {
        if (!monster_catalog_init(argv[2])) {
            std::cerr << monster_catalog_last_error() << '\n';
            return 2;
        }
        const int initialized = monster_home_catalog_init(argv[3]);
        std::cout << "home_check=" << initialized << ','
                  << monster_home_catalog_ready() << ','
                  << monster_home_catalog_count() << ','
                  << monster_catalog_loaded_count() << '\n';
        return 0;
    }

    if (argc < 2 || !monster_catalog_init(argv[1])) {
        std::cerr << monster_catalog_last_error() << '\n';
        return 2;
    }

    std::cout << "initial=" << monster_catalog_ready() << ','
              << monster_catalog_count() << ','
              << monster_catalog_loaded_count() << '\n';

    if (!monster_home_catalog_init(argv[1])) {
        std::cerr << monster_catalog_last_error() << '\n';
        return 5;
    }
    std::cout << "home_catalog=" << monster_home_catalog_ready() << ','
              << monster_home_catalog_count() << ','
              << monster_catalog_loaded_count() << '\n';

    unsigned rat_home_count = 0;
    unsigned rat_population = 0;
    unsigned canonical_count = 0;
    const MonsterHomeDefinition* canonical = 0;
    for (unsigned i = 0; i < monster_home_catalog_count(); ++i) {
        const MonsterHomeDefinition* home = monster_home_catalog_at(i);
        if (home && home->race_number == 21) {
            ++rat_home_count;
            rat_population += home->maximum;
        }
        if (home && home->race_number == 21 && home->x == 32097 &&
            home->y == 32211 && home->z == 8) {
            ++canonical_count;
            canonical = home;
        }
    }
    std::cout << "rat_homes=" << rat_home_count << ',' << rat_population
              << ',' << canonical_count << ','
              << (canonical ? canonical->race_number : 0) << ','
              << (canonical ? canonical->x : 0) << ','
              << (canonical ? canonical->y : 0) << ','
              << (canonical ? (unsigned)canonical->z : 0) << ','
              << (canonical ? (unsigned)canonical->radius : 0) << ','
              << (canonical ? (unsigned)canonical->maximum : 0) << ','
              << (canonical ? canonical->regeneration_seconds : 0) << '\n';

    const MonsterDefinition* rat = monster_catalog_find_name("RAT");
    if (!rat) {
        std::cerr << monster_catalog_last_error() << '\n';
        return 3;
    }
    std::cout << "rat_identity="
              << (strcmp(rat->name, "rat") == 0) << ','
              << (strcmp(rat->article, "a") == 0) << ','
              << rat->race_number << ',' << rat->outfit.look_type << ','
              << rat->outfit.look_item << ','
              << (unsigned)rat->outfit.colors[0] << ','
              << (unsigned)rat->outfit.colors[1] << ','
              << (unsigned)rat->outfit.colors[2] << ','
              << (unsigned)rat->outfit.colors[3] << '\n';
    std::cout << "rat_combat="
              << rat->male_corpse << ',' << rat->female_corpse << ','
              << (unsigned)rat->blood << ',' << rat->experience << ','
              << rat->summon_cost << ',' << rat->flee_threshold << ','
              << rat->attack << ',' << rat->defend << ',' << rat->armor << ','
              << rat->lose_target << ',' << rat->strategy[0] << ','
              << rat->strategy[1] << ',' << rat->strategy[2] << ','
              << rat->strategy[3] << '\n';
    std::cout << "rat_skills="
              << rat->hit_points << ',' << rat->max_hit_points << ','
              << rat->go_strength << ',' << rat->speed << ','
              << rat->fist_fighting << ','
              << (unsigned)rat->skills[MONSTER_SKILL_HIT_POINTS].present << ','
              << rat->skills[MONSTER_SKILL_HIT_POINTS].actual << ','
              << (unsigned)rat->skills[MONSTER_SKILL_GO_STRENGTH].present << ','
              << rat->skills[MONSTER_SKILL_GO_STRENGTH].actual << ','
              << (unsigned)rat->skills[MONSTER_SKILL_FIST_FIGHTING].present
              << ',' << rat->skills[MONSTER_SKILL_FIST_FIGHTING].actual
              << '\n';
    std::cout << "rat_loot=" << (unsigned)rat->loot_count;
    for (unsigned i = 0; i < rat->loot_count; ++i) {
        std::cout << ',' << rat->loot[i].object_id
                  << ',' << rat->loot[i].maximum
                  << ',' << rat->loot[i].probability;
    }
    std::cout << '\n';

    const unsigned after_first_rat = monster_catalog_loaded_count();
    const MonsterDefinition* rat_again = monster_catalog_find_name("rat");
    const MonsterDefinition* rat_by_race = monster_catalog_find_race(21);
    std::cout << "rat_cache=" << after_first_rat << ','
              << monster_catalog_loaded_count() << ','
              << same_definition(rat, rat_again) << ','
              << same_definition(rat, rat_by_race) << '\n';

    const MonsterDefinition* cave_rat =
        monster_catalog_find_name("CaVe RaT");
    const unsigned after_spaced_name = monster_catalog_loaded_count();
    const MonsterDefinition* cave_rat_by_stem =
        monster_catalog_find_name("CAVERAT");
    std::cout << "spaced_name=" << (cave_rat != 0) << ','
              << (cave_rat && strcmp(cave_rat->name, "cave rat") == 0) << ','
              << (cave_rat ? cave_rat->race_number : 0) << ','
              << after_spaced_name << ',' << monster_catalog_loaded_count()
              << ',' << same_definition(cave_rat, cave_rat_by_stem) << '\n';

    const MonsterDefinition* missing_name =
        monster_catalog_find_name("definitely not a monster");
    const MonsterDefinition* missing_race = monster_catalog_find_race(65535);
    std::cout << "unknown=" << (missing_name == 0) << ','
              << (missing_race == 0) << ','
              << monster_catalog_loaded_count() << '\n';

    const MonsterDefinition* human = monster_catalog_find_race(1);
    if (!human) {
        std::cerr << monster_catalog_last_error() << '\n';
        return 4;
    }
    std::cout << "human_baseline=" << human->attack << ','
              << human->defend << ',' << human->armor << ','
              << human->skills[MONSTER_SKILL_CARRY_STRENGTH].actual << ','
              << human->skills[MONSTER_SKILL_CARRY_STRENGTH].add_level
              << '\n';

    unsigned parse_failures = 0;
    for (int argument = 2; argument < argc; ++argument) {
        const unsigned long race = strtoul(argv[argument], 0, 10);
        if (race > 65535 ||
            !monster_catalog_find_race(static_cast<unsigned short>(race))) {
            ++parse_failures;
            std::cerr << "cannot load race " << argv[argument] << ": "
                      << monster_catalog_last_error() << '\n';
        }
    }
    std::cout << "all_definitions=" << parse_failures << ','
              << monster_catalog_loaded_count() << '\n';
    return 0;
}
"""


def find_gxx():
    """Return a usable g++ path, including common MSYS2 installations."""
    candidates = []
    configured = os.environ.get("CXX")
    if configured:
        candidates.append(shutil.which(configured) or configured)
    candidates.extend((
        shutil.which("g++"),
        Path("C:/msys64/ucrt64/bin/g++.exe"),
        Path("C:/msys64/mingw64/bin/g++.exe"),
        Path("W:/TOOLS/msys64/ucrt64/bin/g++.exe"),
        Path("W:/TOOLS/msys64/mingw64/bin/g++.exe"),
    ))
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return Path(candidate).resolve()
    return None


def temporary_parent():
    """Allow CI/sandboxes to nominate a writable temporary volume."""
    return os.environ.get("TIBIAESP_TEST_TMP")


class MonsterCatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = find_gxx()
        if compiler is None:
            raise unittest.SkipTest("g++ is required for monster catalogue tests")
        if not (MAP_ROOT / "mon").is_dir():
            raise unittest.SkipTest(
                "data/realots-map/mon is required for monster catalogue tests"
            )

        definitions = tuple((MAP_ROOT / "mon").glob("*.mon"))
        cls.definition_count = len(definitions)
        if cls.definition_count == 0:
            raise unittest.SkipTest("no original .mon definitions were found")
        cls.race_numbers = []
        for definition in definitions:
            contents = definition.read_text(encoding="latin-1")
            match = re.search(
                r"^\s*RaceNumber\s*=\s*(\d+)\s*$", contents,
                flags=re.MULTILINE,
            )
            if match is None:
                raise RuntimeError(f"missing RaceNumber in {definition}")
            cls.race_numbers.append(int(match.group(1)))
        if len(set(cls.race_numbers)) != cls.definition_count:
            raise RuntimeError("duplicate RaceNumber in original .mon definitions")

        cls._temporary_files = []
        try:
            source_file = tempfile.NamedTemporaryFile(
                mode="w", encoding="utf-8", suffix=".cpp",
                prefix="tibiaesp-monster-catalog-", dir=temporary_parent(),
                delete=False,
            )
            with source_file:
                source_file.write(HARNESS_SOURCE)
            harness = Path(source_file.name)
            cls._temporary_files.append(harness)
            executable = harness.with_suffix(
                ".exe" if os.name == "nt" else ".bin"
            )
            cls._temporary_files.append(executable)
            cls.executable = executable

            cls._environment = os.environ.copy()
            cls._environment["PATH"] = (
                str(compiler.parent) + os.pathsep
                + cls._environment.get("PATH", "")
            )
            if temporary_parent():
                cls._environment["TEMP"] = temporary_parent()
                cls._environment["TMP"] = temporary_parent()

            command = [
                str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra",
                "-pedantic", "-I", str(SERVER_ROOT), str(harness),
                str(CATALOG_SOURCE), "-o", str(executable),
            ]
            compiled = subprocess.run(
                command, check=False, env=cls._environment,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            if compiled.returncode:
                raise RuntimeError(
                    "monster catalogue harness compilation failed:\n"
                    + compiled.stderr
                )
            completed = subprocess.run(
                [str(executable), str(MAP_ROOT),
                 *(str(race) for race in cls.race_numbers)], check=False,
                env=cls._environment, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE, text=True,
            )
            if completed.returncode:
                raise RuntimeError(
                    "monster catalogue harness failed:\n" + completed.stderr
                )
            cls.values = {}
            for line in completed.stdout.splitlines():
                name, raw_values = line.split("=", 1)
                cls.values[name] = tuple(
                    int(value) for value in raw_values.split(",")
                )
        except Exception:
            cls._cleanup_temporary_files()
            raise

    @classmethod
    def tearDownClass(cls):
        cls._cleanup_temporary_files()

    @classmethod
    def _cleanup_temporary_files(cls):
        for path in reversed(getattr(cls, "_temporary_files", ())):
            try:
                path.unlink()
            except FileNotFoundError:
                pass

    def run_home_fixture(self, contents):
        fixture_parent = Path(temporary_parent() or REPO_ROOT)
        fixture_root = fixture_parent / (
            ".tibiaesp-monster-homes-" + uuid.uuid4().hex
        )
        fixture_root.mkdir()
        try:
            dat_root = fixture_root / "dat"
            dat_root.mkdir()
            (dat_root / "monster.db").write_text(
                contents, encoding="latin-1"
            )
            completed = subprocess.run(
                [str(self.executable), "--home-check", str(MAP_ROOT),
                 str(fixture_root)],
                check=False, env=self._environment,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
        finally:
            shutil.rmtree(fixture_root, ignore_errors=True)
        self.assertEqual(
            completed.returncode, 0,
            "monster-home fixture harness failed:\n" + completed.stderr,
        )
        line = next(
            (line for line in completed.stdout.splitlines()
             if line.startswith("home_check=")),
            None,
        )
        self.assertIsNotNone(
            line, "monster-home fixture harness emitted no result"
        )
        return tuple(int(value) for value in line.split("=", 1)[1].split(","))

    def test_indexes_every_definition_without_eager_loading(self):
        self.assertEqual(self.definition_count, 159)
        self.assertEqual(self.values["initial"], (1, self.definition_count, 0))

    def test_indexes_real_world_homes_without_loading_definitions(self):
        # The server indexes the complete CipSoft monster.db (all of Tibia,
        # not only Rookgaard) while still loading no .mon definition.
        self.assertEqual(self.values["home_catalog"], (1, 9615, 0))

    def test_real_rat_homes_match_source_data(self):
        # 170 rat homes / 362 rats world wide; the first in sorted order is
        # the Rookgaard sewer home from the original file.
        self.assertEqual(
            self.values["rat_homes"],
            (170, 362, 1, 21, 32097, 32211, 8, 50, 2, 400),
        )

    def test_home_source_terminal_zero_accepts_trailing_comment(self):
        self.assertEqual(
            self.run_home_fixture(
                "21 32097 32211 8 50 2 400\n"
                "0 # zero for end of file\n"
                "this malformed record must not be parsed\n"
            ),
            (1, 1, 1, 0),
        )

    def test_out_of_scope_home_is_ignored_before_field_range_checks(self):
        self.assertEqual(
            self.run_home_fixture(
                "21 32097 32211 8 50 2 400\n"
                "21 70000 70000 8 5000 1 600\n"
                "0 # zero for end of file\n"
            ),
            (1, 1, 1, 0),
        )

    def test_malformed_in_scope_home_rejects_the_catalogue(self):
        self.assertEqual(
            self.run_home_fixture(
                "21 32097 32211 8 50 2 400\n"
                "21 32098 32211 8 50 1\n"
                "0 # zero for end of file\n"
            ),
            (0, 0, 0, 0),
        )

    def test_rat_identity_and_classic_combat_fields(self):
        self.assertEqual(
            self.values["rat_identity"],
            (1, 1, 21, 21, 0, 0, 0, 0, 0),
        )
        self.assertEqual(
            self.values["rat_combat"],
            (3994, 3994, 1, 5, 200, 5, 7, 3, 1, 0, 100, 0, 0, 0),
        )
        self.assertEqual(
            self.values["rat_skills"],
            (20, 20, 27, 134, 15, 1, 20, 1, 27, 1, 15),
        )

    def test_rat_loot_matches_original_definition(self):
        self.assertEqual(
            self.values["rat_loot"],
            (3, 3607, 1, 400, 3031, 4, 700, 3492, 3, 500),
        )

    def test_repeated_name_and_race_lookups_share_one_cached_parse(self):
        self.assertEqual(self.values["rat_cache"], (1, 1, 1, 1))

    def test_case_insensitive_spaced_name_and_file_stem_lookup(self):
        self.assertEqual(self.values["spaced_name"], (1, 1, 56, 2, 2, 1))

    def test_unknown_lookup_does_not_load_any_definition(self):
        self.assertEqual(self.values["unknown"], (1, 1, 2))

    def test_human_combat_and_capacity_baseline(self):
        self.assertEqual(self.values["human_baseline"], (7, 5, 0, 400, 10))

    def test_every_indexed_definition_parses_once_and_remains_cached(self):
        self.assertEqual(
            self.values["all_definitions"], (0, self.definition_count)
        )


if __name__ == "__main__":
    unittest.main()
