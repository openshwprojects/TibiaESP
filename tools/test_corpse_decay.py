#!/usr/bin/env python3
"""Deterministic regression tests for movable original-corpse decay.

The production API accepts an explicit millisecond clock, so this test builds
a compact C++98 harness and advances directly to each deadline.  No wall-clock
sleeps or shortened production decay constants are needed.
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


HARNESS_SOURCE = r"""
#include "inventory.h"
#include "world_map.h"

#include <iostream>
#include <string.h>

static unsigned used_containers(const InventoryStore& store)
{
    unsigned used = 0;
    for (unsigned i = 0; i < INVENTORY_CONTAINER_COUNT; ++i) {
        if (store.containers[i].used) {
            ++used;
        }
    }
    return used;
}

static int make_item(uint16_t type, uint8_t subtype, InventoryItem* item)
{
    if (!inventory_make_item(type, subtype, item)) {
        std::cerr << "cannot make item " << type << '\n';
        return 0;
    }
    return 1;
}

static int make_empty_bag(InventoryStore* store, InventoryItem* item)
{
    if (!inventory_make_container(store, 2853, 0, 0, item)) {
        std::cerr << "cannot make nested bag\n";
        return 0;
    }
    return 1;
}

static int dragon_contents_intact(const InventoryStore& store,
                                  uint16_t root, uint16_t nested)
{
    if (root >= INVENTORY_CONTAINER_COUNT ||
        nested >= INVENTORY_CONTAINER_COUNT ||
        !store.containers[root].used ||
        !store.containers[nested].used) {
        return 0;
    }
    const InventoryContainer& contents = store.containers[root];
    return contents.size == 3 &&
           contents.items[0].type == 3031 &&
           contents.items[0].subtype == 4 &&
           contents.items[1].type == 2853 &&
           contents.items[1].container == nested &&
           contents.items[2].type == 3607;
}

struct ParentWindowSnapshot {
    int valid;
    uint16_t container_type;
    uint8_t item_count;
    uint16_t first_item_type;
};

static void init_open_owned_parent(InventoryState* state,
                                   InventoryStore* store,
                                   const InventoryItem& parent)
{
    memset(state, 0, sizeof(*state));
    state->store = store;
    for (uint8_t slot = 0; slot <= INVENTORY_LAST_SLOT; ++slot) {
        state->slots[slot].container = INVENTORY_NO_CONTAINER;
    }
    memset(state->open, INVENTORY_NO_CONTAINER, sizeof(state->open));
    memset(state->open_anchor, INVENTORY_NO_CONTAINER,
           sizeof(state->open_anchor));
    state->slots[3] = parent;
    state->open[0] = parent.container;
    state->open_anchor[0] = INVENTORY_OWNED_ROOT;
}

static ParentWindowSnapshot write_and_read_parent_window(
    const InventoryState& state)
{
    ParentWindowSnapshot result;
    memset(&result, 0, sizeof(result));
    uint8_t buffer[2048];
    NetMsgWriter writer;
    nmw_init(&writer, buffer, sizeof(buffer));
    inventory_write_state(&state, &writer);
    if (writer.error) {
        return result;
    }

    NetMsgReader reader;
    nmr_init(&reader, buffer, writer.len);
    for (uint8_t expected_slot = INVENTORY_FIRST_SLOT;
         expected_slot <= INVENTORY_LAST_SLOT; ++expected_slot) {
        uint8_t opcode = nmr_u8(&reader);
        uint8_t slot = nmr_u8(&reader);
        if (slot != expected_slot) {
            return result;
        }
        if (expected_slot == 3) {
            if (opcode != 0x78 || nmr_u16(&reader) != 2854) {
                return result;
            }
        } else if (opcode != 0x79) {
            return result;
        }
    }

    if (nmr_u8(&reader) != 0x6E || nmr_u8(&reader) != 0) {
        return result;
    }
    result.container_type = nmr_u16(&reader);
    char name[64];
    if (nmr_string(&reader, name, sizeof(name)) < 0) {
        return result;
    }
    (void)nmr_u8(&reader);             /* capacity */
    (void)nmr_u8(&reader);             /* has parent */
    result.item_count = nmr_u8(&reader);
    if (result.item_count > 0) {
        result.first_item_type = nmr_u16(&reader);
    }
    if (reader.error || nmr_remaining(&reader) != 0) {
        return result;
    }
    result.valid = 1;
    return result;
}

int main(int argc, char** argv)
{
    if (argc != 2 || !world_map_init(argv[1], 32097, 32219, 7)) {
        std::cerr << "cannot initialize original map metadata\n";
        return 2;
    }

    std::cout << "metadata_rat="
              << (unsigned)world_map_container_capacity(3994) << ','
              << world_map_expire_target(3994) << ','
              << world_map_total_expire_time(3994) << ','
              << (unsigned)world_map_container_capacity(3995) << ','
              << world_map_expire_target(3995) << ','
              << world_map_total_expire_time(3995) << ','
              << world_map_expire_target(3996) << ','
              << world_map_total_expire_time(3996) << '\n';
    std::cout << "metadata_dragon="
              << (unsigned)world_map_container_capacity(4025) << ','
              << world_map_expire_target(4025) << ','
              << world_map_total_expire_time(4025) << ','
              << (unsigned)world_map_container_capacity(4026) << ','
              << world_map_expire_target(4026) << ','
              << world_map_total_expire_time(4026) << ','
              << (unsigned)world_map_container_capacity(4027) << ','
              << world_map_expire_target(4027) << ','
              << world_map_total_expire_time(4027) << '\n';
    std::cout << "metadata_spider="
              << (unsigned)world_map_container_capacity(4038) << ','
              << world_map_expire_target(4038) << ','
              << world_map_total_expire_time(4038) << ','
              << (unsigned)world_map_container_capacity(4039) << ','
              << world_map_expire_target(4039) << ','
              << world_map_total_expire_time(4039) << '\n';

    /* Rat: the first stage is a container, but its target is not.  The
     * original ProcessCronSystem empties/deletes all corpse contents here;
     * it does not spill the loot onto the surrounding tile. */
    static InventoryStore rat_store;
    inventory_store_init(&rat_store);
    InventoryItem apple;
    InventoryItem nested_bag;
    InventoryItem gold;
    InventoryItem rat_contents[2];
    InventoryItem rat;
    if (!make_item(3585, 1, &apple) ||
        !inventory_make_container(&rat_store, 2853, &apple, 1, &nested_bag) ||
        !make_item(3031, 4, &gold)) {
        return 3;
    }
    rat_contents[0] = gold;
    rat_contents[1] = nested_bag;
    if (!inventory_make_container(&rat_store, 3994, rat_contents, 2, &rat)) {
        return 4;
    }
    const uint16_t rat_root = rat.container;
    const uint16_t rat_nested = nested_bag.container;
    const uint32_t rat_death_now = 100000u;
    inventory_start_decay(&rat, rat_death_now);
    const uint32_t rat_first_deadline = rat.expires_at_ms;
    const int rat_early = inventory_decay_item(
        &rat_store, &rat, rat_first_deadline - 1u);
    std::cout << "rat_start=" << rat.type << ','
              << (unsigned)world_map_container_capacity(rat.type) << ','
              << rat.expires_at_ms << ',' << rat_early << ','
              << (unsigned)rat.container << ','
              << used_containers(rat_store) << '\n';

    const int rat_first = inventory_decay_item(
        &rat_store, &rat, rat_first_deadline);
    const uint32_t rat_second_deadline = rat.expires_at_ms;
    std::cout << "rat_first=" << rat_first << ',' << rat.type << ','
              << (unsigned)rat.container << ',' << rat.expires_at_ms << ','
              << (unsigned)rat_store.containers[rat_root].used << ','
              << (unsigned)rat_store.containers[rat_nested].used << ','
              << used_containers(rat_store) << '\n';

    const int rat_second = inventory_decay_item(
        &rat_store, &rat, rat_second_deadline);
    const uint32_t rat_third_deadline = rat.expires_at_ms;
    std::cout << "rat_second=" << rat_second << ',' << rat.type << ','
              << (unsigned)rat.container << ',' << rat.expires_at_ms << ','
              << used_containers(rat_store) << '\n';

    const int rat_third = inventory_decay_item(
        &rat_store, &rat, rat_third_deadline);
    std::cout << "rat_removed=" << rat_third << ',' << rat.type << ','
              << (unsigned)rat.container << ',' << rat.expires_at_ms << ','
              << used_containers(rat_store) << '\n';

    /* Dragon: every stage remains a capacity-15 container.  The root handle,
     * ordering, stack subtype, and nested handle must therefore survive. */
    static InventoryStore dragon_store;
    inventory_store_init(&dragon_store);
    InventoryItem dragon_gold;
    InventoryItem dragon_apple;
    InventoryItem dragon_bag;
    InventoryItem dragon_cheese;
    InventoryItem dragon_contents[3];
    InventoryItem dragon;
    if (!make_item(3031, 4, &dragon_gold) ||
        !make_item(3585, 1, &dragon_apple) ||
        !inventory_make_container(&dragon_store, 2853, &dragon_apple, 1,
                                  &dragon_bag) ||
        !make_item(3607, 0, &dragon_cheese)) {
        return 5;
    }
    dragon_contents[0] = dragon_gold;
    dragon_contents[1] = dragon_bag;
    dragon_contents[2] = dragon_cheese;
    if (!inventory_make_container(&dragon_store, 4025, dragon_contents, 3,
                                  &dragon)) {
        return 6;
    }
    const uint16_t dragon_root = dragon.container;
    const uint16_t dragon_nested = dragon_bag.container;
    const uint32_t dragon_death_now = 200000u;
    inventory_start_decay(&dragon, dragon_death_now);
    const uint32_t dragon_first_deadline = dragon.expires_at_ms;
    const int dragon_first = inventory_decay_item(
        &dragon_store, &dragon, dragon_first_deadline);
    std::cout << "dragon_first=" << dragon_first << ',' << dragon.type << ','
              << (unsigned)dragon.container << ','
              << (unsigned)dragon_store.containers[dragon_root].item_type
              << ',' << dragon.expires_at_ms << ','
              << dragon_contents_intact(
                     dragon_store, dragon_root, dragon_nested) << ','
              << used_containers(dragon_store) << '\n';

    const uint32_t dragon_second_deadline = dragon.expires_at_ms;
    const int dragon_second = inventory_decay_item(
        &dragon_store, &dragon, dragon_second_deadline);
    std::cout << "dragon_second=" << dragon_second << ',' << dragon.type << ','
              << (unsigned)dragon.container << ','
              << (unsigned)dragon_store.containers[dragon_root].item_type
              << ',' << dragon.expires_at_ms << ','
              << dragon_contents_intact(
                     dragon_store, dragon_root, dragon_nested) << ','
              << used_containers(dragon_store) << '\n';

    const uint32_t dragon_third_deadline = dragon.expires_at_ms;
    const int dragon_third = inventory_decay_item(
        &dragon_store, &dragon, dragon_third_deadline);
    std::cout << "dragon_removed=" << dragon_third << ',' << dragon.type << ','
              << (unsigned)dragon.container << ',' << dragon.expires_at_ms
              << ',' << (unsigned)dragon_store.containers[dragon_root].used
              << ',' << (unsigned)dragon_store.containers[dragon_nested].used
              << ',' << used_containers(dragon_store) << '\n';

    /* Giant spider: the second-stage corpse shrinks from capacity 10 to 6.
     * Preserve the prefix and recursively release every truncated tail item. */
    static InventoryStore spider_store;
    inventory_store_init(&spider_store);
    InventoryItem spider_contents[10];
    for (uint8_t i = 0; i < 6; ++i) {
        if (!make_item(3031, (uint8_t)(i + 1), &spider_contents[i])) {
            return 7;
        }
    }
    if (!make_empty_bag(&spider_store, &spider_contents[6]) ||
        !make_empty_bag(&spider_store, &spider_contents[7]) ||
        !make_item(3607, 0, &spider_contents[8]) ||
        !make_item(3585, 1, &spider_contents[9])) {
        return 8;
    }
    const uint16_t spider_tail_a = spider_contents[6].container;
    const uint16_t spider_tail_b = spider_contents[7].container;
    InventoryItem spider;
    if (!inventory_make_container(&spider_store, 4038, spider_contents, 10,
                                  &spider)) {
        return 9;
    }
    const uint16_t spider_root = spider.container;
    inventory_start_decay(&spider, 300000u);
    const int spider_first = inventory_decay_item(
        &spider_store, &spider, spider.expires_at_ms);
    int spider_prefix = 1;
    for (uint8_t i = 0; i < 6; ++i) {
        if (spider_store.containers[spider_root].items[i].type != 3031 ||
            spider_store.containers[spider_root].items[i].subtype != i + 1) {
            spider_prefix = 0;
        }
    }
    std::cout << "spider_shrink=" << spider_first << ',' << spider.type << ','
              << (unsigned)spider.container << ','
              << (unsigned)spider_store.containers[spider_root].item_type
              << ',' << (unsigned)spider_store.containers[spider_root].size
              << ',' << spider_prefix << ','
              << (unsigned)spider_store.containers[spider_tail_a].used << ','
              << (unsigned)spider_store.containers[spider_tail_b].used << ','
              << used_containers(spider_store) << '\n';
    inventory_release_item(&spider_store, &spider);

    /* A corpse can be carried inside another container.  Store traversal must
     * find it, keep the parent alive, compact it on final removal, and report
     * the earliest remaining absolute deadline. */
    static InventoryStore carried_store;
    inventory_store_init(&carried_store);
    InventoryItem carried_gold;
    InventoryItem carried_rat;
    InventoryItem carried_backpack;
    if (!make_item(3031, 2, &carried_gold) ||
        !inventory_make_container(&carried_store, 3994, &carried_gold, 1,
                                  &carried_rat)) {
        return 10;
    }
    const uint16_t carried_rat_root = carried_rat.container;
    const uint32_t carried_now = 400000u;
    inventory_start_decay(&carried_rat, carried_now);
    const uint32_t carried_first_deadline = carried_rat.expires_at_ms;
    if (!inventory_make_container(&carried_store, 2854, &carried_rat, 1,
                                  &carried_backpack)) {
        return 11;
    }
    const uint16_t carried_parent = carried_backpack.container;
    const uint32_t carried_next_before =
        inventory_store_next_decay(&carried_store);
    const unsigned carried_first = inventory_decay_store(
        &carried_store, carried_first_deadline);
    InventoryItem* carried_item =
        &carried_store.containers[carried_parent].items[0];
    const uint32_t carried_second_deadline = carried_item->expires_at_ms;
    InventoryState carried_state;
    init_open_owned_parent(&carried_state, &carried_store,
                           carried_backpack);
    const ParentWindowSnapshot carried_first_window =
        write_and_read_parent_window(carried_state);
    std::cout << "carried_first=" << carried_next_before << ','
              << carried_first << ','
              << (unsigned)carried_store.containers[carried_parent].used
              << ',' << (unsigned)carried_store.containers[carried_parent].size
              << ',' << carried_item->type << ','
              << (unsigned)carried_item->container << ','
              << carried_item->expires_at_ms << ','
              << (unsigned)carried_store.containers[carried_rat_root].used
              << ',' << used_containers(carried_store) << '\n';
    std::cout << "carried_wire_first=" << carried_first_window.valid << ','
              << carried_first_window.container_type << ','
              << (unsigned)carried_first_window.item_count << ','
              << carried_first_window.first_item_type << ','
              << (carried_first_window.first_item_type == 3994) << ','
              << (unsigned)carried_state.open[0] << ','
              << (unsigned)carried_state.open_anchor[0] << '\n';

    const unsigned carried_second = inventory_decay_store(
        &carried_store, carried_second_deadline);
    carried_item = &carried_store.containers[carried_parent].items[0];
    const uint32_t carried_third_deadline = carried_item->expires_at_ms;
    std::cout << "carried_second=" << carried_second << ','
              << (unsigned)carried_store.containers[carried_parent].size
              << ',' << carried_item->type << ','
              << carried_item->expires_at_ms << ','
              << inventory_store_next_decay(&carried_store) << '\n';

    const unsigned carried_third = inventory_decay_store(
        &carried_store, carried_third_deadline);
    const ParentWindowSnapshot carried_removed_window =
        write_and_read_parent_window(carried_state);
    std::cout << "carried_removed=" << carried_third << ','
              << (unsigned)carried_store.containers[carried_parent].used
              << ',' << (unsigned)carried_store.containers[carried_parent].size
              << ',' << inventory_store_next_decay(&carried_store) << ','
              << used_containers(carried_store) << '\n';
    std::cout << "carried_wire_removed="
              << carried_removed_window.valid << ','
              << carried_removed_window.container_type << ','
              << (unsigned)carried_removed_window.item_count << ','
              << carried_removed_window.first_item_type << ','
              << (carried_removed_window.first_item_type == 3994) << ','
              << (unsigned)carried_state.open[0] << ','
              << (unsigned)carried_state.open_anchor[0] << '\n';
    inventory_release_item(&carried_store, &carried_backpack);

    /* Signed deadline comparison must remain correct across uint32 wrap. */
    static InventoryStore wrap_store;
    inventory_store_init(&wrap_store);
    InventoryItem wrapping;
    if (!make_item(3995, 0, &wrapping)) {
        return 12;
    }
    const uint32_t wrap_now = 0xFFF00000u;
    inventory_start_decay(&wrapping, wrap_now);
    const uint32_t wrap_deadline = wrapping.expires_at_ms;
    const int wrap_early = inventory_decay_item(
        &wrap_store, &wrapping, wrap_deadline - 1u);
    const int wrap_exact = inventory_decay_item(
        &wrap_store, &wrapping, wrap_deadline);
    std::cout << "wrap=" << wrap_deadline << ',' << wrap_early << ','
              << wrap_exact << ',' << wrapping.type << ','
              << wrapping.expires_at_ms << '\n';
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


class CorpseDecayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = find_gxx()
        if compiler is None:
            raise unittest.SkipTest("g++ is required for corpse decay tests")
        if not (MAP_ROOT / "dat" / "objects.srv").is_file():
            raise unittest.SkipTest(
                "data/realots-map/dat/objects.srv is required"
            )

        cls._temporary_files = []
        try:
            source_file = tempfile.NamedTemporaryFile(
                mode="w", encoding="utf-8", suffix=".cpp",
                prefix="tibiaesp-corpse-decay-", dir=temporary_parent(),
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

            environment = os.environ.copy()
            environment["PATH"] = (
                str(compiler.parent) + os.pathsep
                + environment.get("PATH", "")
            )
            if temporary_parent():
                environment["TEMP"] = temporary_parent()
                environment["TMP"] = temporary_parent()

            sources = (
                SERVER_ROOT / "inventory.cpp",
                SERVER_ROOT / "combat_model.cpp",
                SERVER_ROOT / "world_map.cpp",
                SERVER_ROOT / "netmsg.cpp",
                SERVER_ROOT / "fluids.cpp",
                SERVER_ROOT / "miniz.c",
                SERVER_ROOT / "net.cpp",
            )
            command = [
                str(compiler), "-std=c++98", "-O2", "-Wall", "-Wextra",
                "-pedantic", "-I", str(SERVER_ROOT), str(harness),
                *(str(source) for source in sources), "-o", str(executable),
            ] + (["-lws2_32"] if os.name == "nt" else [])
            compiled = subprocess.run(
                command, check=False, env=environment,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            if compiled.returncode:
                raise RuntimeError(
                    "corpse decay harness compilation failed:\n"
                    + compiled.stderr
                )
            completed = subprocess.run(
                [str(executable), str(MAP_ROOT)], check=False,
                env=environment, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE, text=True,
            )
            if completed.returncode:
                raise RuntimeError(
                    "corpse decay harness failed:\n" + completed.stderr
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

    def test_objects_metadata_has_classic_corpse_chains(self):
        self.assertEqual(
            self.values["metadata_rat"],
            (5, 3995, 1200, 0, 3996, 1200, 0, 1200),
        )
        self.assertEqual(
            self.values["metadata_dragon"],
            (15, 4026, 1800, 15, 4027, 1800, 15, 0, 1800),
        )
        self.assertEqual(
            self.values["metadata_spider"],
            (10, 4039, 1800, 6, 4040, 1800),
        )

    def test_rat_starts_at_death_and_releases_loot_on_plain_stage(self):
        first = 100000 + 1200 * 1000
        second = first + 1200 * 1000
        third = second + 1200 * 1000
        self.assertEqual(
            self.values["rat_start"],
            (3994, 5, first, 0, 1, 2),
        )
        self.assertEqual(
            self.values["rat_first"],
            (1, 3995, 0xFFFF, second, 0, 0, 0),
        )
        self.assertEqual(
            self.values["rat_second"],
            (1, 3996, 0xFFFF, third, 0),
        )
        self.assertEqual(
            self.values["rat_removed"],
            (2, 0, 0xFFFF, 0, 0),
        )

    def test_equal_capacity_dragon_stages_preserve_complete_tree(self):
        first = 200000 + 1800 * 1000
        second = first + 1800 * 1000
        self.assertEqual(
            self.values["dragon_first"],
            (1, 4026, 1, 4026, second, 1, 2),
        )
        third = second + 1800 * 1000
        self.assertEqual(
            self.values["dragon_second"],
            (1, 4027, 1, 4027, third, 1, 2),
        )
        self.assertEqual(
            self.values["dragon_removed"],
            (2, 0, 0xFFFF, 0, 0, 0, 0),
        )

    def test_smaller_target_capacity_releases_truncated_tail(self):
        self.assertEqual(
            self.values["spider_shrink"],
            (1, 4039, 2, 4039, 6, 1, 0, 0, 1),
        )

    def test_store_walk_decays_nested_carried_corpse_and_compacts_parent(self):
        first = 400000 + 1200 * 1000
        second = first + 1200 * 1000
        third = second + 1200 * 1000
        self.assertEqual(
            self.values["carried_first"],
            (first, 1, 1, 1, 3995, 0xFFFF, second, 0, 1),
        )
        self.assertEqual(
            self.values["carried_second"],
            (1, 1, 3996, third, third),
        )
        self.assertEqual(
            self.values["carried_removed"],
            (1, 1, 0, 0, 1),
        )

    def test_write_state_refreshes_open_parent_after_child_decay(self):
        # The player-owned backpack stays open on handle 1. Its first child
        # must be the transformed plain corpse, never stale sprite 3994.
        self.assertEqual(
            self.values["carried_wire_first"],
            (1, 2854, 1, 3995, 0, 1, 0xFFFE),
        )
        # Final removal compacts the backing container. A full state refresh
        # consequently writes the same open parent with zero children.
        self.assertEqual(
            self.values["carried_wire_removed"],
            (1, 2854, 0, 0, 0, 1, 0xFFFE),
        )

    def test_deadline_comparison_survives_uint32_wraparound(self):
        start = 0xFFF00000
        first = (start + 1200 * 1000) & 0xFFFFFFFF
        second = (first + 1200 * 1000) & 0xFFFFFFFF
        self.assertEqual(
            self.values["wrap"],
            (first, 0, 1, 3996, second),
        )


if __name__ == "__main__":
    unittest.main()
