/*
 * world_map.cpp - see world_map.h
 */
#include "world_map.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SECTOR_SIZE             32
#define SECTOR_TILE_COUNT       (SECTOR_SIZE * SECTOR_SIZE)
#define SECTOR_ITEM_CAPACITY    (SECTOR_TILE_COUNT * WORLD_MAP_TILE_ITEMS)
#define WORLD_ITEM_TYPE_COUNT   6000
#define WORLD_PATH_CAPACITY     512
#define SECTOR_LINE_CAPACITY    9216
#define SECTOR_CACHE_COUNT      2

#define TYPE_CUMULATIVE         16
#define TYPE_LIQUID             32

struct SectorTileIndex {
    uint16_t first;
    uint8_t count;
};

struct SectorCache {
    int valid;
    int exists;
    int sector_x;
    int sector_y;
    int sector_z;
    uint32_t age;
    SectorTileIndex tiles[SECTOR_TILE_COUNT];
    uint16_t item_ids[SECTOR_ITEM_CAPACITY];
    uint8_t item_subtypes[SECTOR_ITEM_CAPACITY];
    uint8_t item_flags[SECTOR_ITEM_CAPACITY];
    uint16_t item_count;
};

static int g_enabled;
static char g_sector_path[WORLD_PATH_CAPACITY];
static char g_objects_path[WORLD_PATH_CAPACITY];
static uint8_t g_type_flags[WORLD_ITEM_TYPE_COUNT];
static uint16_t g_type_speeds[WORLD_ITEM_TYPE_COUNT];
static long g_type_offsets[WORLD_ITEM_TYPE_COUNT];
static SectorCache g_caches[SECTOR_CACHE_COUNT];
static uint32_t g_cache_age;
/* The longest line in the supplied 7.7 map is 8,883 bytes. Keep this off
 * the task stack, since sector loads are infrequent and strictly serial. */
static char g_sector_line[SECTOR_LINE_CAPACITY];

static int path_join(char* out, int outcap, const char* root, const char* suffix)
{
    int n = snprintf(out, (size_t)outcap, "%s/%s", root, suffix);
    return n > 0 && n < outcap;
}

static int load_object_types(void)
{
    FILE* file = fopen(g_objects_path, "rb");
    if (!file) {
        return 0;
    }

    memset(g_type_flags, 0, sizeof(g_type_flags));
    memset(g_type_speeds, 0, sizeof(g_type_speeds));
    for (int i = 0; i < WORLD_ITEM_TYPE_COUNT; ++i) {
        g_type_offsets[i] = -1;
    }
    char line[512];
    int type_id = -1;
    for (;;) {
        long line_offset = ftell(file);
        if (!fgets(line, sizeof(line), file)) {
            break;
        }
        int parsed_id;
        if (sscanf(line, "TypeID = %d", &parsed_id) == 1) {
            type_id = parsed_id;
            if (type_id >= 0 && type_id < WORLD_ITEM_TYPE_COUNT) {
                g_type_offsets[type_id] = line_offset;
            }
            continue;
        }
        if (type_id < 0 || type_id >= WORLD_ITEM_TYPE_COUNT) {
            continue;
        }
        if (strstr(line, "Attributes")) {
            const char* waypoints = strstr(line, "Waypoints=");
            if (waypoints) {
                long speed = strtol(waypoints + 10, 0, 10);
                if (speed > 0 && speed <= 0xFFFF) {
                    g_type_speeds[type_id] = (uint16_t)speed;
                }
            }
            continue;
        }
        if (strstr(line, "Flags") == 0) {
            continue;
        }
        uint8_t flags = 0;
        if (strstr(line, "Cumulative")) {
            flags |= WORLD_MAP_ITEM_SUBTYPE | TYPE_CUMULATIVE;
        }
        if (strstr(line, "LiquidContainer") || strstr(line, "LiquidPool")) {
            flags |= WORLD_MAP_ITEM_SUBTYPE | TYPE_LIQUID;
        }
        if (strstr(line, "Unpass")) {
            flags |= WORLD_MAP_ITEM_BLOCKS;
        }
        if (strstr(line, "Bank") || strstr(line, "Clip") ||
            strstr(line, "Bottom") || strstr(line, "Top")) {
            flags |= WORLD_MAP_ITEM_BEFORE_CREATURE;
        }
        g_type_flags[type_id] = flags;
    }
    fclose(file);
    return 1;
}

int world_map_init(const char* root, int start_x, int start_y, int start_z)
{
    g_enabled = 0;
    memset(g_caches, 0, sizeof(g_caches));
    g_cache_age = 0;
    if (!root || !root[0] ||
        !path_join(g_sector_path, sizeof(g_sector_path), root, "origmap") ||
        !path_join(g_objects_path, sizeof(g_objects_path), root, "dat/objects.srv") ||
        !load_object_types()) {
        return 0;
    }

    char probe[WORLD_PATH_CAPACITY];
    int n = snprintf(probe, sizeof(probe), "%s/%04d-%04d-%02d.sec",
                     g_sector_path, start_x / SECTOR_SIZE,
                     start_y / SECTOR_SIZE, start_z);
    if (n <= 0 || n >= (int)sizeof(probe)) {
        return 0;
    }
    FILE* file = fopen(probe, "rb");
    if (!file) {
        return 0;
    }
    fclose(file);
    g_enabled = 1;
    return 1;
}

int world_map_enabled(void)
{
    return g_enabled;
}

static const char* find_object_end(const char* p)
{
    int depth = 1;
    int quoted = 0;
    int escaped = 0;
    for (; *p; ++p) {
        if (quoted) {
            if (escaped) {
                escaped = 0;
            } else if (*p == '\\') {
                escaped = 1;
            } else if (*p == '"') {
                quoted = 0;
            }
            continue;
        }
        if (*p == '"') {
            quoted = 1;
        } else if (*p == '{') {
            ++depth;
        } else if (*p == '}') {
            --depth;
            if (depth == 0) {
                return p;
            }
        } else if (*p == ',' && depth == 1) {
            return p;
        }
    }
    return p;
}

static int object_attribute(const char* begin, const char* end,
                            const char* name, int fallback)
{
    size_t name_len = strlen(name);
    int depth = 1;
    int quoted = 0;
    int escaped = 0;
    for (const char* p = begin; p < end; ++p) {
        if (quoted) {
            if (escaped) {
                escaped = 0;
            } else if (*p == '\\') {
                escaped = 1;
            } else if (*p == '"') {
                quoted = 0;
            }
            continue;
        }
        if (*p == '"') {
            quoted = 1;
        } else if (*p == '{') {
            ++depth;
        } else if (*p == '}') {
            --depth;
        } else if (depth == 1 && p + name_len + 1 < end &&
                   strncmp(p, name, name_len) == 0 && p[name_len] == '=') {
            return (int)strtol(p + name_len + 1, 0, 10);
        }
    }
    return fallback;
}

static void add_sector_item(SectorCache* cache, SectorTileIndex* tile, int id,
                            const char* attributes, const char* end)
{
    if (id < 100 || id >= WORLD_ITEM_TYPE_COUNT ||
        tile->count >= WORLD_MAP_TILE_ITEMS ||
        cache->item_count >= SECTOR_ITEM_CAPACITY) {
        return;
    }

    uint8_t flags = g_type_flags[id];
    int subtype = 0;
    if (flags & WORLD_MAP_ITEM_SUBTYPE) {
        subtype = object_attribute(attributes, end, "Amount", -1);
        if (subtype < 0) {
            subtype = object_attribute(attributes, end, "ContainerLiquidType", -1);
        }
        if (subtype < 0) {
            subtype = object_attribute(attributes, end, "PoolLiquidType", -1);
        }
        if (subtype < 0) {
            subtype = object_attribute(attributes, end, "LiquidType", -1);
        }
        if (subtype < 0) {
            subtype = (flags & TYPE_CUMULATIVE) ? 1 : 0;
        }
    }
    if (subtype < 0) {
        subtype = 0;
    } else if (subtype > 100 && (flags & TYPE_CUMULATIVE)) {
        subtype = 100;
    } else if (subtype > 255) {
        subtype = 255;
    }

    cache->item_ids[cache->item_count] = (uint16_t)id;
    cache->item_subtypes[cache->item_count] = (uint8_t)subtype;
    cache->item_flags[cache->item_count] =
        (uint8_t)(flags & (WORLD_MAP_ITEM_SUBTYPE | WORLD_MAP_ITEM_BLOCKS |
                           WORLD_MAP_ITEM_BEFORE_CREATURE));
    ++cache->item_count;
    ++tile->count;
}

static void parse_content(SectorCache* cache, SectorTileIndex* tile,
                          const char* content)
{
    const char* p = content;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ',') {
            ++p;
        }
        if (*p == '}' || *p == '\r' || *p == '\n' || *p == 0) {
            return;
        }
        if (*p < '0' || *p > '9') {
            ++p;
            continue;
        }

        char* after_id = 0;
        int id = (int)strtol(p, &after_id, 10);
        if (after_id == p) {
            return;
        }
        const char* end = find_object_end(after_id);
        add_sector_item(cache, tile, id, after_id, end);
        if (*end != ',') {
            return;
        }
        p = end + 1;
    }
}

static void load_sector(SectorCache* cache, int sector_x, int sector_y,
                        int sector_z)
{
    cache->valid = 1;              /* cache missing sectors too */
    cache->exists = 0;
    cache->sector_x = sector_x;
    cache->sector_y = sector_y;
    cache->sector_z = sector_z;
    cache->age = ++g_cache_age;
    cache->item_count = 0;
    memset(cache->tiles, 0, sizeof(cache->tiles));

    char filename[WORLD_PATH_CAPACITY];
    int n = snprintf(filename, sizeof(filename), "%s/%04d-%04d-%02d.sec",
                     g_sector_path, sector_x, sector_y, sector_z);
    if (n <= 0 || n >= (int)sizeof(filename)) {
        return;
    }
    FILE* file = fopen(filename, "rb");
    if (!file) {
        return;
    }

    while (fgets(g_sector_line, sizeof(g_sector_line), file)) {
        int local_x;
        int local_y;
        if (sscanf(g_sector_line, "%d-%d:", &local_x, &local_y) != 2 ||
            local_x < 0 || local_x >= SECTOR_SIZE ||
            local_y < 0 || local_y >= SECTOR_SIZE) {
            continue;
        }
        char* content = strstr(g_sector_line, "Content={");
        if (!content) {
            continue;
        }
        SectorTileIndex* tile =
            &cache->tiles[local_x * SECTOR_SIZE + local_y];
        tile->first = cache->item_count;
        parse_content(cache, tile, content + 9);
    }
    fclose(file);
    cache->exists = 1;
}

static SectorCache* get_sector(int sector_x, int sector_y, int sector_z)
{
    SectorCache* oldest = &g_caches[0];
    for (int i = 0; i < SECTOR_CACHE_COUNT; ++i) {
        SectorCache* cache = &g_caches[i];
        if (cache->valid && cache->sector_x == sector_x &&
            cache->sector_y == sector_y && cache->sector_z == sector_z) {
            cache->age = ++g_cache_age;
            return cache;
        }
        if (!cache->valid || cache->age < oldest->age) {
            oldest = cache;
        }
    }
    load_sector(oldest, sector_x, sector_y, sector_z);
    return oldest;
}

int world_map_get_tile(int x, int y, int z, WorldMapTile* tile)
{
    if (!tile) {
        return 0;
    }
    tile->count = 0;
    if (!g_enabled || x < 0 || y < 0 || z < 0 || z > 15) {
        return 0;
    }

    int sector_x = x / SECTOR_SIZE;
    int sector_y = y / SECTOR_SIZE;
    SectorCache* cache = get_sector(sector_x, sector_y, z);
    if (!cache->exists) {
        return 0;
    }

    const SectorTileIndex* index =
        &cache->tiles[(x % SECTOR_SIZE) * SECTOR_SIZE + (y % SECTOR_SIZE)];
    tile->count = index->count;
    for (uint8_t i = 0; i < index->count; ++i) {
        uint16_t source = (uint16_t)(index->first + i);
        tile->items[i].id = cache->item_ids[source];
        tile->items[i].subtype = cache->item_subtypes[source];
        tile->items[i].flags = cache->item_flags[source];
    }
    return tile->count > 0;
}

int world_map_is_walkable(int x, int y, int z)
{
    WorldMapTile tile;
    if (!world_map_get_tile(x, y, z, &tile)) {
        return 0;
    }
    for (uint8_t i = 0; i < tile.count; ++i) {
        if (tile.items[i].flags & WORLD_MAP_ITEM_BLOCKS) {
            return 0;
        }
    }
    return 1;
}

uint16_t world_map_walk_speed(int x, int y, int z, uint16_t fallback)
{
    WorldMapTile tile;
    if (!world_map_get_tile(x, y, z, &tile) || tile.count == 0) {
        return fallback;
    }
    uint16_t speed = g_type_speeds[tile.items[0].id];
    return speed ? speed : fallback;
}

void world_map_look_text(uint16_t item_id, char* out, int outcap)
{
    if (!out || outcap <= 0) {
        return;
    }
    out[0] = 0;
    FILE* file = item_id < WORLD_ITEM_TYPE_COUNT && g_type_offsets[item_id] >= 0
        ? fopen(g_objects_path, "rb") : 0;
    if (file) {
        char line[512];
        fseek(file, g_type_offsets[item_id], SEEK_SET);
        int first_type = 1;
        while (fgets(line, sizeof(line), file)) {
            int parsed_id;
            if (sscanf(line, "TypeID = %d", &parsed_id) == 1) {
                if (!first_type) {
                    break;
                }
                first_type = 0;
                continue;
            }
            char name[256];
            if (sscanf(line, "Name = \"%255[^\"]\"", name) == 1) {
                snprintf(out, (size_t)outcap, "You see %s.", name);
                break;
            }
        }
        fclose(file);
    }
    if (!out[0]) {
        snprintf(out, (size_t)outcap, "You see an item (client id %u).",
                 (unsigned)item_id);
    }
    out[outcap - 1] = 0;
}
