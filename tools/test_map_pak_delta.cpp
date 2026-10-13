/*
 * tools/test_map_pak_delta.cpp - Automated tests for world.pak and per-sector deltas.
 */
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
    printf("   TIBIAESP WORLD.PAK & SECTOR DELTA TEST SUITE   \n");
    printf("==================================================\n\n");

    /* Test 1: Initialize with data/rookgaard which contains world.pak */
    printf("[TEST 1] Initializing world_map with world.pak...\n");
    int init_ok = world_map_init("data/rookgaard", 32097, 32202, 7);
    TEST_ASSERT(init_ok == 1, "world_map_init should return 1");
    TEST_ASSERT(world_map_enabled() == 1, "world_map_enabled should be 1");
    TEST_ASSERT(world_map_pak_enabled() == 1, "world_map_pak_enabled should be 1");

    /* Test 2: Query tiles from world.pak */
    printf("[TEST 2] Verifying tile data loaded from world.pak...\n");
    WorldMapTile tile;
    int tile_ok = world_map_get_tile(32097, 32202, 7, &tile);
    TEST_ASSERT(tile_ok == 1, "world_map_get_tile should succeed for temple tile");
    TEST_ASSERT(tile.count > 0, "temple tile should contain at least 1 ground item");
    printf("  Temple tile (32097, 32202, 7) has %u items. Ground item ID: %u\n",
           (unsigned)tile.count, (unsigned)tile.items[0].id);

    /* Test 3: Read text string from world.pak */
    printf("[TEST 3] Reading sign/book string attribute from world.pak...\n");
    /* Sector 1002-1002-07 contains various items with strings, let's verify lookup text */
    char look[128];
    world_map_look_text(tile.items[0].id, look, sizeof(look));
    TEST_ASSERT(look[0] != '\0', "look text should not be empty");
    printf("  Look description: %s\n", look);

    /* Test 4: Sector boundary streaming across multiple sectors */
    printf("[TEST 4] Testing LRU cache streaming across sector boundaries...\n");
    WorldMapTile t1, t2, t3;
    /* Sector 1002-1002-07 (town center): 1002*32 = 32064 */
    TEST_ASSERT(world_map_get_tile(32097, 32202, 7, &t1) == 1, "tile in sector 1002-1002-07");
    /* Sector 1000-1004-07 (forest): 1000*32 = 32000, 1004*32 = 32128 */
    TEST_ASSERT(world_map_get_tile(32010, 32135, 7, &t2) == 1, "tile in sector 1000-1004-07");
    /* Sector 998-1001-07 (coast): 998*32 = 31936, 1001*32 = 32032 */
    TEST_ASSERT(world_map_get_tile(31940, 32040, 7, &t3) == 1, "tile in sector 998-1001-07");
    printf("  Successfully streamed 3 distinct sectors into cache.\n");

    /* Test 4b: Verify mainland cities loaded in world.pak (Thais & Carlin) */
    printf("[TEST 4b] Testing mainland city tiles (Thais & Carlin)...\n");
    WorldMapTile thais_tile, carlin_tile;
    /* Thais temple: 32369, 32241, 7 (Sector 1011, 1007) */
    int thais_ok = world_map_get_tile(32369, 32241, 7, &thais_tile);
    TEST_ASSERT(thais_ok == 1, "Thais temple tile (32369, 32241, 7) should exist in world.pak");
    TEST_ASSERT(thais_tile.count > 0, "Thais temple tile should contain items");
    printf("  Thais temple tile: %u items, base item ID: %u\n", (unsigned)thais_tile.count, (unsigned)thais_tile.items[0].id);

    /* Carlin temple: 32360, 31782, 7 (Sector 1011, 993) */
    int carlin_ok = world_map_get_tile(32360, 31782, 7, &carlin_tile);
    TEST_ASSERT(carlin_ok == 1, "Carlin temple tile (32360, 31782, 7) should exist in world.pak");
    TEST_ASSERT(carlin_tile.count > 0, "Carlin temple tile should contain items");
    printf("  Carlin temple tile: %u items, base item ID: %u\n", (unsigned)carlin_tile.count, (unsigned)carlin_tile.items[0].id);

    /* Test 5: Per-sector delta modification, dirty tracking and save */
    printf("[TEST 5] Testing per-sector delta save & dirty tracking...\n");
    int test_x = 32015;
    int test_y = 32140;
    int test_z = 7;
    int sx = test_x / 32;
    int sy = test_y / 32;

    WorldMapTile before_tile;
    world_map_get_tile(test_x, test_y, test_z, &before_tile);
    uint8_t orig_count = before_tile.count;

    TEST_ASSERT(world_map_sector_is_dirty(sx, sy, test_z) == 0, "sector should initially be clean");

    /* Add a test item (ID 3031 = gold coin, subtype 50) */
    uint16_t custom_item_id = 3031;
    uint8_t custom_subtype = 50;
    int add_res = world_map_add_item(test_x, test_y, test_z, custom_item_id, custom_subtype, 0);
    TEST_ASSERT(add_res == 1, "world_map_add_item should succeed");
    TEST_ASSERT(world_map_sector_is_dirty(sx, sy, test_z) == 1, "sector should be marked dirty after add");

    /* Verify tile has the added item in cache */
    WorldMapTile mid_tile;
    world_map_get_tile(test_x, test_y, test_z, &mid_tile);
    TEST_ASSERT(mid_tile.count == orig_count + 1, "tile count should increase by 1");
    TEST_ASSERT(mid_tile.items[orig_count].id == custom_item_id, "top item ID should match added item");
    TEST_ASSERT(mid_tile.items[orig_count].subtype == custom_subtype, "subtype should match");

    /* Save delta file to map/XXXX-YYYY-ZZ.delta */
    char delta_path[256];
    snprintf(delta_path, sizeof(delta_path), "data/rookgaard/map/%04d-%04d-%02d.delta", sx, sy, test_z);
    unlink(delta_path); /* Remove any old delta file */

    int save_res = world_map_save_sector_delta(sx, sy, test_z);
    TEST_ASSERT(save_res == 1, "world_map_save_sector_delta should succeed");
    TEST_ASSERT(world_map_sector_is_dirty(sx, sy, test_z) == 0, "sector should be clean after save");

    /* Verify delta file was created and check its microscopic size! */
    FILE* df = fopen(delta_path, "rb");
    TEST_ASSERT(df != NULL, "delta file should exist on disk");
    long delta_size = 0;
    if (df) {
        fseek(df, 0, SEEK_END);
        delta_size = ftell(df);
        fclose(df);
    }
    printf("  Delta file created: %s (%ld bytes!)\n", delta_path, delta_size);
    TEST_ASSERT(delta_size > 0 && delta_size < 200, "delta file should be compact (< 200 bytes)");

    /* Test 6: Evict sector from cache and reload from world.pak + delta overlay */
    printf("[TEST 6] Testing eviction and reload with delta overlay...\n");
    /* Evict sector by streaming 2 completely different sectors */
    WorldMapTile evict1, evict2;
    world_map_get_tile(32097, 32202, 7, &evict1);
    world_map_get_tile(31940, 32040, 7, &evict2);

    /* Now re-load the modified sector! */
    WorldMapTile reloaded_tile;
    world_map_get_tile(test_x, test_y, test_z, &reloaded_tile);
    TEST_ASSERT(reloaded_tile.count == orig_count + 1, "reloaded tile count should include delta item");
    TEST_ASSERT(reloaded_tile.items[orig_count].id == custom_item_id, "reloaded top item should match delta");
    TEST_ASSERT(reloaded_tile.items[orig_count].subtype == custom_subtype, "reloaded subtype should match delta");
    printf("  Reloaded tile successfully restored modified items from .delta overlay!\n");

    /* Test 7: World Reset verification (delete delta file -> pristine state restored) */
    printf("[TEST 7] Testing instant World Reset by removing delta file...\n");
    unlink(delta_path);

    /* Evict sector again */
    world_map_get_tile(32097, 32202, 7, &evict1);
    world_map_get_tile(31940, 32040, 7, &evict2);

    /* Reload after delta removal */
    WorldMapTile reset_tile;
    world_map_get_tile(test_x, test_y, test_z, &reset_tile);
    TEST_ASSERT(reset_tile.count == orig_count, "tile count should revert to pristine base count");
    printf("  Tile reverted to pristine base state: %u items.\n", (unsigned)reset_tile.count);

    printf("\n==================================================\n");
    printf("  TEST RESULTS: %d Passed, %d Failed (Total %d)\n",
           g_asserts_run - g_asserts_failed, g_asserts_failed, g_asserts_run);
    printf("==================================================\n");

    return g_asserts_failed ? 1 : 0;
}
