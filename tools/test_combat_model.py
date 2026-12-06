#!/usr/bin/env python3
"""Focused regression tests for the deterministic C++98 combat model.

The production module deliberately has no test-only entry points.  These
tests therefore build a tiny harness in the system temporary directory and
exercise the same public API that game_session.cpp uses.
"""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]
SERVER_ROOT = REPO_ROOT / "server"
MAP_ROOT = REPO_ROOT / "data" / "realots-map"
MODEL_SOURCE = SERVER_ROOT / "combat_model.cpp"
INVENTORY_SOURCE = SERVER_ROOT / "inventory.cpp"
MONSTER_SOURCE = SERVER_ROOT / "monster_catalog.cpp"
WORLD_MAP_SOURCE = SERVER_ROOT / "world_map.cpp"
NETMSG_SOURCE = SERVER_ROOT / "netmsg.cpp"
FLUIDS_SOURCE = SERVER_ROOT / "fluids.cpp"
MINIZ_SOURCE = SERVER_ROOT / "miniz.c"


HARNESS_SOURCE = r"""
#include "combat_model.h"
#include "inventory.h"
#include "monster_catalog.h"
#include "world_map.h"
#include <iostream>

static void print_damage(const char* name, const CombatDamageResult& value)
{
    std::cout << name << '=' << value.attack_roll << ','
              << value.defense_roll << ',' << value.armor_roll << ','
              << value.damage << ',' << (unsigned)value.block_type << '\n';
}

int main(int argc, char** argv)
{
    if (argc != 2 || !world_map_init(argv[1], 32097, 32219, 7) ||
        !monster_catalog_init(argv[1])) {
        return 20;
    }
    const MonsterDefinition* human = monster_catalog_find_race(1);
    if (!human || human->attack < 0 || human->defend < 0 || human->armor < 0) {
        return 21;
    }
    inventory_set_race_combat((uint8_t)human->attack,
                              (uint8_t)human->defend,
                              (uint8_t)human->armor);
    std::cout << "attack="
              << combat_attack_roll(10, 14, COMBAT_FIGHT_ATTACK, 99, 99)
              << ','
              << combat_attack_roll(10, 14, COMBAT_FIGHT_BALANCED, 99, 99)
              << ','
              << combat_attack_roll(10, 14, COMBAT_FIGHT_DEFENSIVE, 99, 99)
              << '\n';
    std::cout << "defense="
              << combat_defense_roll(10, 15, COMBAT_FIGHT_ATTACK, 99, 99)
              << ','
              << combat_defense_roll(10, 15, COMBAT_FIGHT_BALANCED, 99, 99)
              << ','
              << combat_defense_roll(10, 15, COMBAT_FIGHT_DEFENSIVE, 99, 99)
              << '\n';
    std::cout << "armor="
              << combat_armor_reduction(0, 7) << ','
              << combat_armor_reduction(1, 7) << ','
              << combat_armor_reduction(4, 0) << ','
              << combat_armor_reduction(4, 1) << ','
              << combat_armor_reduction(5, 5) << '\n';

    CombatRandomRolls rolls;
    rolls.attack_a = 99;
    rolls.attack_b = 99;
    rolls.defense_a = 50;
    rolls.defense_b = 50;
    rolls.armor = 1;
    print_damage("pvp", combat_resolve_melee(
        20, 30, COMBAT_FIGHT_ATTACK,
        10, 10, COMBAT_FIGHT_BALANCED,
        4, 1, rolls));

    rolls.attack_a = 50;
    rolls.attack_b = 50;
    rolls.defense_a = 99;
    rolls.defense_b = 99;
    rolls.armor = 0;
    print_damage("defense_block", combat_resolve_melee(
        10, 10, COMBAT_FIGHT_BALANCED,
        10, 20, COMBAT_FIGHT_DEFENSIVE,
        0, 0, rolls));

    rolls.defense_a = 0;
    rolls.defense_b = 0;
    print_damage("armor_block", combat_resolve_melee(
        10, 10, COMBAT_FIGHT_BALANCED,
        10, 0, COMBAT_FIGHT_BALANCED,
        10, 0, rolls));

    static InventoryStore store;
    InventoryState inventory;
    inventory_store_init(&store);
    if (!inventory_state_init(&inventory, &store)) {
        return 2;
    }
    InventoryCombatStats equipped = inventory_combat_stats(&inventory);
    std::cout << "equipped="
              << (unsigned)equipped.attack_skill << ','
              << (unsigned)equipped.defense_skill << ','
              << (unsigned)equipped.attack << ','
              << (unsigned)equipped.defense << ','
              << (unsigned)equipped.armor << ','
              << (unsigned)equipped.has_shield << ','
              << combat_defense_roll(10, equipped.defense + 1u,
                                     COMBAT_FIGHT_BALANCED, 99, 99) << ','
              << combat_defense_roll(10, equipped.defense,
                                     COMBAT_FIGHT_BALANCED, 99, 99)
              << '\n';

    /* Empty both hands while retaining body armor.  This mirrors the live
     * armor-only regression without relying on private item-type ids. */
    inventory.slots[5].type = 0;
    inventory.slots[6].type = 0;
    InventoryCombatStats armor_only = inventory_combat_stats(&inventory);
    std::cout << "armor_only="
              << (unsigned)armor_only.attack_skill << ','
              << (unsigned)armor_only.defense_skill << ','
              << (unsigned)armor_only.attack << ','
              << (unsigned)armor_only.defense << ','
              << (unsigned)armor_only.armor << ','
              << (unsigned)armor_only.has_shield << '\n';
    rolls.attack_a = 99;
    rolls.attack_b = 99;
    rolls.defense_a = 0;
    rolls.defense_b = 0;
    rolls.armor = 0;
    print_damage("armor_only_block", combat_resolve_melee(
        10, equipped.attack, COMBAT_FIGHT_DEFENSIVE,
        0, 0, COMBAT_FIGHT_BALANCED,
        armor_only.armor, 0, rolls));

    std::cout << "xp_thresholds="
              << combat_experience_for_level(1) << ','
              << combat_experience_for_level(2) << ','
              << combat_experience_for_level(3) << ','
              << combat_experience_for_level(4) << ','
              << combat_experience_for_level(8) << '\n';
    std::cout << "xp_lookup="
              << combat_level_for_experience(399) << ','
              << combat_level_for_experience(400) << ','
              << (unsigned)combat_level_percent(2, 150) << '\n';

    CombatLevelState level;
    level.level = 1;
    level.experience = 0;
    const uint32_t first_levels = combat_add_experience(&level, 200);
    const uint32_t second_levels = combat_add_experience(&level, 200);
    std::cout << "xp_add=" << first_levels << ',' << second_levels << ','
              << level.level << ',' << level.experience << '\n';

    const uint32_t capacity_levels[] = {0, 1, 7, 8, 9, 25, 100, 500};
    for (uint8_t vocation = 1; vocation <= 8; ++vocation) {
        std::cout << "capacity_voc_" << (unsigned)vocation << '=';
        for (unsigned i = 0; i < sizeof(capacity_levels) / sizeof(capacity_levels[0]); ++i) {
            if (i != 0) std::cout << ',';
            /* Espgard's source human curve has no capacity growth. */
            std::cout << combat_capacity_hundredths(capacity_levels[i], vocation, 400, 0);
        }
        std::cout << '\n';
    }
    std::cout << "capacity_source="
              << combat_capacity_hundredths(0, 0, 400, 10) << ','
              << combat_capacity_hundredths(8, 0, 400, 10) << ','
              << combat_capacity_hundredths(500, 0, 400, 0) << ','
              << combat_capacity_hundredths(25, 9, 123, 7) << ','
              << combat_capacity_hundredths(25, 255, 123, 7) << ','
              << combat_capacity_hundredths(25, 1, 123, 7) << '\n';
    std::cout << "capacity_saturation="
              << combat_capacity_hundredths(~(uint32_t)0, 1, 400, 10) << ','
              << combat_capacity_hundredths(~(uint32_t)0, 3, 400, 10) << ','
              << combat_capacity_hundredths(~(uint32_t)0, 0,
                                             ~(uint32_t)0, ~(uint32_t)0) << ','
              << combat_capacity_hundredths(1, 0, 42949672u, 10) << ','
              << combat_capacity_hundredths(1, 0, 42949673u, 10) << '\n';

    std::cout << "skill_required="
              << combat_skill_required_tries(COMBAT_SKILL_FIST, 10) << ','
              << combat_skill_required_tries(COMBAT_SKILL_FIST, 11) << ','
              << combat_skill_required_tries(COMBAT_SKILL_FIST, 12) << ','
              << combat_skill_required_tries(COMBAT_SKILL_DISTANCE, 10) << ','
              << combat_skill_required_tries(COMBAT_SKILL_DISTANCE, 11) << ','
              << combat_skill_required_tries(COMBAT_SKILL_SHIELDING, 10) << ','
              << combat_skill_required_tries(COMBAT_SKILL_FISHING, 10) << ','
              << combat_skill_required_tries(COMBAT_SKILL_FISHING, 11)
              << '\n';
    std::cout << "skill_percent="
              << (unsigned)combat_skill_percent(COMBAT_SKILL_FIST, 10, 25)
              << ','
              << (unsigned)combat_skill_percent(COMBAT_SKILL_FIST, 12, 62)
              << '\n';

    CombatSkillState skill;
    skill.level = 10;
    skill.tries = 0;
    const uint16_t gained = combat_add_skill_tries(
        COMBAT_SKILL_FIST, &skill, 187);
    std::cout << "skill_add=" << gained << ',' << skill.level << ','
              << skill.tries << ','
              << (unsigned)combat_skill_percent(
                     COMBAT_SKILL_FIST, skill.level, skill.tries)
              << '\n';

    std::cout << "death_decrease="
              << combat_decrease_percent(0, 10) << ','
              << combat_decrease_percent(9, 10) << ','
              << combat_decrease_percent(10, 10) << ','
              << combat_decrease_percent(99, 10) << ','
              << combat_decrease_percent(100, 10) << ','
              << combat_decrease_percent(~(uint64_t)0, 10) << ','
              << combat_decrease_percent(1234, 255) << '\n';

    CombatLevelState death_level;
    death_level.level = 4;
    death_level.experience = 400;
    CombatSkillState death_skills[COMBAT_SKILL_COUNT];
    for (int i = 0; i < COMBAT_SKILL_COUNT; ++i) {
        death_skills[i].level = 10;
        death_skills[i].tries = 9;
    }
    death_skills[COMBAT_SKILL_FIST].level = 12;
    death_skills[COMBAT_SKILL_FIST].tries = 62;
    death_skills[COMBAT_SKILL_DISTANCE].level = 11;
    death_skills[COMBAT_SKILL_DISTANCE].tries = 20;
    combat_apply_death_penalty(&death_level, death_skills,
                               COMBAT_SKILL_COUNT, 10);
    std::cout << "death_state=" << death_level.level << ','
              << death_level.experience << ','
              << death_skills[COMBAT_SKILL_FIST].level << ','
              << death_skills[COMBAT_SKILL_FIST].tries << ','
              << death_skills[COMBAT_SKILL_DISTANCE].level << ','
              << death_skills[COMBAT_SKILL_DISTANCE].tries << ','
              << death_skills[COMBAT_SKILL_CLUB].level << ','
              << death_skills[COMBAT_SKILL_CLUB].tries << '\n';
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
    configured = os.environ.get("TIBIAESP_TEST_TMP")
    if configured:
        return configured
    return None


class CombatModelTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = find_gxx()
        if compiler is None:
            raise unittest.SkipTest("g++ is required for combat model tests")
        if not (MAP_ROOT / "dat" / "objects.srv").is_file():
            raise unittest.SkipTest(
                "data/realots-map/dat/objects.srv is required"
            )

        cls._temporary_files = []
        try:
            source_file = tempfile.NamedTemporaryFile(
                mode="w", encoding="utf-8", suffix=".cpp",
                prefix="tibiaesp-combat-model-", dir=temporary_parent(),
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

            # MinGW/MSYS2 compiler and test executable must resolve DLLs from
            # the same runtime family (not an older MSVCRT/MINGW directory).
            cls._environment = os.environ.copy()
            cls._environment["PATH"] = (
                str(compiler.parent) + os.pathsep +
                cls._environment.get("PATH", "")
            )
            if temporary_parent():
                cls._environment["TEMP"] = temporary_parent()
                cls._environment["TMP"] = temporary_parent()
            command = [
                str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra",
                "-pedantic", "-I", str(SERVER_ROOT), str(harness),
                str(MODEL_SOURCE), str(INVENTORY_SOURCE),
                str(MONSTER_SOURCE),
                str(WORLD_MAP_SOURCE), str(NETMSG_SOURCE), str(FLUIDS_SOURCE),
                str(MINIZ_SOURCE), str(SERVER_ROOT / "net.cpp"),
                "-o", str(executable),
            ] + (["-lws2_32"] if os.name == "nt" else []) + [
            ]
            compiled = subprocess.run(
                command, check=False, env=cls._environment,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            if compiled.returncode:
                raise RuntimeError(
                    "combat model harness compilation failed:\n" +
                    compiled.stderr
                )
            completed = subprocess.run(
                [str(executable), str(MAP_ROOT)], check=False,
                env=cls._environment,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            if completed.returncode:
                raise RuntimeError(
                    "combat model harness failed with code %d:\n%s%s" %
                    (completed.returncode, completed.stdout,
                     completed.stderr)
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

    def test_attack_and_defense_stances_use_triangular_integer_rolls(self):
        self.assertEqual(self.values["attack"], (15, 13, 7))
        self.assertEqual(self.values["defense"], (8, 14, 26))

    def test_armor_and_pvp_resolution_vectors(self):
        self.assertEqual(self.values["armor"], (0, 1, 2, 3, 3))
        self.assertEqual(self.values["pvp"], (53, 5, 3, 22, 0))
        self.assertEqual(self.values["defense_block"], (5, 35, 0, 0, 1))
        self.assertEqual(self.values["armor_block"], (5, 0, 5, 0, 2))

    def test_equipment_defense_bonus_and_armor_only_block(self):
        # Starter sword+shield uses shielding defense 14, with the classic
        # equipped-item +1 applied before the triangular defense roll.
        self.assertEqual(self.values["equipped"],
                         (2, 5, 14, 14, 16, 1, 14, 13))
        # With empty hands both attack and defense use the human race values
        # loaded from mon/human.mon (Attack=7, Defense=5).
        self.assertEqual(self.values["armor_only"], (0, 0, 7, 5, 16, 0))
        self.assertEqual(self.values["armor_only_block"], (7, 0, 8, 0, 2))

    def test_experience_threshold_lookup_percent_and_add(self):
        self.assertEqual(self.values["xp_thresholds"], (0, 100, 200, 400, 4200))
        self.assertEqual(self.values["xp_lookup"], (3, 4, 50))
        self.assertEqual(self.values["xp_add"], (2, 1, 4, 400))

    def test_skill_requirements_percent_and_multi_level_add(self):
        self.assertEqual(
            self.values["skill_required"],
            (50, 75, 112, 30, 60, 100, 20, 22),
        )
        self.assertEqual(self.values["skill_percent"], (50, 55))
        self.assertEqual(self.values["skill_add"], (2, 12, 62, 55))

    def test_capacity_grows_by_vocation_and_level_on_all_maps(self):
        for vocation in range(1, 9):
            gain = (25, 20, 10, 10)[(vocation - 1) % 4]
            expected = (40000, 40000, 46000, 47000) + tuple(
                (470 + (level - 8) * gain) * 100
                for level in (9, 25, 100, 500)
            )
            with self.subTest(vocation=vocation):
                self.assertEqual(self.values[f"capacity_voc_{vocation}"], expected)

    def test_capacity_preserves_source_curve_for_vocationless_characters(self):
        self.assertEqual(self.values["capacity_source"],
                         (40000, 47000, 40000, 29100, 29100, 89500))

    def test_capacity_saturates_without_intermediate_overflow(self):
        self.assertEqual(self.values["capacity_saturation"],
                         (4294967295, 4294967295, 4294967295,
                          4294967200, 4294967295))

    def test_death_loss_uses_floor_and_saturates_percent(self):
        self.assertEqual(
            self.values["death_decrease"],
            (0, 9, 9, 90, 90, 16602069666338596454, 0),
        )

    def test_death_penalty_can_cross_level_and_skill_boundaries(self):
        # 400 XP loses floor(40) and consequently drops level 4 to 3.
        # Fist total progress is 50 + 75 + 62 = 187; after losing 18 it
        # remains level 12 with 44 tries. Distance total is 30 + 20 = 50,
        # and becomes level 11 with 15 tries. Nine club tries lose zero.
        self.assertEqual(
            self.values["death_state"],
            (3, 360, 12, 44, 11, 15, 10, 9),
        )


if __name__ == "__main__":
    unittest.main()
