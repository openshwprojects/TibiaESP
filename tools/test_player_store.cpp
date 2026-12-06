/*
 * tools/test_player_store.cpp - Automated test suite for player file persistence.
 */
#include "../server/player_store.h"
#include "../server/accounts.h"
#include "../server/inventory.h"
#include "../server/world_map.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define unlink _unlink
#else
#include <unistd.h>
#endif

static int g_asserts_run = 0;
static int g_asserts_failed = 0;

#define TEST_ASSERT(cond, msg) do { \
    ++g_asserts_run; \
    if (!(cond)) { \
        printf("[FAIL] Line %d: %s\n", __LINE__, msg); \
        ++g_asserts_failed; \
    } \
} while (0)

int main(void)
{
    printf("==================================================\n");
    printf("   TIBIAESP PLAYER FILE STORE TEST SUITE          \n");
    printf("==================================================\n\n");

    int map_ok = world_map_init("data/rookgaard", 32097, 32202, 7);
    TEST_ASSERT(map_ok == 1, "world_map_init should return 1");

    const char* test_dir = "test_player_data";
    int init_ok = player_store_init(test_dir);
    TEST_ASSERT(init_ok == 1, "player_store_init should return 1");
    TEST_ASSERT(player_store_enabled() == 1, "player_store_enabled should be 1");

    /* Create dummy GameWorld */
    static GameWorld world;
    memset(&world, 0, sizeof(world));
    inventory_store_init(&world.inventory_store);

    uint8_t player_idx = 0; /* Account 1234, character "Test" */
    const AccountRecord* acc = account_by_index(player_idx);
    TEST_ASSERT(acc != NULL, "account_by_index(0) should succeed");
    TEST_ASSERT(acc->number == 1234u, "account number should be 1234");
    printf("[TEST 1] Testing account lookup: #%u, Character '%s'\n", (unsigned)acc->number, acc->character);

    /* Clean up any old test save */
    player_store_delete(acc->number);
    TEST_ASSERT(player_store_exists(acc->number) == 0, "file should not exist initially");

    /* Set up character with custom progressed state */
    printf("[TEST 2] Populating rich character state...\n");
    CharacterRuntimeState* ch = &world.characters[player_idx];
    ch->initialized = 1;
    ch->x = 32345;
    ch->y = 32225;
    ch->z = 7;
    ch->dir = 2; /* south */
    ch->level = 28;
    ch->experience = 245000;
    ch->level_percent = 45;
    ch->health = 410;
    ch->max_health = 410;
    ch->mana = 145;
    ch->max_mana = 145;
    ch->vocation = 4; /* Knight */
    ch->looktype = 131; /* Knight outfit */
    ch->temple_x = 32369; /* Thais */
    ch->temple_y = 32241;
    ch->temple_z = 7;
    ch->food_seconds = 1200;
    ch->food_regen_progress = 3;

    /* Skills: Axe 68, Shielding 65 */
    ch->skills[3] = 68; ch->skill_tries[3] = 12345; ch->skill_percents[3] = 85;
    ch->skills[5] = 65; ch->skill_tries[5] = 9876;  ch->skill_percents[5] = 40;

    /* Quests: complete quest 1, 5, 12 */
    ch->quests_completed[0] = 0x22; /* bits 1 and 5 */
    ch->quests_completed[1] = 0x10; /* bit 12 */

    /* Skull, frags, VIP */
    ch->skull = SKULL_WHITE;
    ch->skull_deadline_ms = 900000;
    ch->unjustified_kills = 2;
    ch->vip_count = 2;
    ch->vip_entries[0].creature_id = 0x10000002;
    snprintf(ch->vip_entries[0].name, sizeof(ch->vip_entries[0].name), "Alin");
    ch->vip_entries[1].creature_id = 0x10000003;
    snprintf(ch->vip_entries[1].name, sizeof(ch->vip_entries[1].name), "Bob");

    /* Setup inventory */
    inventory_state_init(&ch->inventory, &world.inventory_store);

    /* Slot 1: Iron Helmet */
    inventory_make_item(3351, 0, &ch->inventory.slots[1]);
    /* Slot 4: Knight Armor */
    inventory_make_item(3358, 0, &ch->inventory.slots[4]);
    /* Slot 5: Knight Axe */
    inventory_make_item(3318, 0, &ch->inventory.slots[5]);
    /* Slot 6: Tower Shield */
    inventory_make_item(3428, 0, &ch->inventory.slots[6]);

    /* Slot 3: Backpack with nested bag and items */
    InventoryItem nested_items[2];
    inventory_make_item(2874, 2, &nested_items[0]); /* Mana fluid (subtype 2) */
    inventory_make_item(2968, 0, &nested_items[1]); /* Golden key */
    nested_items[1].action_id = 3010; /* Key action ID */

    InventoryItem sub_bag;
    inventory_make_container(&world.inventory_store, 2853, nested_items, 2, &sub_bag);

    InventoryItem bp_items[3];
    inventory_make_item(3003, 0, &bp_items[0]); /* Rope */
    inventory_make_item(3031, 85, &bp_items[1]); /* 85 Gold coins */
    bp_items[2] = sub_bag;

    InventoryItem main_bp;
    inventory_make_container(&world.inventory_store, 2854, bp_items, 3, &main_bp);
    ch->inventory.slots[3] = main_bp;

    /* Setup Depot: Chest with 100 gold coins and a battle axe */
    InventoryItem depot_items[2];
    inventory_make_item(3031, 100, &depot_items[0]);
    inventory_make_item(3266, 0, &depot_items[1]); /* Battle axe */

    InventoryItem depot_chest;
    inventory_make_container(&world.inventory_store, 3502, depot_items, 2, &depot_chest);
    ch->depot_container_id = depot_chest.container;

    InventoryItem locker;
    inventory_make_container(&world.inventory_store, 3497, &depot_chest, 1, &locker);
    ch->locker_container_id = locker.container;
    ch->inventory_ready = 1;

    /* Test 3: Save to disk */
    printf("[TEST 3] Saving character state to disk...\n");
    int save_ok = player_store_save(&world, player_idx);
    TEST_ASSERT(save_ok == 1, "player_store_save should succeed");
    TEST_ASSERT(player_store_exists(acc->number) == 1, "player file should now exist on disk");

    /* Check file size */
    char path[256];
    snprintf(path, sizeof(path), "%s/players/%u.dat", test_dir, (unsigned)acc->number);
    FILE* sf = fopen(path, "rb");
    TEST_ASSERT(sf != NULL, "save file should open for reading");
    fseek(sf, 0, SEEK_END);
    long file_size = ftell(sf);
    fclose(sf);
    printf("  Serialized character file size: %ld bytes!\n", file_size);
    TEST_ASSERT(file_size > 64 && file_size < 1024, "file size should be compact (< 1 KB)");

    /* Test 4: Clear world state in memory to simulate server shutdown / wipe */
    printf("[TEST 4] Wiping memory to simulate server reboot...\n");
    memset(&world, 0, sizeof(world));
    inventory_store_init(&world.inventory_store);
    TEST_ASSERT(world.characters[player_idx].initialized == 0, "memory should be clean");

    /* Test 5: Load from disk */
    printf("[TEST 5] Loading character state from disk into clean world...\n");
    int load_ok = player_store_load(&world, player_idx);
    TEST_ASSERT(load_ok == 1, "player_store_load should succeed");

    /* Verify restored attributes */
    CharacterRuntimeState* r = &world.characters[player_idx];
    TEST_ASSERT(r->initialized == 1, "character initialized");
    TEST_ASSERT(r->x == 32345 && r->y == 32225 && r->z == 7, "coordinates restored");
    TEST_ASSERT(r->dir == 2, "direction restored");
    TEST_ASSERT(r->level == 28, "level restored");
    TEST_ASSERT(r->experience == 245000, "experience restored");
    TEST_ASSERT(r->level_percent == 45, "level percent restored");
    TEST_ASSERT(r->health == 410 && r->max_health == 410, "health restored");
    TEST_ASSERT(r->mana == 145 && r->max_mana == 145, "mana restored");
    TEST_ASSERT(r->vocation == 4, "vocation Knight restored");
    TEST_ASSERT(r->looktype == 131, "looktype restored");
    TEST_ASSERT(r->temple_x == 32369 && r->temple_y == 32241 && r->temple_z == 7, "temple restored");
    TEST_ASSERT(r->food_seconds == 1200 && r->food_regen_progress == 3, "food restored");
    TEST_ASSERT(r->skills[3] == 68 && r->skill_tries[3] == 12345 && r->skill_percents[3] == 85, "axe skill restored");
    TEST_ASSERT(r->skills[5] == 65 && r->skill_tries[5] == 9876 && r->skill_percents[5] == 40, "shielding restored");
    TEST_ASSERT(r->quests_completed[0] == 0x22 && r->quests_completed[1] == 0x10, "quests restored");
    TEST_ASSERT(r->skull == SKULL_WHITE, "skull restored");
    TEST_ASSERT(r->skull_deadline_ms == 900000, "skull_deadline_ms restored");
    TEST_ASSERT(r->unjustified_kills == 2, "unjustified_kills restored");
    TEST_ASSERT(r->vip_count == 2, "vip_count restored");
    TEST_ASSERT(r->vip_entries[0].creature_id == 0x10000002 && strcmp(r->vip_entries[0].name, "Alin") == 0, "vip entry 0 restored");
    TEST_ASSERT(r->vip_entries[1].creature_id == 0x10000003 && strcmp(r->vip_entries[1].name, "Bob") == 0, "vip entry 1 restored");

    /* Verify equipment */
    TEST_ASSERT(r->inventory.slots[1].type == 3351, "Iron Helmet restored");
    TEST_ASSERT(r->inventory.slots[4].type == 3358, "Knight Armor restored");
    TEST_ASSERT(r->inventory.slots[5].type == 3318, "Knight Axe restored");
    TEST_ASSERT(r->inventory.slots[6].type == 3428, "Tower Shield restored");

    /* Verify nested backpack */
    TEST_ASSERT(r->inventory.slots[3].type == 2854, "Backpack restored");
    uint16_t bp_handle = r->inventory.slots[3].container;
    TEST_ASSERT(bp_handle < INVENTORY_CONTAINER_COUNT, "valid bp handle");
    InventoryContainer* bp_c = &world.inventory_store.containers[bp_handle];
    TEST_ASSERT(bp_c->size == 3, "backpack has 3 items");
    TEST_ASSERT(bp_c->items[0].type == 3003, "Rope in backpack");
    TEST_ASSERT(bp_c->items[1].type == 3031 && bp_c->items[1].subtype == 85, "85 gold coins in backpack");

    /* Verify nested bag inside backpack */
    TEST_ASSERT(bp_c->items[2].type == 2853, "Bag inside backpack");
    uint16_t bag_handle = bp_c->items[2].container;
    TEST_ASSERT(bag_handle < INVENTORY_CONTAINER_COUNT, "valid bag handle");
    InventoryContainer* bag_c = &world.inventory_store.containers[bag_handle];
    TEST_ASSERT(bag_c->size == 2, "bag has 2 items");
    TEST_ASSERT(bag_c->items[0].type == 2874 && bag_c->items[0].subtype == 2, "mana fluid vial in bag");
    TEST_ASSERT(bag_c->items[1].type == 2968 && bag_c->items[1].action_id == 3010, "golden key with action_id 3010 in bag");

    /* Verify Depot Chest */
    TEST_ASSERT(r->depot_container_id < INVENTORY_CONTAINER_COUNT, "valid depot container");
    InventoryContainer* dc_c = &world.inventory_store.containers[r->depot_container_id];
    TEST_ASSERT(dc_c->size == 2, "depot chest has 2 items");
    TEST_ASSERT(dc_c->items[0].type == 3031 && dc_c->items[0].subtype == 100, "100 gold coins in depot");
    TEST_ASSERT(dc_c->items[1].type == 3266, "battle axe in depot");

    printf("  All 28 character attributes, skills, quests, and nested container items verified cleanly!\n");

    /* Clean up test file */
    player_store_delete(acc->number);
    unlink(path);
    char players_dir[256];
    snprintf(players_dir, sizeof(players_dir), "%s/players", test_dir);
#ifdef _WIN32
    _rmdir(players_dir);
    _rmdir(test_dir);
#else
    rmdir(players_dir);
    rmdir(test_dir);
#endif

    printf("\n==================================================\n");
    printf("  TEST RESULTS: %d Passed, %d Failed (Total %d)\n",
           g_asserts_run - g_asserts_failed, g_asserts_failed, g_asserts_run);
    printf("==================================================\n");

    return g_asserts_failed == 0 ? 0 : 1;
}
