#!/usr/bin/env python3
"""Regression tests for objects.srv-backed inventory metadata and weight."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]
SERVER_ROOT = REPO_ROOT / "server"
MAP_ROOT = REPO_ROOT / "data" / "realots-map"


HARNESS_SOURCE = r"""
#include "inventory.h"
#include "monster_catalog.h"
#include "world_map.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

static InventoryItem make_item(unsigned id, unsigned subtype)
{
    InventoryItem item;
    if (!inventory_make_item((uint16_t)id, (uint8_t)subtype, &item)) {
        std::exit(10);
    }
    return item;
}

int main(int argc, char** argv)
{
    if (argc != 2 || !world_map_init(argv[1], 32097, 32219, 7) ||
        !monster_catalog_init(argv[1])) {
        return 2;
    }
    const MonsterDefinition* human = monster_catalog_find_race(1);
    if (!human || human->attack < 0 || human->defend < 0 || human->armor < 0) {
        return 3;
    }
    inventory_set_race_combat((uint8_t)human->attack,
                              (uint8_t)human->defend,
                              (uint8_t)human->armor);

    WorldMapEquipmentInfo sword;
    WorldMapEquipmentInfo helmet;
    WorldMapEquipmentInfo arrow;
    if (!world_map_item_equipment_info(3264, &sword) ||
        !world_map_item_equipment_info(3351, &helmet) ||
        !world_map_item_equipment_info(3447, &arrow)) {
        return 3;
    }
    std::cout << "sword=" << sword.weight << ','
              << (unsigned)sword.weapon_type << ','
              << (unsigned)sword.attack << ',' << (unsigned)sword.defense
              << ',' << sword.flags << '\n';
    std::cout << "helmet=" << helmet.weight << ','
              << (unsigned)helmet.body_position << ','
              << (unsigned)helmet.armor << ',' << helmet.flags << '\n';
    std::cout << "arrow=" << arrow.weight << ','
              << (unsigned)arrow.attack << ','
              << (unsigned)arrow.ammo_type << ',' << arrow.flags << '\n';
    std::cout << "containers="
              << (unsigned)world_map_container_capacity(2853) << ','
              << (unsigned)world_map_container_capacity(2854) << '\n';
    std::cout << "text_ranges="
              << (unsigned)world_map_item_read_range(2012) << ','
              << (unsigned)world_map_item_read_range(2597) << ','
              << (unsigned)world_map_item_read_range(2816) << '\n';
    int8_t dx = 0;
    int8_t dy = 0;
    int8_t dz = 0;
    int trapdoor = world_map_collision_displacement(411, &dx, &dy, &dz);
    std::cout << "trapdoor_move=" << trapdoor << ',' << (int)dx << ','
              << (int)dy << ',' << (int)dz << '\n';
    dx = dy = dz = 0;
    int stair = world_map_collision_displacement(1958, &dx, &dy, &dz);
    std::cout << "stair_move=" << stair << ',' << (int)dx << ','
              << (int)dy << ',' << (int)dz << '\n';

    InventoryStore store;
    InventoryState state;
    inventory_store_init(&store);
    if (!inventory_state_init(&state, &store)) {
        return 4;
    }
    InventoryCombatStats starter = inventory_combat_stats(&state);
    std::cout << "starter=" << (unsigned)starter.attack_skill << ','
              << (unsigned)starter.defense_skill << ','
              << (unsigned)starter.attack << ','
              << (unsigned)starter.defense << ','
              << (unsigned)starter.armor << ','
              << (unsigned)starter.has_shield << ','
              << (unsigned)starter.range << ','
              << inventory_total_weight(&state) << '\n';

    InventoryItem arrows = make_item(3447, 100);
    std::cout << "partial_weight="
              << inventory_item_complete_weight(&store, &arrows, 20) << '\n';

    InventoryItem berries = make_item(3588, 3);
    uint16_t food_seconds = 0;
    const char* food_sound = 0;
    int remove_food = 0;
    int ate_berry = inventory_consume_food_item(
        &berries, 1200, &food_seconds, &food_sound, &remove_food);
    std::cout << "floor_food=" << ate_berry << ','
              << (unsigned)berries.subtype << ',' << food_seconds << ','
              << remove_food << ','
              << (food_sound && std::strcmp(food_sound, "Munch.") == 0)
              << '\n';

    std::cout << "light_metadata="
              << (unsigned)world_map_item_brightness(2920) << ','
              << (unsigned)world_map_item_light_color(2920) << ','
              << (unsigned)world_map_item_brightness(2921) << ','
              << (unsigned)world_map_item_light_color(2921) << ','
              << (unsigned)world_map_item_brightness(3047) << ','
              << (unsigned)world_map_item_light_color(3047) << '\n';

    InventoryItem torch = make_item(2920, 0);
    int torch_on = inventory_toggle_light_item(&torch, 1000u);
    uint32_t torch_first_deadline = torch.expires_at_ms;
    int torch_off = inventory_toggle_light_item(&torch, 101000u);
    uint16_t torch_paused_type = torch.type;
    uint32_t torch_paused = torch.expires_at_ms;
    int torch_resume = inventory_toggle_light_item(&torch, 201000u);
    uint16_t torch_resumed_type = torch.type;
    uint32_t torch_resumed_deadline = torch.expires_at_ms;
    int torch_early_decay = inventory_decay_item(
        &store, &torch, torch_resumed_deadline - 1u);
    int torch_decay = inventory_decay_item(
        &store, &torch, torch_resumed_deadline);
    std::cout << "torch_chain=" << torch_on << ',' << torch_first_deadline
              << ',' << torch_off << ',' << torch_paused_type << ','
              << torch_paused << ',' << torch_resume << ','
              << torch_resumed_type << ',' << torch_resumed_deadline << ','
              << torch_early_decay << ',' << torch_decay << ',' << torch.type
              << ',' << torch.expires_at_ms << '\n';

    InventoryItem wand = make_item(3046, 0);
    int wand_on = inventory_toggle_light_item(&wand, 2000u);
    uint32_t wand_deadline = wand.expires_at_ms;
    int wand_off = inventory_toggle_light_item(&wand, 1002000u);
    uint16_t wand_paused_type = wand.type;
    uint32_t wand_paused = wand.expires_at_ms;
    int wand_paused_decay = inventory_decay_item(&store, &wand, 4000000u);
    int wand_resume = inventory_toggle_light_item(&wand, 1502000u);
    uint16_t wand_resumed_type = wand.type;
    uint32_t wand_resumed_deadline = wand.expires_at_ms;
    int wand_early_decay = inventory_decay_item(
        &store, &wand, wand_resumed_deadline - 1u);
    int wand_decay = inventory_decay_item(
        &store, &wand, wand_resumed_deadline);
    std::cout << "wand_chain=" << wand_on << ',' << wand_deadline << ','
              << wand_off << ',' << wand_paused_type << ',' << wand_paused
              << ',' << wand_paused_decay << ',' << wand_resume << ','
              << wand_resumed_type << ',' << wand_resumed_deadline << ','
              << wand_early_decay << ',' << wand_decay << ',' << wand.type
              << ',' << wand.expires_at_ms << '\n';

    inventory_state_clear(&state);
    InventoryItem equipped_torch = make_item(2920, 0);
    int equipped_on = inventory_toggle_light_item(&equipped_torch, 3000u);
    int equipped_put = inventory_put(
        &state, 0xFFFF, 10, 0, &equipped_torch);
    uint8_t equipped_color = 0;
    uint8_t equipped_level = inventory_equipped_light(
        &state, &equipped_color);
    std::cout << "equipped_light=" << equipped_on << ',' << equipped_put
              << ',' << (unsigned)equipped_level << ','
              << (unsigned)equipped_color << '\n';
    inventory_state_clear(&state);
    InventoryCombatStats unarmed = inventory_combat_stats(&state);
    std::cout << "unarmed=" << (unsigned)unarmed.attack << ','
              << (unsigned)unarmed.defense << ','
              << (unsigned)unarmed.armor << '\n';
    InventoryItem sword_item = make_item(3264, 0);
    InventoryItem rope = make_item(3003, 0);
    InventoryItem two_handed = make_item(3281, 0);
    InventoryItem shield = make_item(3412, 0);
    InventoryItem spear = make_item(3277, 1);
    std::cout << "slots="
              << inventory_put(&state, 0xFFFF, 1, 0, &sword_item) << ','
              << inventory_put(&state, 0xFFFF, 10, 0, &rope) << ','
              << inventory_put(&state, 0xFFFF, 5, 0, &two_handed) << ','
              << inventory_put(&state, 0xFFFF, 6, 0, &shield) << '\n';

    inventory_state_clear(&state);
    std::cout << "one_weapon="
              << inventory_put(&state, 0xFFFF, 5, 0, &sword_item) << ','
              << inventory_put(&state, 0xFFFF, 6, 0, &spear) << '\n';

    inventory_state_clear(&state);
    InventoryItem bow = make_item(3350, 0);
    InventoryItem ammo = make_item(3447, 20);
    int bow_put = inventory_put(&state, 0xFFFF, 5, 0, &bow);
    int ammo_put = inventory_put(&state, 0xFFFF, 10, 0, &ammo);
    std::cout << "ranged_put=" << bow_put << ',' << ammo_put << '\n';
    InventoryCombatStats ranged = inventory_combat_stats(&state);
    std::cout << "ranged=" << (unsigned)ranged.attack_skill << ','
              << (unsigned)ranged.attack << ','
              << (unsigned)ranged.defense << ','
              << (unsigned)ranged.range << '\n';

    inventory_state_clear(&state);
    if (!inventory_state_init(&state, &store)) {
        return 5;
    }
    uint8_t packet[4096];
    NetMsgWriter writer;
    nmw_init(&writer, packet, sizeof(packet));
    if (!inventory_open(&state, &writer, 0xFFFF, 3, 0, 2854, 0)) {
        return 6;
    }
    InventoryItem corpse_contents[1];
    corpse_contents[0] = make_item(3358, 0);
    InventoryItem corpse;
    if (!inventory_make_container(&store, 4240, corpse_contents, 1, &corpse) ||
        !inventory_open_world(&state, &writer, &corpse, 4240, 1)) {
        return 7;
    }
    uint32_t added = 0;
    uint32_t removed = 0;
    int inbound = inventory_move_weight_change(
        &state, 0xFFFF, 0x41, 0, 3358, 0,
        0xFFFF, 0x40, 0xFF, 1, &added, &removed);
    std::cout << "world_in=" << inbound << ',' << added << ',' << removed
              << ',' << inventory_position_is_owned(&state, 0xFFFF, 0x41)
              << ',' << inventory_position_is_owned(&state, 0xFFFF, 0x40)
              << '\n';
    int outbound = inventory_move_weight_change(
        &state, 0xFFFF, 0x40, 0, 3003, 0,
        0xFFFF, 0x41, 0xFF, 1, &added, &removed);
    std::cout << "world_out=" << outbound << ',' << added << ',' << removed
              << '\n';
    inventory_state_clear(&state);
    inventory_release_item(&store, &corpse);

    InventoryItem locker_contents[INVENTORY_CONTAINER_MAX];
    for (unsigned i = 0; i < INVENTORY_CONTAINER_MAX; ++i) {
        locker_contents[i] = make_item(3003, 0);
    }
    InventoryItem locker;
    InventoryItem carried_rope = make_item(3003, 0);
    if (!inventory_make_container(
            &store, 3497, locker_contents, INVENTORY_CONTAINER_MAX, &locker) ||
        !inventory_put(&state, 0xFFFF, 10, 0, &carried_rope)) {
        return 8;
    }
    nmw_init(&writer, packet, sizeof(packet));
    if (!inventory_open_world(&state, &writer, &locker, 3497, 0)) {
        return 9;
    }
    unsigned name_length = (unsigned)packet[4] |
                           ((unsigned)packet[5] << 8);
    unsigned wire_capacity = packet[6 + name_length];
    nmw_init(&writer, packet, sizeof(packet));
    int full_move = inventory_move(
        &state, &writer, 0xFFFF, 10, 0, 3003, 0,
        0xFFFF, 0x40, 0xFF, 1);
    std::cout << "bounded_container="
              << (unsigned)world_map_container_capacity(3497) << ','
              << wire_capacity << ',' << full_move << ','
              << (inventory_find(&state, 0xFFFF, 10, 0) != 0) << ','
              << (unsigned)store.containers[locker.container].size << '\n';
    inventory_state_clear(&state);
    inventory_release_item(&store, &locker);

    InventoryItem outer_corpse;
    InventoryItem inner_corpse;
    if (!inventory_make_container(&store, 4240, 0, 0, &outer_corpse) ||
        !inventory_make_container(&store, 4240, 0, 0, &inner_corpse)) {
        return 10;
    }
    nmw_init(&writer, packet, sizeof(packet));
    if (!inventory_open_world(&state, &writer, &outer_corpse, 4240, 0)) {
        return 11;
    }
    int nested_corpse = inventory_put(
        &state, 0xFFFF, 0x40, 0xFF, &inner_corpse);
    std::cout << "world_non_takeable="
              << world_map_item_is_takeable(inner_corpse.type) << ','
              << nested_corpse << ','
              << (unsigned)store.containers[outer_corpse.container].size
              << '\n';
    inventory_state_clear(&state);
    inventory_release_item(&store, &outer_corpse);

    char first_name[64];
    char cached_name[64];
    char missing_name[64];
    char objects_path[1024];
    char hidden_path[1024];
    std::snprintf(objects_path, sizeof(objects_path),
                  "%s/dat/objects.srv", argv[1]);
    std::snprintf(hidden_path, sizeof(hidden_path),
                  "%s/dat/objects.srv.hidden", argv[1]);
    int first_name_ok = world_map_item_name(
        3497, first_name, sizeof(first_name));
    int hidden = std::rename(objects_path, hidden_path) == 0;
    int cached_name_ok = hidden ? world_map_item_name(
        3497, cached_name, sizeof(cached_name)) : 0;
    int missing_name_ok = hidden ? world_map_item_name(
        3498, missing_name, sizeof(missing_name)) : 1;
    uint16_t missing_action = hidden ? world_map_change_target(1629) : 1;
    int restored = hidden && std::rename(hidden_path, objects_path) == 0;
    uint16_t recovered_action = restored ? world_map_change_target(1629) : 0;
    std::cout << "catalog_io_cache=" << first_name_ok << ',' << hidden << ','
              << cached_name_ok << ','
              << (std::strcmp(first_name, cached_name) == 0) << ','
              << missing_name_ok << ',' << missing_action << ','
              << restored << ',' << recovered_action << '\n';
    if (!restored) {
        return 12;
    }
    return 0;
}
"""


def find_gxx():
    candidates = []
    configured = os.environ.get("CXX")
    if configured:
        candidates.append(shutil.which(configured) or configured)
    candidates.extend((
        shutil.which("g++"),
        Path("C:/msys64/ucrt64/bin/g++.exe"),
        Path("W:/TOOLS/msys64/ucrt64/bin/g++.exe"),
    ))
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return Path(candidate).resolve()
    return None


class InventoryCatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = find_gxx()
        if compiler is None:
            raise unittest.SkipTest("g++ is required for inventory tests")
        if not (MAP_ROOT / "dat" / "objects.srv").is_file():
            raise unittest.SkipTest("original objects.srv fixture is required")
        if not (MAP_ROOT / "dat" / "moveuse.dat").is_file():
            raise unittest.SkipTest("original moveuse.dat fixture is required")
        if not (MAP_ROOT / "origmap" / "1003-1006-07.sec").is_file():
            raise unittest.SkipTest("original temple sector fixture is required")
        cls.paths = []
        cls.addClassCleanup(cls._cleanup_paths)
        fixture_root = REPO_ROOT / (
            ".inventory-catalog-%d-%x" % (os.getpid(), id(cls))
        )
        fixture_root.mkdir()
        cls.addClassCleanup(shutil.rmtree, fixture_root, True)
        (fixture_root / "dat").mkdir()
        (fixture_root / "origmap").mkdir()
        (fixture_root / "mon").mkdir()
        shutil.copy2(MAP_ROOT / "dat" / "objects.srv",
                     fixture_root / "dat" / "objects.srv")
        shutil.copy2(MAP_ROOT / "dat" / "moveuse.dat",
                     fixture_root / "dat" / "moveuse.dat")
        shutil.copy2(MAP_ROOT / "origmap" / "1003-1006-07.sec",
                     fixture_root / "origmap" / "1003-1006-07.sec")
        shutil.copy2(MAP_ROOT / "mon" / "human.mon",
                     fixture_root / "mon" / "human.mon")
        source = tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", suffix=".cpp", delete=False,
        )
        with source:
            source.write(HARNESS_SOURCE)
        harness = Path(source.name)
        executable = harness.with_suffix(".exe" if os.name == "nt" else ".bin")
        cls.paths.extend((harness, executable))
        environment = os.environ.copy()
        environment["PATH"] = str(compiler.parent) + os.pathsep + environment.get("PATH", "")
        command = [
            str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra",
            "-pedantic", "-I", str(SERVER_ROOT), str(harness),
            str(SERVER_ROOT / "inventory.cpp"),
            str(SERVER_ROOT / "monster_catalog.cpp"),
            str(SERVER_ROOT / "world_map.cpp"),
            str(SERVER_ROOT / "netmsg.cpp"),
            str(SERVER_ROOT / "fluids.cpp"),
            str(SERVER_ROOT / "miniz.c"), str(SERVER_ROOT / "net.cpp"),
            "-o", str(executable),
        ] + (["-lws2_32"] if os.name == "nt" else [])
        subprocess.run(command, check=True, env=environment,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        completed = subprocess.run(
            [str(executable), str(fixture_root)], check=True, env=environment,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        cls.values = {}
        for line in completed.stdout.splitlines():
            key, raw = line.split("=", 1)
            cls.values[key] = tuple(int(value) for value in raw.split(","))

    @classmethod
    def _cleanup_paths(cls):
        for path in reversed(getattr(cls, "paths", ())):
            try:
                path.unlink()
            except FileNotFoundError:
                pass

    def test_original_catalog_metadata(self):
        self.assertEqual(self.values["sword"][:4], (3500, 1, 14, 12))
        self.assertEqual(self.values["helmet"][:3], (4600, 1, 6))
        self.assertEqual(self.values["arrow"][:3], (70, 25, 2))
        self.assertEqual(self.values["containers"], (8, 20))

    def test_original_text_and_collision_action_metadata(self):
        self.assertEqual(self.values["text_ranges"], (5, 4, 1))
        self.assertEqual(self.values["trapdoor_move"], (1, 0, 0, 1))
        self.assertEqual(self.values["stair_move"], (1, 0, -1, -1))

    def test_starter_combat_and_recursive_weight(self):
        self.assertEqual(self.values["starter"], (2, 5, 14, 14, 16, 1, 1, 36940))
        self.assertEqual(self.values["partial_weight"], (1400,))

    def test_floor_food_uses_shared_stack_consumption(self):
        self.assertEqual(self.values["floor_food"], (1, 2, 12, 0, 1))

    def test_portable_light_metadata_toggle_and_decay(self):
        self.assertEqual(self.values["light_metadata"], (0, 215, 7, 206, 8, 209))
        self.assertEqual(
            self.values["torch_chain"],
            (1, 601000, 1, 2920, 500000, 1, 2921, 701000,
             0, 1, 2923, 1001000),
        )
        self.assertEqual(
            self.values["wand_chain"],
            (1, 3002000, 1, 3046, 2000000, 0, 1, 3047,
             3502000, 0, 2, 0, 0),
        )
        self.assertEqual(self.values["equipped_light"], (1, 1, 7, 206))

    def test_classic_slot_rules(self):
        # Wrong body slot rejected; arbitrary takeable item accepted in ammo;
        # a two-handed item blocks the other hand.
        self.assertEqual(self.values["slots"], (0, 1, 1, 0))
        self.assertEqual(self.values["one_weapon"], (1, 0))

    def test_human_unarmed_values_loaded_from_catalog(self):
        self.assertEqual(self.values["unarmed"], (7, 5, 0))

    def test_bow_uses_compatible_ammo_metadata(self):
        self.assertEqual(self.values["ranged_put"], (1, 1))
        self.assertEqual(self.values["ranged"], (4, 25, 0, 6))

    def test_world_container_weight_boundary(self):
        self.assertEqual(self.values["world_in"], (1, 10000, 0, 0, 1))
        self.assertEqual(self.values["world_out"], (1, 0, 1800))

    def test_catalog_capacity_is_bounded_by_fixed_store(self):
        # The original locker advertises 30 slots, while this fixed-memory
        # build stores 20. Rejection must happen before removing the source.
        self.assertEqual(self.values["bounded_container"], (30, 20, -1, 1, 20))

    def test_world_container_accepts_movable_non_takeable_object(self):
        # Original corpses are movable containers without the Take flag.
        # World-to-world moves must not apply creature carrying restrictions.
        self.assertEqual(self.values["world_non_takeable"], (0, 1, 1))

    def test_catalog_caches_names_and_retries_transient_action_failure(self):
        self.assertEqual(
            self.values["catalog_io_cache"],
            (1, 1, 1, 1, 0, 0, 1, 1630),
        )


if __name__ == "__main__":
    unittest.main()
