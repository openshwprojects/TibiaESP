#!/usr/bin/env python3
"""Offline regression tests for large hunting-kit saves and rune charges."""

import os
from pathlib import Path
import shutil
import struct
import subprocess
import unittest

from test_combat_model import find_gxx


ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "server"

HARNESS = r"""
#include "player_store.h"
#include "accounts.h"
#include "inventory.h"
#include "houses.h"
#include "world_map.h"
#include <cstdio>
#include <cstring>
#include <string>

/* Offline parcel delivery is outside this persistence-only harness. */
int initialize_character(GameWorld*, uint16_t) { return 0; }

static GameWorld world;
static unsigned item_count, container_count, rune_count, charges;
static uint32_t content_hash;

static void inspect(const InventoryItem* item)
{
    if (!item->type) return;
    content_hash = content_hash * 16777619u ^ item->type;
    content_hash = content_hash * 16777619u ^ item->subtype;
    content_hash = content_hash * 16777619u ^ item->action_id;
    if (item->container < INVENTORY_CONTAINER_COUNT) {
        const InventoryContainer* container = &world.inventory_store.containers[item->container];
        ++container_count;
        content_hash = content_hash * 16777619u ^ container->size;
        for (unsigned i = 0; i < container->size; ++i) inspect(&container->items[i]);
    } else {
        ++item_count;
        if (item->type >= 3148 && item->type <= 3203) {
            ++rune_count;
            charges += item->subtype;
        }
    }
}

static void inspect_inventory(const CharacterRuntimeState* character)
{
    item_count = container_count = rune_count = charges = 0;
    content_hash = 2166136261u;
    for (unsigned slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot)
        inspect(&character->inventory.slots[slot]);
}

static unsigned used_containers()
{
    unsigned used = 0;
    for (unsigned i = 0; i < INVENTORY_CONTAINER_COUNT; ++i)
        used += world.inventory_store.containers[i].used != 0;
    return used;
}

static void inspect_floor(unsigned* doors, unsigned* closed)
{
    item_count = container_count = rune_count = charges = 0;
    content_hash = 2166136261u;
    *doors = *closed = 0;
    for (unsigned i = 0; i < world.floor_count; ++i) {
        const FloorItem* item = &world.floor_items[i];
        *doors += item->item.type == 1640 || item->item.type == 1641;
        *closed += item->item.type == 1640;
        content_hash = content_hash * 16777619u ^ item->x;
        content_hash = content_hash * 16777619u ^ item->y;
        content_hash = content_hash * 16777619u ^ item->z;
        inspect(&item->item);
    }
}

static std::string file_bytes(const char* path)
{
    std::string bytes;
    FILE* file = std::fopen(path, "rb");
    if (!file) return bytes;
    int value;
    while ((value = std::fgetc(file)) != EOF) bytes += (char)value;
    std::fclose(file);
    return bytes;
}

static int test_house_restore(const char* save_root, const char* house_root)
{
    houses_init_with_state(house_root, save_root);
    /* Model startup overlays, then load the saved states over them. */
    for (int h = 0; h < houses_count(); ++h) {
        const House* house = house_get_by_index(h);
        for (unsigned d = 0; d < house->door_count; ++d) {
            FloorItem* floor = &world.floor_items[world.floor_count++];
            floor->x = house->doors[d].x;
            floor->y = house->doors[d].y;
            floor->z = house->doors[d].z;
            if (!inventory_make_item(1640, 0, &floor->item)) return 20;
        }
    }
    player_store_load_house_items(&world);
    unsigned doors, closed;
    inspect_floor(&doors, &closed);
    const uint32_t before_hash = content_hash;
    std::printf("house_first=%u,%u,%u,%u,%u,%u\n", doors, closed,
        (unsigned)world.floor_count, container_count, used_containers(), charges);
    if (!player_store_save_house_items(&world)) return 21;
    char path[1024];
    std::snprintf(path, sizeof(path), "%s/players/house_items.dat", save_root);
    FILE* saved = std::fopen(path, "rb");
    if (!saved) return 22;
    std::fseek(saved, 8, SEEK_SET);
    uint16_t record_count = 0;
    if (std::fread(&record_count, 2, 1, saved) != 1) return 23;
    std::fclose(saved);
    const std::string canonical_bytes = file_bytes(path);

    std::memset(&world, 0, sizeof(world));
    inventory_store_init(&world.inventory_store);
    player_store_init(save_root);
    player_store_load_house_items(&world);
    inspect_floor(&doors, &closed);
    std::printf("house_again=%u,%u,%u,%u,%u,%u\n", doors, closed,
        (unsigned)world.floor_count, used_containers(), record_count,
        content_hash == before_hash);

    /* A full floor overlay must release any freshly deserialized bags
     * that it cannot install, rather than leaking their pool handles. */
    std::memset(&world, 0, sizeof(world));
    inventory_store_init(&world.inventory_store);
    world.floor_count = FLOOR_ITEM_CAPACITY;
    for (unsigned i = 0; i < FLOOR_ITEM_CAPACITY; ++i) {
        world.floor_items[i].x = 100;
        world.floor_items[i].y = 100;
        world.floor_items[i].z = 7;
        inventory_make_item(3031, 1, &world.floor_items[i].item);
    }
    player_store_init(save_root);
    player_store_load_house_items(&world);
    const int full_saved = player_store_save_house_items(&world);
    std::printf("house_full=%u,%u,%u\n", used_containers(), full_saved,
        file_bytes(path) == canonical_bytes);

    /* Truncated records and bad headers must survive attempted autosaves
     * byte for byte until a complete load succeeds. */
    for (unsigned damaged = 0; damaged < 2; ++damaged) {
        const unsigned char broken[] = {
            'T', 'I', 'B', 'H', 'S', 'E', '0', '1',
            1, 0, 0x60, 0x7D, 0xD9, 0x7D, 7, 0x66
        };
        FILE* file = std::fopen(path, "wb");
        if (!file) return 24;
        if (damaged == 0) std::fwrite(broken, 1, sizeof(broken), file);
        else std::fwrite("INVALID HOUSE HEADER", 1, 20, file);
        std::fclose(file);
        const std::string original_bytes = file_bytes(path);
        std::memset(&world, 0, sizeof(world));
        inventory_store_init(&world.inventory_store);
        const int loaded = player_store_load_house_items(&world);
        const int saved = player_store_save_house_items(&world);
        std::printf("house_damaged_%u=%u,%u,%u\n", damaged, loaded, saved,
            file_bytes(path) == original_bytes);
    }
    FILE* repaired = std::fopen(path, "wb");
    if (!repaired) return 25;
    std::fwrite(canonical_bytes.data(), 1, canonical_bytes.size(), repaired);
    std::fclose(repaired);
    std::memset(&world, 0, sizeof(world));
    inventory_store_init(&world.inventory_store);
    player_store_load_house_items(&world);
    std::printf("house_recovered=%u\n", player_store_save_house_items(&world));
    if (std::remove(path) != 0) return 26;
    std::memset(&world, 0, sizeof(world));
    inventory_store_init(&world.inventory_store);
    const int missing_loaded = player_store_load_house_items(&world);
    std::printf("house_missing=%u,%u\n", missing_loaded, player_store_save_house_items(&world));
    return 0;
}

int main(int argc, char** argv)
{
    if ((argc != 3 && argc != 5) || !world_map_init(argv[1], 32097, 32219, 7) ||
        !player_store_init(argv[2])) return 10;
    inventory_store_init(&world.inventory_store);
    if (argc == 5 && std::strcmp(argv[3], "houses") == 0)
        return test_house_restore(argv[2], argv[4]);
    CharacterRuntimeState* character = &world.characters[0];
    character->initialized = character->inventory_ready = 1;
    character->level = 500;
    character->vocation = 5;
    character->health = character->max_health = 7565;
    character->mana = character->max_mana = 2495;
    character->bank_balance = 123456;
    character->depot_container_id = character->locker_container_id = INVENTORY_NO_CONTAINER;
    character->inventory.store = &world.inventory_store;
    for (unsigned slot = 0; slot <= INVENTORY_LAST_SLOT; ++slot)
        character->inventory.slots[slot].container = INVENTORY_NO_CONTAINER;

    /* Three levels of backpacks: 15 pages x 20 supply bags x 20 items.
     * This exceeds 16 KiB and uses handles above the old byte-sized range. */
    InventoryItem pages[15];
    for (unsigned page = 0; page < 15; ++page) {
        InventoryItem bags[20];
        for (unsigned bag = 0; bag < 20; ++bag) {
            InventoryItem supplies[20];
            for (unsigned i = 0; i < 20; ++i) {
                const uint16_t type = i % 3 == 0 ? 2874 : (i % 3 == 1 ? 3160 : 3198);
                const uint8_t subtype = type == 2874 ? LIQUID_MANA : (uint8_t)(1 + i % 7);
                if (!inventory_make_item(type, subtype, &supplies[i])) return 11;
                supplies[i].subtype = subtype;
                supplies[i].action_id = (uint16_t)(page * 20 + bag);
            }
            if (!inventory_make_container(&world.inventory_store, 2854, supplies, 20, &bags[bag]))
                return 12;
        }
        if (!inventory_make_container(&world.inventory_store, 2854, bags, 20, &pages[page]))
            return 13;
    }
    if (!inventory_make_container(&world.inventory_store, 2854, pages, 15,
                                   &character->inventory.slots[3]) ||
        !inventory_make_item(3047, 0, &character->inventory.slots[10])) return 14;
    inspect_inventory(character);
    const uint32_t before_hash = content_hash;
    const uint32_t before_weight = inventory_total_weight(&character->inventory);
    const unsigned before_charges = charges;
    if (!player_store_save(&world, 0)) return 15;
    char path[1024];
    std::snprintf(path, sizeof(path), "%s/players/%u.dat", argv[2],
                  (unsigned)account_by_index(0)->number);
    FILE* file = std::fopen(path, "rb");
    if (!file) return 16;
    std::fseek(file, 0, SEEK_END);
    const long saved_size = std::ftell(file);
    std::fclose(file);

    std::memset(&world, 0, sizeof(world));
    inventory_store_init(&world.inventory_store);
    if (!player_store_load(&world, 0)) return 17;
    character = &world.characters[0];
    inspect_inventory(character);
    unsigned used = 0;
    for (unsigned i = 0; i < INVENTORY_CONTAINER_COUNT; ++i)
        used += world.inventory_store.containers[i].used != 0;
    std::printf("large_save=%ld,%u,%u,%u\n", saved_size, item_count, container_count, used);
    std::printf("roundtrip=%u,%u,%u,%u,%u\n", content_hash == before_hash,
        inventory_total_weight(&character->inventory) == before_weight,
        rune_count, charges, before_charges);
    std::printf("state=%u,%u,%u,%u,%u\n", (unsigned)character->level,
        (unsigned)character->vocation, (unsigned)character->bank_balance,
        (unsigned)character->inventory.slots[10].type,
        character->inventory.slots[10].expires_at_ms != 0);
    return 0;
}
"""


class PlayerStoreTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = find_gxx()
        if compiler is None:
            raise unittest.SkipTest("g++ is required for persistence tests")
        scratch_parent = Path(os.environ.get("TIBIAESP_TEST_TMP", str(ROOT))).resolve()
        folder = scratch_parent / (".player-store-test-%d-%x" % (os.getpid(), id(cls)))
        folder.mkdir()
        cls.addClassCleanup(shutil.rmtree, folder)
        source = folder / "store_test.cpp"
        source.write_text(HARNESS, encoding="utf-8")
        executable = folder / ("store_test.exe" if os.name == "nt" else "store_test")
        environment = os.environ.copy()
        environment["PATH"] = str(compiler.parent) + os.pathsep + environment.get("PATH", "")
        sources = ("player_store.cpp", "save_queue.cpp", "accounts.cpp", "sha256.cpp",
                   "houses.cpp", "inventory.cpp", "combat_model.cpp", "world_map.cpp",
                   "netmsg.cpp", "fluids.cpp", "miniz.c", "net.cpp")
        command = [str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra", "-pedantic",
                   "-I", str(SERVER), str(source)]
        command += [str(SERVER / name) for name in sources]
        command += ["-o", str(executable)]
        if os.name == "nt":
            command.append("-lws2_32")
        result = subprocess.run(command, env=environment, capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError("persistence harness compilation failed:\n" + result.stderr)
        cls.results = {}
        for map_name in ("realots-map", "espgard"):
            map_root = ROOT / "data" / map_name
            if not (map_root / "dat" / "objects.srv").is_file():
                continue
            save_root = folder / map_name
            result = subprocess.run([str(executable), str(map_root), str(save_root)],
                                    env=environment, capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError(f"{map_name} persistence harness failed ({result.returncode}):\n"
                                   + result.stdout + result.stderr)
            cls.results[map_name] = {
                key: tuple(map(int, value.split(",")))
                for key, value in (line.split("=", 1) for line in result.stdout.splitlines())
            }
        if not cls.results:
            raise unittest.SkipTest("a map objects.srv catalogue is required")
        cls.house_results = {}
        map_root = ROOT / "data" / next(iter(cls.results))
        legacy_doors = [(32104, 32212, 7), (32096, 32212, 7), (32096, 32216, 7)]

        def plain(item_type, subtype=0):
            return struct.pack("<HBHB", item_type, subtype, 0, 0)

        def container(item_type, children):
            return struct.pack("<HBHBB", item_type, 0, 0, 1, len(children)) + b"".join(children)

        for scenario in ("legacy", "demo", "empty"):
            save_root = folder / ("house-" + scenario)
            players = save_root / "players"
            players.mkdir(parents=True)
            definitions = save_root / "definitions"
            (definitions / "dat").mkdir(parents=True)
            house_text = "" if scenario == "empty" else (
                "ID = 9001\nName = \"Real Fixture\"\nExit = [32999,33000,7]\n"
                "Fields = {[33000,33000,7],[33000,33001,7]}\n"
            )
            (definitions / "dat" / "houses.dat").write_text(house_text, encoding="utf-8")
            entries = [(position, plain(state)) for position in legacy_doors
                       for state in (1640, 1641)]
            if scenario != "empty":
                entries.extend([((33000, 33000, 7), plain(1640)),
                                ((33000, 33000, 7), plain(1641)),
                                ((32096, 32217, 7), container(3994, [
                                    container(2854, [plain(3160, 5), plain(2874, 10)]),
                                    plain(3031, 99)])),
                                ((33000, 33001, 7), plain(3003))])
            encoded = b"TIBHSE01" + struct.pack("<H", len(entries))
            encoded += b"".join(struct.pack("<HHB", *position) + item
                                for position, item in entries)
            (players / "house_items.dat").write_bytes(encoded)
            house_environment = environment.copy()
            house_environment.pop("TIBIAESP_TEST_HOUSES", None)
            if scenario == "demo":
                house_environment["TIBIAESP_TEST_HOUSES"] = "1"
            result = subprocess.run(
                [str(executable), str(map_root), str(save_root), "houses", str(definitions)],
                env=house_environment, capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError(f"{scenario} house persistence failed ({result.returncode}):\n"
                                   + result.stdout + result.stderr)
            cls.house_results[scenario] = {
                key: tuple(map(int, value.split(",")))
                for key, value in (line.split("=", 1) for line in result.stdout.splitlines())
            }

    def test_large_save_restores_every_item_without_orphaning_starter_bags(self):
        for map_name, values in self.results.items():
            with self.subTest(map=map_name):
                size, items, containers, used = values["large_save"]
                self.assertGreater(size, 16384)
                self.assertLess(size, 65536)
                self.assertEqual((items, containers, used), (6001, 316, 318))

    def test_all_rune_charges_and_inventory_weight_survive_reload(self):
        for map_name, values in self.results.items():
            with self.subTest(map=map_name):
                same_content, same_weight, runes, charges, before_charges = values["roundtrip"]
                self.assertEqual((same_content, same_weight, runes), (1, 1, 3900))
                self.assertGreater(charges, runes)
                self.assertEqual(charges, before_charges)

    def test_character_and_active_arrow_slot_light_survive_reload(self):
        for map_name, values in self.results.items():
            with self.subTest(map=map_name):
                self.assertEqual(values["state"], (500, 5, 123456, 3047, 1))

    def test_stale_demo_doors_are_filtered_and_belongings_survive_autosave(self):
        self.assertEqual(self.house_results["legacy"]["house_first"], (1, 0, 3, 2, 2, 5))
        self.assertEqual(self.house_results["legacy"]["house_again"], (1, 0, 3, 2, 3, 1))

    def test_opted_in_fixture_doors_merge_and_restore_the_last_saved_state(self):
        self.assertEqual(self.house_results["demo"]["house_first"], (4, 0, 6, 2, 2, 5))
        self.assertEqual(self.house_results["demo"]["house_again"], (4, 0, 6, 2, 6, 1))

    def test_filtered_empty_save_is_rewritten_without_ghost_doors(self):
        self.assertEqual(self.house_results["empty"]["house_first"], (0, 0, 0, 0, 0, 0))
        self.assertEqual(self.house_results["empty"]["house_again"], (0, 0, 0, 0, 0, 1))

    def test_floor_capacity_rejection_does_not_leak_deserialized_containers(self):
        for scenario, values in self.house_results.items():
            with self.subTest(scenario=scenario):
                self.assertEqual(values["house_full"], (0, int(scenario == "empty"), 1))

    def test_incomplete_house_saves_are_preserved_until_a_successful_reload(self):
        for scenario, values in self.house_results.items():
            with self.subTest(scenario=scenario):
                self.assertEqual(values["house_damaged_0"], (0, 0, 1))
                self.assertEqual(values["house_damaged_1"], (0, 0, 1))
                self.assertEqual(values["house_recovered"], (1,))
                self.assertEqual(values["house_missing"], (0, 1))


if __name__ == "__main__":
    unittest.main()
