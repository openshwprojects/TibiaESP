/*
 * world_map.cpp - see world_map.h
 */
#include "world_map.h"
#include "miniz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <direct.h>
#include <io.h>
#define WM_MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define WM_MKDIR(p) mkdir(p, 0777)
#endif

#define PAK_MAGIC               "TIBPAK01"
#define DELTA_MAGIC             "TDEL"
#define PAK_MAX_ENTRIES         2048

#define SECTOR_SIZE             32
#define SECTOR_TILE_COUNT       (SECTOR_SIZE * SECTOR_SIZE)
#define SECTOR_ITEM_CAPACITY    4096
#define WORLD_ITEM_TYPE_COUNT   6000
#define WORLD_PATH_CAPACITY     512
#define SECTOR_LINE_CAPACITY    9216
#if defined(ESP_PLATFORM)
#define SECTOR_CACHE_COUNT        64
#define SECTOR_HASH_SIZE          256
#define OBJECT_ACTION_CACHE_COUNT 256
#else
#define SECTOR_CACHE_COUNT        4096
#define SECTOR_HASH_SIZE          16384
#define OBJECT_ACTION_CACHE_COUNT 2048
#endif
#define OBJECT_NAME_CACHE_COUNT   128
#define OBJECT_NAME_CACHE_CAPACITY 32

#define TYPE_CUMULATIVE         0x00100u
#define TYPE_LIGHT              0x00200u
#define TYPE_CONTAINER          0x00400u
#define TYPE_LOOT_BAG           0x00800u
#define TYPE_CORPSE             0x01000u
#define TYPE_EXPIRE             0x02000u
#define TYPE_TAKE               0x04000u
#define TYPE_CLOTHES            0x08000u
#define TYPE_WEAPON             0x10000u
#define TYPE_SHIELD             0x20000u
#define TYPE_BOW                0x40000u
#define TYPE_THROW              0x80000u
#define TYPE_WAND              0x100000u
#define TYPE_AMMO              0x200000u
#define TYPE_ARMOR             0x400000u
#define TYPE_ROTATE            0x800000u
#define TYPE_WRITE            0x1000000u
#define TYPE_EXISTS          0x80000000u
#define PUBLIC_TYPE_FLAGS       0x000FFu

struct PakSectorEntry {
    uint16_t sx;
    uint16_t sy;
    uint8_t sz;
    uint8_t flags;
    uint32_t offset;
    uint32_t comp_size;
    uint32_t uncomp_size;
};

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
    uint8_t dirty;
    uint32_t dirty_tiles[SECTOR_SIZE];
    SectorTileIndex tiles[SECTOR_TILE_COUNT];
    uint16_t item_ids[SECTOR_ITEM_CAPACITY];
    uint8_t item_subtypes[SECTOR_ITEM_CAPACITY];
    uint8_t item_flags[SECTOR_ITEM_CAPACITY];
    uint16_t item_count;
};

/* Action metadata is queried repeatedly while items are used or decay.  Keep
 * a small, bounded working set rather than reopening objects.srv once for
 * every individual attribute. */
struct ObjectActionCacheEntry {
    uint32_t total_expire_time;
    uint32_t age;
    uint16_t change_target;
    uint16_t keydoor_target;
    uint16_t rotate_target;
    uint16_t expire_target;
    uint16_t item_id;
    uint8_t brightness;
    uint8_t light_color;
    uint8_t valid;
};

/* The supplied 7.7 catalogue's longest name is 28 bytes. Keep a tiny
 * round-robin working set for repeated container refreshes; unexpectedly
 * longer names are still returned correctly, but are not cached. */
struct ObjectNameCacheEntry {
    char name[OBJECT_NAME_CACHE_CAPACITY];
    uint16_t item_id;
    uint8_t valid;
};

int g_world_map_enabled = 0;
uint32_t g_world_map_mutation_epoch = 1u;
int g_world_map_catalog_ready = 0;
const uint32_t* g_world_map_type_flags = 0;
const uint16_t* g_world_map_type_speeds = 0;
const uint32_t* g_world_map_type_weights = 0;
#define g_enabled g_world_map_enabled
#define g_sector_mutation_epoch g_world_map_mutation_epoch
#define g_metadata_loaded g_world_map_catalog_ready
static char g_sector_path[WORLD_PATH_CAPACITY];
static char g_snapshot_path[WORLD_PATH_CAPACITY];
static char g_delta_path[WORLD_PATH_CAPACITY];
static int g_snapshot_enabled;
static int g_snapshot_full;
static int g_origmap_enabled;
static char g_objects_path[WORLD_PATH_CAPACITY];
static char g_moveuse_path[WORLD_PATH_CAPACITY];

#define MAX_MOVEUSE_PORTALS     256
#define MAX_MOVEUSE_COORD_RULES 1024

struct MoveUsePortal {
    uint16_t src_x;
    uint16_t src_y;
    uint8_t  src_z;
    uint8_t  set_start;
    uint16_t dst_x;
    uint16_t dst_y;
    uint8_t  dst_z;
    uint8_t  pad;
};

struct MoveUseCoordRule {
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint8_t  trigger;
    uint16_t obj_type;
    uint16_t seq;
    uint16_t pad;
    uint32_t offset;
};

struct WorldMapData {
    uint32_t type_flags[WORLD_ITEM_TYPE_COUNT];
    uint16_t type_speeds[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_capacities[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_font_sizes[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_collision_moves[WORLD_ITEM_TYPE_COUNT];
    uint32_t type_weights[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_body_positions[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_weapon_types[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_attacks[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_defenses[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_armors[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_ranges[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_ammo_types[WORLD_ITEM_TYPE_COUNT];
    uint8_t type_source_liquids[WORLD_ITEM_TYPE_COUNT];
    uint16_t type_disguise_targets[WORLD_ITEM_TYPE_COUNT];
    long type_offsets[WORLD_ITEM_TYPE_COUNT];
    SectorCache caches[SECTOR_CACHE_COUNT];
    SectorCache empty_sector;
    uint32_t sector_ages[SECTOR_CACHE_COUNT];
#if !defined(ESP_PLATFORM)
    int16_t sector_grid[16][64][64];
#endif
    int16_t sector_hash[SECTOR_HASH_SIZE];
    uint64_t sector_missing_bits[1024];
    uint64_t sector_no_delta_bits[1024];
    PakSectorEntry pak_entries[PAK_MAX_ENTRIES];
    uint32_t pak_entry_count;
    MoveUsePortal portals[MAX_MOVEUSE_PORTALS];
    uint16_t portal_count;
    MoveUseCoordRule coord_rules[MAX_MOVEUSE_COORD_RULES];
    uint16_t coord_rule_count;
    uint32_t coord_rule_pool_used;
    char coord_rule_pool[147456];
    tinfl_decompressor decomp;
    char pak_path[WORLD_PATH_CAPACITY];
    char uncomp_buf[98304];
    unsigned char comp_buf[32768];
    char sector_line[SECTOR_LINE_CAPACITY];
};

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
static WorldMapData* g_map_data = NULL;
#else
static WorldMapData g_map_data_storage;
static WorldMapData* g_map_data = &g_map_data_storage;
#endif

#define g_type_flags           (g_map_data->type_flags)
#define g_type_speeds          (g_map_data->type_speeds)
#define g_type_capacities      (g_map_data->type_capacities)
#define g_type_font_sizes      (g_map_data->type_font_sizes)
#define g_type_collision_moves (g_map_data->type_collision_moves)
#define g_type_weights         (g_map_data->type_weights)
#define g_type_body_positions  (g_map_data->type_body_positions)
#define g_type_weapon_types    (g_map_data->type_weapon_types)
#define g_type_attacks         (g_map_data->type_attacks)
#define g_type_defenses        (g_map_data->type_defenses)
#define g_type_armors          (g_map_data->type_armors)
#define g_type_ranges          (g_map_data->type_ranges)
#define g_type_ammo_types      (g_map_data->type_ammo_types)
#define g_type_source_liquids  (g_map_data->type_source_liquids)
#define g_type_disguise_targets (g_map_data->type_disguise_targets)
#define g_type_offsets         (g_map_data->type_offsets)
#define g_caches               (g_map_data->caches)
#define g_pak_entries          (g_map_data->pak_entries)
#define g_pak_entry_count      (g_map_data->pak_entry_count)
#define g_portals              (g_map_data->portals)
#define g_portal_count         (g_map_data->portal_count)
#define g_coord_rules          (g_map_data->coord_rules)
#define g_coord_rule_count     (g_map_data->coord_rule_count)
#define g_coord_rule_pool_used (g_map_data->coord_rule_pool_used)
#define g_coord_rule_pool      (g_map_data->coord_rule_pool)
#define g_pak_path             (g_map_data->pak_path)
#define g_uncomp_buf           (g_map_data->uncomp_buf)
#define g_comp_buf             (g_map_data->comp_buf)
#define g_sector_line          (g_map_data->sector_line)

static FILE* g_pak_file;
static char g_map_root_path[WORLD_PATH_CAPACITY];
/* g_metadata_loaded aliased to g_world_map_catalog_ready above */
static uint32_t g_cache_age;
static int g_sector_used_count;
static int g_delta_dir_has_files = 1;
static SectorCache* g_last_sector;
static ObjectActionCacheEntry g_object_action_cache[OBJECT_ACTION_CACHE_COUNT];
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
struct PcEquipInfoEntry {
    uint32_t weight;
    uint16_t flags;
    uint8_t  body_position;
    uint8_t  weapon_type;
    uint8_t  attack;
    uint8_t  defense;
    uint8_t  armor;
    uint8_t  range;
    uint8_t  ammo_type;
    uint8_t  exists;
    uint8_t  pad0;
    uint8_t  pad1;
};
static PcEquipInfoEntry s_pc_equip_info[WORLD_ITEM_TYPE_COUNT];
#endif
static uint32_t g_object_action_cache_age;
#if !defined(ESP_PLATFORM)
static int16_t g_object_action_idx[WORLD_ITEM_TYPE_COUNT];
static int g_object_action_used;
#endif
struct DoorInfoCacheEntry {
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint8_t  found;
    uint16_t key_hole;
    uint16_t level;
    uint16_t quest;
    uint8_t  valid;
};
static DoorInfoCacheEntry g_door_info_cache[64];
static uint8_t g_door_info_cache_next = 0;
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
#define PC_SEC_MAGIC           "SECPC001"
#define PC_SEC_REC_MAGIC       0x53454331u
#define PC_SEC_REC_END_MAGIC   0x31434553u
#define PC_SEC_MAX_BYTES       (64u * 1024u * 1024u)
static uint8_t* g_pc_sec_buf = 0;
static size_t g_pc_sec_len = 0;
static uint32_t g_pc_sec_off[16][64][64];
static char g_pc_sec_path[WORLD_PATH_CAPACITY];
static uint64_t g_pc_sec_meta_fp = 0u;
static uint32_t g_pc_sec_mode_flags = 0u;
static FILE* g_pc_sec_append = 0;
static int g_pc_sec_enabled = 0;

static void pc_sec_cache_close(void)
{
    if (g_pc_sec_append) {
        fclose(g_pc_sec_append);
        g_pc_sec_append = 0;
    }
    if (g_pc_sec_buf) {
        free(g_pc_sec_buf);
        g_pc_sec_buf = 0;
    }
    g_pc_sec_len = 0;
    memset(g_pc_sec_off, 0, sizeof(g_pc_sec_off));
    g_pc_sec_path[0] = '\0';
    g_pc_sec_meta_fp = 0u;
    g_pc_sec_mode_flags = 0u;
    g_pc_sec_enabled = 0;
}

static void pc_sec_cache_open(const char* root, uint64_t meta_fp)
{
    pc_sec_cache_close();
    if (!root || !root[0] || meta_fp == 0u || g_pak_entry_count > 0 ||
        (!g_snapshot_enabled && !g_origmap_enabled)) {
        return;
    }
    int n = snprintf(g_pc_sec_path, sizeof(g_pc_sec_path), "%s/sectors_pc.bin", root);
    if (n <= 0 || n >= (int)sizeof(g_pc_sec_path)) {
        g_pc_sec_path[0] = '\0';
        return;
    }
    g_pc_sec_meta_fp = meta_fp;
    g_pc_sec_mode_flags = (g_snapshot_enabled ? 1u : 0u) |
                          (g_snapshot_full ? 2u : 0u) |
                          (g_origmap_enabled ? 4u : 0u);
    g_pc_sec_enabled = 1;

    FILE* f = fopen(g_pc_sec_path, "rb");
    if (!f) {
        return;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return;
    }
    long fsz = ftell(f);
    if (fsz < 24 || (unsigned long)fsz > (unsigned long)PC_SEC_MAX_BYTES) {
        fclose(f);
        remove(g_pc_sec_path);
        return;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return;
    }
    uint8_t* buf = (uint8_t*)malloc((size_t)fsz);
    if (!buf) {
        fclose(f);
        return;
    }
    if (fread(buf, 1, (size_t)fsz, f) != (size_t)fsz) {
        free(buf);
        fclose(f);
        return;
    }
    fclose(f);

    uint64_t file_fp = 0u;
    uint32_t file_flags = 0u;
    memcpy(&file_fp, buf + 8, sizeof(uint64_t));
    memcpy(&file_flags, buf + 16, sizeof(uint32_t));
    if (memcmp(buf, PC_SEC_MAGIC, 8) != 0 ||
        file_fp != g_pc_sec_meta_fp ||
        file_flags != g_pc_sec_mode_flags) {
        free(buf);
        remove(g_pc_sec_path);
        return;
    }

    g_pc_sec_buf = buf;
    g_pc_sec_len = (size_t)fsz;

    size_t pos = 24u;
    while (pos + 12u + SECTOR_TILE_COUNT + 4u <= g_pc_sec_len) {
        uint32_t rmagic = 0u;
        uint16_t sx = 0u, sy = 0u, icount = 0u;
        uint8_t sz = 0u;
        memcpy(&rmagic, buf + pos, 4u);
        if (rmagic != PC_SEC_REC_MAGIC) {
            break;
        }
        memcpy(&sx, buf + pos + 4u, 2u);
        memcpy(&sy, buf + pos + 6u, 2u);
        sz = buf[pos + 8u];
        memcpy(&icount, buf + pos + 10u, 2u);
        if (icount > SECTOR_ITEM_CAPACITY) {
            break;
        }
        size_t rec_size = 12u + SECTOR_TILE_COUNT + (size_t)icount * 4u + 4u;
        if (pos + rec_size > g_pc_sec_len) {
            break;
        }
        uint32_t emagic = 0u;
        memcpy(&emagic, buf + pos + rec_size - 4u, 4u);
        if (emagic != PC_SEC_REC_END_MAGIC) {
            break;
        }
        int gx = (int)sx - 992;
        int gy = (int)sy - 976;
        if (sz < 16u && gx >= 0 && gx < 64 && gy >= 0 && gy < 64) {
            g_pc_sec_off[sz][gx][gy] = (uint32_t)pos;
        }
        pos += rec_size;
    }
}

static int pc_sec_cache_load_into(SectorCache* cache, int sx, int sy, int sz)
{
    if (!g_pc_sec_buf) {
        return 0;
    }
    int gx = sx - 992;
    int gy = sy - 976;
    if ((unsigned)sz >= 16u || (unsigned)gx >= 64u || (unsigned)gy >= 64u) {
        return 0;
    }
    uint32_t off = g_pc_sec_off[sz][gx][gy];
    if (off < 24u || off == 0xFFFFFFFFu) {
        return 0;
    }
    const uint8_t* p = g_pc_sec_buf + off;
    uint16_t icount = 0u;
    memcpy(&icount, p + 10u, 2u);
    if (icount > SECTOR_ITEM_CAPACITY) {
        return 0;
    }
    const uint8_t* counts = p + 12u;
    const uint8_t* ids_ptr = counts + SECTOR_TILE_COUNT;
    const uint8_t* sub_ptr = ids_ptr + (size_t)icount * 2u;
    const uint8_t* flg_ptr = sub_ptr + (size_t)icount;

    uint16_t first = 0u;
    for (int i = 0; i < SECTOR_TILE_COUNT; ++i) {
        uint8_t c = counts[i];
        cache->tiles[i].first = first;
        cache->tiles[i].count = c;
        first = (uint16_t)(first + c);
    }
    if (icount > 0u) {
        memcpy(cache->item_ids, ids_ptr, (size_t)icount * 2u);
        memcpy(cache->item_subtypes, sub_ptr, (size_t)icount);
        memcpy(cache->item_flags, flg_ptr, (size_t)icount);
    }
    cache->item_count = icount;
    cache->exists = 1;
    return 1;
}

static void pc_sec_cache_append(const SectorCache* cache)
{
    if (!g_pc_sec_enabled || !cache || !cache->exists || !g_pc_sec_path[0]) {
        return;
    }
    int gx = cache->sector_x - 992;
    int gy = cache->sector_y - 976;
    if ((unsigned)cache->sector_z >= 16u || (unsigned)gx >= 64u || (unsigned)gy >= 64u) {
        return;
    }
    if (g_pc_sec_off[cache->sector_z][gx][gy] != 0u) {
        return;
    }
    if (!g_pc_sec_append) {
        FILE* probe = fopen(g_pc_sec_path, "rb");
        int need_hdr = 1;
        if (probe) {
            uint8_t hdr[24];
            if (fread(hdr, 1, 24u, probe) == 24u && memcmp(hdr, PC_SEC_MAGIC, 8) == 0) {
                uint64_t ffp = 0u;
                uint32_t ffl = 0u;
                memcpy(&ffp, hdr + 8, sizeof(uint64_t));
                memcpy(&ffl, hdr + 16, sizeof(uint32_t));
                if (ffp == g_pc_sec_meta_fp && ffl == g_pc_sec_mode_flags) {
                    need_hdr = 0;
                }
            }
            fclose(probe);
        }
        g_pc_sec_append = fopen(g_pc_sec_path, need_hdr ? "wb" : "ab");
        if (!g_pc_sec_append) {
            g_pc_sec_enabled = 0;
            return;
        }
        if (need_hdr) {
            uint8_t hdr[24];
            memset(hdr, 0, sizeof(hdr));
            memcpy(hdr, PC_SEC_MAGIC, 8);
            memcpy(hdr + 8, &g_pc_sec_meta_fp, sizeof(uint64_t));
            memcpy(hdr + 16, &g_pc_sec_mode_flags, sizeof(uint32_t));
            if (fwrite(hdr, 1, 24u, g_pc_sec_append) != 24u) {
                fclose(g_pc_sec_append);
                g_pc_sec_append = 0;
                g_pc_sec_enabled = 0;
                return;
            }
        }
    }

    static uint8_t rec_buf[12u + SECTOR_TILE_COUNT + SECTOR_ITEM_CAPACITY * 4u + 4u];
    uint8_t* counts = rec_buf + 12u;
    uint16_t packed_ids[SECTOR_ITEM_CAPACITY];
    uint8_t packed_sub[SECTOR_ITEM_CAPACITY];
    uint8_t packed_flg[SECTOR_ITEM_CAPACITY];
    uint16_t out_n = 0u;
    for (int t = 0; t < SECTOR_TILE_COUNT; ++t) {
        uint8_t cnt = cache->tiles[t].count;
        uint16_t first = cache->tiles[t].first;
        if ((uint32_t)out_n + (uint32_t)cnt > SECTOR_ITEM_CAPACITY) {
            cnt = (uint8_t)(SECTOR_ITEM_CAPACITY - out_n);
        }
        counts[t] = cnt;
        for (uint8_t k = 0; k < cnt; ++k) {
            packed_ids[out_n] = cache->item_ids[first + k];
            packed_sub[out_n] = cache->item_subtypes[first + k];
            packed_flg[out_n] = cache->item_flags[first + k];
            ++out_n;
        }
    }
    uint32_t rmagic = PC_SEC_REC_MAGIC;
    uint16_t sx = (uint16_t)cache->sector_x;
    uint16_t sy = (uint16_t)cache->sector_y;
    uint8_t sz = (uint8_t)cache->sector_z;
    uint8_t pad = 0u;
    uint32_t emagic = PC_SEC_REC_END_MAGIC;
    memcpy(rec_buf, &rmagic, 4u);
    memcpy(rec_buf + 4u, &sx, 2u);
    memcpy(rec_buf + 6u, &sy, 2u);
    rec_buf[8u] = sz;
    rec_buf[9u] = pad;
    memcpy(rec_buf + 10u, &out_n, 2u);
    uint8_t* ids_dst = counts + SECTOR_TILE_COUNT;
    uint8_t* sub_dst = ids_dst + (size_t)out_n * 2u;
    uint8_t* flg_dst = sub_dst + (size_t)out_n;
    if (out_n > 0u) {
        memcpy(ids_dst, packed_ids, (size_t)out_n * 2u);
        memcpy(sub_dst, packed_sub, (size_t)out_n);
        memcpy(flg_dst, packed_flg, (size_t)out_n);
    }
    memcpy(flg_dst + (size_t)out_n, &emagic, 4u);
    size_t rec_size = 12u + SECTOR_TILE_COUNT + (size_t)out_n * 4u + 4u;
    if (fwrite(rec_buf, 1, rec_size, g_pc_sec_append) == rec_size) {
        g_pc_sec_off[cache->sector_z][gx][gy] = 0xFFFFFFFFu;
    }
}
#endif
static ObjectNameCacheEntry g_object_name_cache[OBJECT_NAME_CACHE_COUNT];
static uint8_t g_object_name_cache_next;

static inline int sector_bitmap_index(int sx, int sy, int sz,
                                      uint32_t* word_idx, uint64_t* bit_mask);

static void refresh_delta_dir_presence(void)
{
#ifdef _WIN32
    g_delta_dir_has_files = 0;
    const char* dirs[2] = { g_delta_path, g_snapshot_path };
    for (int di = 0; di < 2; ++di) {
        if (!dirs[di] || !dirs[di][0]) continue;
        if (di == 1 && g_delta_path[0] && strcmp(g_delta_path, g_snapshot_path) == 0) continue;
        char pat[WORLD_PATH_CAPACITY];
        int n = snprintf(pat, sizeof(pat), "%s/*.delta", dirs[di]);
        if (n <= 0 || n >= (int)sizeof(pat)) continue;
        struct _finddata_t fd;
        intptr_t h = _findfirst(pat, &fd);
        if (h != -1) {
            _findclose(h);
            g_delta_dir_has_files = 1;
            return;
        }
    }
#else
    g_delta_dir_has_files = 1;
#endif
}

static void mark_present_sec_dir(const char* dir)
{
#ifdef _WIN32
    if (!dir || !dir[0] || !g_map_data) return;
    char pat[WORLD_PATH_CAPACITY];
    int n = snprintf(pat, sizeof(pat), "%s/*.sec", dir);
    if (n <= 0 || n >= (int)sizeof(pat)) return;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileExA(pat, FindExInfoBasic, &fd,
                                FindExSearchNameMatch, 0,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const char* fn = fd.cFileName;
        if (fn[0] && fn[1] && fn[2] && fn[3] && fn[4] == '-' &&
            fn[5] && fn[6] && fn[7] && fn[8] && fn[9] == '-' &&
            fn[10] && fn[11] && fn[12] == '.' && fn[13] == 's' &&
            fn[14] == 'e' && fn[15] == 'c' && fn[16] == '\0') {
            int sx = (fn[0] - '0') * 1000 + (fn[1] - '0') * 100 +
                     (fn[2] - '0') * 10 + (fn[3] - '0');
            int sy = (fn[5] - '0') * 1000 + (fn[6] - '0') * 100 +
                     (fn[7] - '0') * 10 + (fn[8] - '0');
            int sz = (fn[10] - '0') * 10 + (fn[11] - '0');
            uint32_t m_word = 0;
            uint64_t m_bit = 0;
            if (sector_bitmap_index(sx, sy, sz, &m_word, &m_bit)) {
                g_map_data->sector_missing_bits[m_word] &= ~m_bit;
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    (void)dir;
#endif
}

#if !defined(ESP_PLATFORM)
static uint64_t world_map_meta_fingerprint(const char* obj_path, const char* mu_path)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA a1, a2;
    if (!GetFileAttributesExA(obj_path, GetFileExInfoStandard, &a1) ||
        !GetFileAttributesExA(mu_path, GetFileExInfoStandard, &a2)) {
        return 0u;
    }
    const uint64_t prime = (static_cast<uint64_t>(0x00000100u) << 32) | 0x000001B3u;
    uint64_t h = (static_cast<uint64_t>(0xCBF29CE4u) << 32) | 0x84222325u;
    h = (h ^ (uint64_t)a1.nFileSizeLow) * prime;
    h = (h ^ (uint64_t)a1.nFileSizeHigh) * prime;
    h = (h ^ (uint64_t)a1.ftLastWriteTime.dwLowDateTime) * prime;
    h = (h ^ (uint64_t)a1.ftLastWriteTime.dwHighDateTime) * prime;
    h = (h ^ (uint64_t)a2.nFileSizeLow) * prime;
    h = (h ^ (uint64_t)a2.nFileSizeHigh) * prime;
    h = (h ^ (uint64_t)a2.ftLastWriteTime.dwLowDateTime) * prime;
    h = (h ^ (uint64_t)a2.ftLastWriteTime.dwHighDateTime) * prime;
    return h ? h : 1u;
#else
    (void)obj_path;
    (void)mu_path;
    return 0u;
#endif
}
#endif

static int parse_u32_attribute(const char* line, const char* name,
                               uint32_t* out);

static int path_join(char* out, int outcap, const char* root, const char* suffix)
{
    int n = snprintf(out, (size_t)outcap, "%s/%s", root, suffix);
    return n > 0 && n < outcap;
}

static void parse_object_attributes_line(int type_id, const char* line)
{
    const char* begin = strchr(line, '{');
    const char* end = begin ? strchr(begin + 1, '}') : 0;
    if (!begin || !end) {
        return;
    }
    const char* p = begin + 1;
    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == ',')) {
            ++p;
        }
        const char* key = p;
        while (p < end && *p != '=' && *p != ',' && *p != ' ' && *p != '\t') {
            ++p;
        }
        size_t klen = (size_t)(p - key);
        if (p < end && *p == '=') {
            ++p;
            char* val_end = 0;
            unsigned long uval = strtoul(p, &val_end, 10);
            if (val_end != p && uval <= 0xFFFFFFFFUL) {
                uint8_t u8 = (uint8_t)(uval > 255UL ? 255UL : uval);
                switch (klen) {
                case 6:
                    if (memcmp(key, "Weight", 6) == 0) {
                        g_type_weights[type_id] = (uint32_t)uval;
                    }
                    break;
                case 8:
                    if (memcmp(key, "Capacity", 8) == 0) {
                        if (uval > 0) g_type_capacities[type_id] = u8;
                    } else if (memcmp(key, "FontSize", 8) == 0) {
                        g_type_font_sizes[type_id] = u8;
                    } else if (memcmp(key, "BowRange", 8) == 0) {
                        g_type_ranges[type_id] = u8;
                    } else if (memcmp(key, "AmmoType", 8) == 0) {
                        g_type_ammo_types[type_id] = u8;
                    }
                    break;
                case 9:
                    if (memcmp(key, "Waypoints", 9) == 0) {
                        if (uval > 0 && uval <= 0xFFFFUL) {
                            g_type_speeds[type_id] = (uint16_t)uval;
                        }
                    } else if (memcmp(key, "WandRange", 9) == 0) {
                        g_type_ranges[type_id] = u8;
                    }
                    break;
                case 10:
                    if (memcmp(key, "WeaponType", 10) == 0) {
                        g_type_weapon_types[type_id] = u8;
                    } else if (memcmp(key, "ArmorValue", 10) == 0) {
                        g_type_armors[type_id] = u8;
                    } else if (memcmp(key, "ThrowRange", 10) == 0) {
                        g_type_ranges[type_id] = u8;
                    }
                    break;
                case 11:
                    if (memcmp(key, "BowAmmoType", 11) == 0) {
                        g_type_ammo_types[type_id] = u8;
                    }
                    break;
                case 12:
                    if (memcmp(key, "BodyPosition", 12) == 0) {
                        g_type_body_positions[type_id] = u8;
                    }
                    break;
                case 14:
                    if (memcmp(key, "DisguiseTarget", 14) == 0 && uval <= 0xFFFFUL) {
                        g_type_disguise_targets[type_id] = (uint16_t)uval;
                    }
                    break;
                case 15:
                    if (memcmp(key, "AmmoAttackValue", 15) == 0) {
                        g_type_attacks[type_id] = u8;
                    }
                    break;
                case 16:
                    if (memcmp(key, "ThrowAttackValue", 16) == 0) {
                        g_type_attacks[type_id] = u8;
                    } else if (memcmp(key, "ThrowDefendValue", 16) == 0) {
                        g_type_defenses[type_id] = u8;
                    } else if (memcmp(key, "SourceLiquidType", 16) == 0) {
                        g_type_source_liquids[type_id] = u8;
                    }
                    break;
                case 17:
                    if (memcmp(key, "WeaponAttackValue", 17) == 0) {
                        g_type_attacks[type_id] = u8;
                    } else if (memcmp(key, "ShieldDefendValue", 17) == 0 ||
                               memcmp(key, "WeaponDefendValue", 17) == 0) {
                        g_type_defenses[type_id] = u8;
                    }
                    break;
                default:
                    break;
                }
            }
        }
        while (p < end && *p != ',') {
            ++p;
        }
    }
}

static uint32_t parse_object_flags_line(const char* line)
{
    const char* begin = strchr(line, '{');
    const char* end = begin ? strchr(begin + 1, '}') : 0;
    if (!begin || !end) {
        return 0;
    }
    uint32_t flags = 0;
    const char* p = begin + 1;
    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == ',')) {
            ++p;
        }
        const char* token = p;
        while (p < end && *p != ',' && *p != ' ' && *p != '\t') {
            ++p;
        }
        size_t len = (size_t)(p - token);
        switch (len) {
        case 3:
            if (memcmp(token, "Top", 3) == 0) {
                flags |= WORLD_MAP_ITEM_BEFORE_CREATURE;
            } else if (memcmp(token, "Bow", 3) == 0) {
                flags |= TYPE_BOW | TYPE_LOOT_BAG;
            }
            break;
        case 4:
            if (memcmp(token, "Bank", 4) == 0 || memcmp(token, "Clip", 4) == 0) {
                flags |= WORLD_MAP_ITEM_BEFORE_CREATURE;
            } else if (memcmp(token, "Take", 4) == 0) {
                flags |= TYPE_TAKE;
            } else if (memcmp(token, "Text", 4) == 0) {
                flags |= WORLD_MAP_ITEM_TEXT;
            } else if (memcmp(token, "Wand", 4) == 0) {
                flags |= TYPE_WAND | TYPE_LOOT_BAG;
            } else if (memcmp(token, "Ammo", 4) == 0) {
                flags |= TYPE_AMMO;
            }
            break;
        case 5:
            if (memcmp(token, "Light", 5) == 0) {
                flags |= TYPE_LIGHT;
            } else if (memcmp(token, "Throw", 5) == 0) {
                flags |= TYPE_THROW | TYPE_LOOT_BAG;
            } else if (memcmp(token, "Armor", 5) == 0) {
                flags |= TYPE_ARMOR;
            } else if (memcmp(token, "Write", 5) == 0) {
                flags |= TYPE_WRITE | WORLD_MAP_ITEM_TEXT;
            }
            break;
        case 6:
            if (memcmp(token, "Unpass", 6) == 0) {
                flags |= WORLD_MAP_ITEM_BLOCKS;
            } else if (memcmp(token, "Bottom", 6) == 0) {
                flags |= WORLD_MAP_ITEM_BEFORE_CREATURE;
            } else if (memcmp(token, "Corpse", 6) == 0) {
                flags |= TYPE_CORPSE;
            } else if (memcmp(token, "Expire", 6) == 0) {
                flags |= TYPE_EXPIRE | TYPE_LOOT_BAG;
            } else if (memcmp(token, "Weapon", 6) == 0) {
                flags |= TYPE_WEAPON | TYPE_LOOT_BAG;
            } else if (memcmp(token, "Shield", 6) == 0) {
                flags |= TYPE_SHIELD | TYPE_LOOT_BAG;
            } else if (memcmp(token, "Rotate", 6) == 0) {
                flags |= TYPE_ROTATE;
            }
            break;
        case 7:
            if (memcmp(token, "Clothes", 7) == 0) {
                flags |= TYPE_CLOTHES;
            } else if (memcmp(token, "WearOut", 7) == 0) {
                flags |= TYPE_LOOT_BAG;
            }
            break;
        case 8:
            if (memcmp(token, "UseEvent", 8) == 0) {
                flags |= WORLD_MAP_ITEM_USE;
            } else if (memcmp(token, "RopeSpot", 8) == 0) {
                flags |= WORLD_MAP_ITEM_ROPE_SPOT;
            }
            break;
        case 9:
            if (memcmp(token, "ChangeUse", 9) == 0) {
                flags |= WORLD_MAP_ITEM_CHANGE_USE;
            } else if (memcmp(token, "Container", 9) == 0) {
                flags |= TYPE_CONTAINER;
            } else if (memcmp(token, "WriteOnce", 9) == 0) {
                flags |= TYPE_WRITE | WORLD_MAP_ITEM_TEXT;
            }
            break;
        case 10:
            if (memcmp(token, "Cumulative", 10) == 0) {
                flags |= WORLD_MAP_ITEM_SUBTYPE | TYPE_CUMULATIVE;
            } else if (memcmp(token, "LiquidPool", 10) == 0) {
                flags |= WORLD_MAP_ITEM_SUBTYPE | WORLD_MAP_ITEM_FLUID;
            } else if (memcmp(token, "ExpireStop", 10) == 0) {
                flags |= TYPE_LOOT_BAG;
            }
            break;
        case 15:
            if (memcmp(token, "LiquidContainer", 15) == 0) {
                flags |= WORLD_MAP_ITEM_SUBTYPE | WORLD_MAP_ITEM_FLUID;
            }
            break;
        default:
            break;
        }
        while (p < end && *p != ',') {
            ++p;
        }
    }
    return flags;
}

static int load_object_types(void)
{
    FILE* file = fopen(g_objects_path, "rb");
    if (!file) {
        return 0;
    }
    setvbuf(file, (char*)g_comp_buf, _IOFBF, sizeof(g_comp_buf));

    memset(g_type_flags, 0, sizeof(g_type_flags));
    memset(g_type_speeds, 0, sizeof(g_type_speeds));
    memset(g_type_capacities, 0, sizeof(g_type_capacities));
    memset(g_type_font_sizes, 0, sizeof(g_type_font_sizes));
    memset(g_type_weights, 0, sizeof(g_type_weights));
    memset(g_type_body_positions, 0, sizeof(g_type_body_positions));
    memset(g_type_weapon_types, 0, sizeof(g_type_weapon_types));
    memset(g_type_attacks, 0, sizeof(g_type_attacks));
    memset(g_type_defenses, 0, sizeof(g_type_defenses));
    memset(g_type_armors, 0, sizeof(g_type_armors));
    memset(g_type_ranges, 0, sizeof(g_type_ranges));
    memset(g_type_ammo_types, 0, sizeof(g_type_ammo_types));
    memset(g_type_source_liquids, 0, sizeof(g_type_source_liquids));
    memset(g_type_disguise_targets, 0, sizeof(g_type_disguise_targets));
    for (int i = 0; i < WORLD_ITEM_TYPE_COUNT; ++i) {
        g_type_offsets[i] = -1;
    }
    char line[512];
    int type_id = -1;
    long running_offset = 0;
    while (fgets(line, sizeof(line), file)) {
        long line_offset = running_offset;
        running_offset += (long)strlen(line);
        if (line[0] == 'T' && strncmp(line, "TypeID", 6) == 0) {
            const char* eq = strchr(line + 6, '=');
            if (eq) {
                int parsed_id = (int)strtol(eq + 1, 0, 10);
                type_id = parsed_id;
                if (type_id >= 0 && type_id < WORLD_ITEM_TYPE_COUNT) {
                    g_type_offsets[type_id] = line_offset;
                }
            }
            continue;
        }
        if (type_id < 0 || type_id >= WORLD_ITEM_TYPE_COUNT) {
            continue;
        }
        if (line[0] == 'A' && strncmp(line, "Attributes", 10) == 0) {
            parse_object_attributes_line(type_id, line);
            continue;
        }
        if (line[0] == 'F' && strncmp(line, "Flags", 5) == 0) {
            g_type_flags[type_id] = parse_object_flags_line(line);
        }
    }
    const int read_failed = ferror(file);
    fclose(file);
    if (read_failed) {
        return 0;
    }
    g_metadata_loaded = 1;
    g_world_map_type_flags = g_type_flags;
    g_world_map_type_speeds = g_type_speeds;
    g_world_map_type_weights = g_type_weights;
    return 1;
}

uint16_t world_map_item_disguise_target(uint16_t item_id)
{
    if (!g_metadata_loaded || item_id >= WORLD_ITEM_TYPE_COUNT) {
        return item_id;
    }
    uint16_t target = g_type_disguise_targets[item_id];
    return target ? target : item_id;
}

static int compare_portal(const void* a, const void* b)
{
    const MoveUsePortal* pa = (const MoveUsePortal*)a;
    const MoveUsePortal* pb = (const MoveUsePortal*)b;
    if (pa->src_z != pb->src_z) return (int)pa->src_z - (int)pb->src_z;
    if (pa->src_x != pb->src_x) return (int)pa->src_x - (int)pb->src_x;
    return (int)pa->src_y - (int)pb->src_y;
}

static int compare_coord_rule(const void* a, const void* b)
{
    const MoveUseCoordRule* ra = (const MoveUseCoordRule*)a;
    const MoveUseCoordRule* rb = (const MoveUseCoordRule*)b;
    if (ra->z != rb->z) return (int)ra->z - (int)rb->z;
    if (ra->x != rb->x) return (int)ra->x - (int)rb->x;
    if (ra->y != rb->y) return (int)ra->y - (int)rb->y;
    if (ra->trigger != rb->trigger) return (int)ra->trigger - (int)rb->trigger;
    return (int)ra->seq - (int)rb->seq;
}

static int compare_pak_entry(const void* a, const void* b)
{
    const PakSectorEntry* ea = (const PakSectorEntry*)a;
    const PakSectorEntry* eb = (const PakSectorEntry*)b;
    if (ea->sz != eb->sz) return (int)ea->sz - (int)eb->sz;
    if (ea->sx != eb->sx) return (int)ea->sx - (int)eb->sx;
    return (int)ea->sy - (int)eb->sy;
}

/* Parse relative collision displacements (holes, trapdoors, stairs/ramps),
 * coordinate-specific collision portals (magic forcefields, citizenship
 * portals, dungeon entrances/exits), and all coordinate-bound Use, Collision,
 * Separation, and MultiUse rules from dat/moveuse.dat. */
static int load_collision_moves(void)
{
    FILE* file = fopen(g_moveuse_path, "rb");
    if (!file) {
        return 0;
    }
    setvbuf(file, (char*)g_comp_buf, _IOFBF, sizeof(g_comp_buf));

    memset(g_type_collision_moves, 0, sizeof(g_type_collision_moves));
    g_portal_count = 0;
    g_coord_rule_count = 0;
    g_coord_rule_pool_used = 0;
    long running_offset = 0;
    while (fgets(g_sector_line, sizeof(g_sector_line), file)) {
        long line_offset = running_offset;
        running_offset += (long)strlen(g_sector_line);
        const char* rule = g_sector_line;
        while (*rule == ' ' || *rule == '\t') {
            ++rule;
        }
        if (*rule == '#' || *rule == '\0' || *rule == '\r' || *rule == '\n') {
            continue;
        }

        uint8_t trigger = 0;
        if (strncmp(rule, "Use,", 4) == 0) {
            trigger = MOVEUSE_TRIGGER_USE;
        } else if (strncmp(rule, "Collision,", 10) == 0) {
            trigger = MOVEUSE_TRIGGER_COLLISION;
        } else if (strncmp(rule, "Separation,", 11) == 0) {
            trigger = MOVEUSE_TRIGGER_SEPARATION;
        } else if (strncmp(rule, "MultiUse,", 9) == 0) {
            trigger = MOVEUSE_TRIGGER_MULTIUSE;
        } else {
            continue;
        }

        const char* arrow = strstr(rule, "->");
        if (!arrow) {
            continue;
        }

        const char* type_text = strstr(rule, "IsType (Obj1,");
        unsigned long type_id = 0;
        if (type_text && type_text < arrow) {
            char* type_end = 0;
            type_id = strtoul(type_text + 13, &type_end, 10);
            if (type_end == type_text + 13 || type_id >= WORLD_ITEM_TYPE_COUNT) {
                type_id = 0;
            }
        }

        const char* pos_text = strstr(rule, "IsPosition (Obj1,[");
        if (!pos_text || pos_text > arrow) {
            pos_text = strstr(rule, "IsPosition (Obj2,[");
        }
        if (pos_text && pos_text < arrow) {
            unsigned sx = 0, sy = 0, sz = 0;
            if (sscanf(pos_text + 18, "%u,%u,%u]", &sx, &sy, &sz) == 3) {
                /* Index non-Depot coordinate rules for O(log N) lookup */
                if (!strstr(arrow, "LoadDepot(") && !strstr(arrow, "SaveDepot(") &&
                    g_coord_rule_count < MAX_MOVEUSE_COORD_RULES) {
                    MoveUseCoordRule* cr = &g_coord_rules[g_coord_rule_count];
                    cr->x = (uint16_t)sx;
                    cr->y = (uint16_t)sy;
                    cr->z = (uint8_t)sz;
                    cr->trigger = trigger;
                    cr->obj_type = (uint16_t)type_id;
                    cr->seq = g_coord_rule_count;
                    cr->pad = 0;
                    size_t rlen = strlen(rule);
                    if (rlen > 511) rlen = 511;
                    if (g_coord_rule_pool_used + rlen + 1 <= sizeof(g_coord_rule_pool)) {
                        cr->offset = 0x80000000u | g_coord_rule_pool_used;
                        memcpy(g_coord_rule_pool + g_coord_rule_pool_used, rule, rlen);
                        g_coord_rule_pool[g_coord_rule_pool_used + rlen] = '\0';
                        g_coord_rule_pool_used += (uint32_t)(rlen + 1);
                    } else {
                        cr->offset = (uint32_t)line_offset;
                    }
                    ++g_coord_rule_count;
                }

                if (trigger == MOVEUSE_TRIGGER_COLLISION && type_id > 0) {
                    unsigned dx = 0, dy = 0, dz = 0;
                    int got_dst = 0;
                    const char* mt = strstr(arrow, "MoveTop(Obj1,[");
                    if (mt && sscanf(mt + 14, "%u,%u,%u]", &dx, &dy, &dz) == 3) {
                        got_dst = 1;
                    } else {
                        const char* mtm = strstr(arrow, "MoveTopOnMap(");
                        if (mtm) {
                            const char* second_br = strchr(mtm + 13, '[');
                            if (second_br) second_br = strchr(second_br + 1, '[');
                            if (second_br && sscanf(second_br, "[%u,%u,%u]", &dx, &dy, &dz) == 3) {
                                got_dst = 1;
                            }
                        }
                    }
                    if (got_dst && g_portal_count < MAX_MOVEUSE_PORTALS) {
                        int dup = 0;
                        for (uint16_t i = 0; i < g_portal_count; ++i) {
                            if (g_portals[i].src_x == (uint16_t)sx &&
                                g_portals[i].src_y == (uint16_t)sy &&
                                g_portals[i].src_z == (uint8_t)sz) {
                                dup = 1;
                                break;
                            }
                        }
                        if (!dup) {
                            MoveUsePortal* p = &g_portals[g_portal_count++];
                            p->src_x = (uint16_t)sx;
                            p->src_y = (uint16_t)sy;
                            p->src_z = (uint8_t)sz;
                            p->set_start = strstr(arrow, "SetStart(Obj2,[") ? 1 : 0;
                            p->dst_x = (uint16_t)dx;
                            p->dst_y = (uint16_t)dy;
                            p->dst_z = (uint8_t)dz;
                            p->pad = 0;
                        }
                    }
                }
            }
            continue;
        }

        if (trigger != MOVEUSE_TRIGGER_COLLISION || type_id == 0) {
            continue;
        }

        const char* action = arrow + 2;
        while (*action == ' ' || *action == '\t') {
            ++action;
        }
        static const char prefix[] = "MoveTopRel(Obj1,[";
        if (strncmp(action, prefix, sizeof(prefix) - 1) != 0) {
            continue;
        }
        action += sizeof(prefix) - 1;

        int dx;
        int dy;
        int dz;
        if (sscanf(action, "%d,%d,%d]", &dx, &dy, &dz) != 3 ||
            dx < -1 || dx > 1 || dy < -1 || dy > 1 ||
            (dz != -1 && dz != 1)) {
            continue;
        }
        if (g_type_collision_moves[type_id] == 0) {
            g_type_collision_moves[type_id] = (uint8_t)(
                0x20u | (unsigned)(dx + 1) |
                ((unsigned)(dy + 1) << 2) | (dz > 0 ? 0x10u : 0u));
        }
    }
    const int read_failed = ferror(file);
    fclose(file);
    if (g_portal_count > 1) {
        qsort(g_portals, g_portal_count, sizeof(MoveUsePortal), compare_portal);
    }
    if (g_coord_rule_count > 1) {
        qsort(g_coord_rules, g_coord_rule_count, sizeof(MoveUseCoordRule), compare_coord_rule);
    }
    return !read_failed;
}

static uint16_t g_portal_z_mask;
static uint64_t g_portal_z_bloom[16][4];
static uint16_t g_portal_z_lo[16];
static uint16_t g_portal_z_hi[16];

static uint16_t g_coord_rule_z_mask;
static uint64_t g_coord_rule_z_bloom[16][8];
static uint16_t g_coord_rule_z_lo[16];
static uint16_t g_coord_rule_z_hi[16];

static inline uint32_t coord_spatial_hash(uint16_t x, uint16_t y)
{
    uint32_t h = ((uint32_t)x * 2654435761u) ^ ((uint32_t)y * 2246822519u);
    return h ^ (h >> 16);
}

static void rebuild_portal_and_coord_rule_index(void)
{
    g_portal_z_mask = 0;
    memset(g_portal_z_bloom, 0, sizeof(g_portal_z_bloom));
    memset(g_portal_z_lo, 0, sizeof(g_portal_z_lo));
    memset(g_portal_z_hi, 0, sizeof(g_portal_z_hi));
    for (uint16_t i = 0; i < g_portal_count; ++i) {
        const MoveUsePortal* p = &g_portals[i];
        uint8_t uz = p->src_z;
        if (uz >= 16u) continue;
        if (!(g_portal_z_mask & (uint16_t)(1u << uz))) {
            g_portal_z_mask |= (uint16_t)(1u << uz);
            g_portal_z_lo[uz] = i;
        }
        g_portal_z_hi[uz] = (uint16_t)(i + 1u);
        uint32_t h = coord_spatial_hash(p->src_x, p->src_y);
        uint32_t b1 = h & 255u;
        uint32_t b2 = (h >> 8) & 255u;
        g_portal_z_bloom[uz][b1 >> 6] |= ((uint64_t)1u << (b1 & 63u));
        g_portal_z_bloom[uz][b2 >> 6] |= ((uint64_t)1u << (b2 & 63u));
    }

    g_coord_rule_z_mask = 0;
    memset(g_coord_rule_z_bloom, 0, sizeof(g_coord_rule_z_bloom));
    memset(g_coord_rule_z_lo, 0, sizeof(g_coord_rule_z_lo));
    memset(g_coord_rule_z_hi, 0, sizeof(g_coord_rule_z_hi));
    for (uint16_t i = 0; i < g_coord_rule_count; ++i) {
        const MoveUseCoordRule* r = &g_coord_rules[i];
        uint8_t uz = r->z;
        if (uz >= 16u) continue;
        if (!(g_coord_rule_z_mask & (uint16_t)(1u << uz))) {
            g_coord_rule_z_mask |= (uint16_t)(1u << uz);
            g_coord_rule_z_lo[uz] = i;
        }
        g_coord_rule_z_hi[uz] = (uint16_t)(i + 1u);
        uint32_t h = coord_spatial_hash(r->x, r->y);
        uint32_t b1 = h & 511u;
        uint32_t b2 = (h >> 9) & 511u;
        g_coord_rule_z_bloom[uz][b1 >> 6] |= ((uint64_t)1u << (b1 & 63u));
        g_coord_rule_z_bloom[uz][b2 >> 6] |= ((uint64_t)1u << (b2 & 63u));
    }
}

static void rebuild_item_fast_tables(void)
{
    for (int i = 0; i < WORLD_ITEM_TYPE_COUNT; ++i) {
        if (g_type_offsets[i] >= 0) {
            g_type_flags[i] |= TYPE_EXISTS;
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
            PcEquipInfoEntry* e = &s_pc_equip_info[i];
            e->weight = g_type_weights[i];
            e->flags = (uint16_t)((g_type_flags[i] >> 14) & 0x1FFu);
            e->body_position = g_type_body_positions[i];
            e->weapon_type = g_type_weapon_types[i];
            e->attack = g_type_attacks[i];
            e->defense = g_type_defenses[i];
            e->armor = g_type_armors[i];
            e->range = g_type_ranges[i];
            e->ammo_type = g_type_ammo_types[i];
            e->exists = 1u;
            e->pad0 = 0u;
            e->pad1 = 0u;
#endif
        } else {
            g_type_flags[i] &= ~TYPE_EXISTS;
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
            memset(&s_pc_equip_info[i], 0, sizeof(s_pc_equip_info[i]));
#endif
        }
    }
}

static const PakSectorEntry* find_pak_entry(int sx, int sy, int sz);

int world_map_init(const char* root, int start_x, int start_y, int start_z)
{
#if defined(ESP_PLATFORM)
    if (!g_map_data) {
        g_map_data = (WorldMapData*)heap_caps_calloc(1, sizeof(WorldMapData), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!g_map_data) {
            g_map_data = (WorldMapData*)calloc(1, sizeof(WorldMapData));
        }
    }
    if (!g_map_data) {
        return 0;
    }
#endif
    if (g_pak_file) {
        fclose(g_pak_file);
        g_pak_file = 0;
    }
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
    pc_sec_cache_close();
#endif
    g_enabled = 0;
    g_metadata_loaded = 0;
    g_world_map_type_flags = 0;
    g_world_map_type_speeds = 0;
    g_world_map_type_weights = 0;
    for (int i = 0; i < g_sector_used_count; ++i) {
        g_caches[i].valid = 0;
        g_caches[i].dirty = 0;
    }
    g_sector_used_count = 0;
    memset(&g_map_data->empty_sector, 0, sizeof(g_map_data->empty_sector));
    memset(g_map_data->sector_ages, 0, sizeof(g_map_data->sector_ages));
#if !defined(ESP_PLATFORM)
    memset(g_map_data->sector_grid, 0xFF, sizeof(g_map_data->sector_grid));
#endif
    memset(g_map_data->sector_hash, 0xFF, sizeof(g_map_data->sector_hash));
    memset(g_map_data->sector_missing_bits, 0, sizeof(g_map_data->sector_missing_bits));
    memset(g_map_data->sector_no_delta_bits, 0, sizeof(g_map_data->sector_no_delta_bits));
    g_cache_age = 0;
    g_last_sector = 0;
    memset(g_object_action_cache, 0, sizeof(g_object_action_cache));
    g_object_action_cache_age = 0;
#if !defined(ESP_PLATFORM)
    memset(g_object_action_idx, 0xFF, sizeof(g_object_action_idx));
    g_object_action_used = 0;
#endif
    memset(g_object_name_cache, 0, sizeof(g_object_name_cache));
    memset(g_door_info_cache, 0, sizeof(g_door_info_cache));
    g_door_info_cache_next = 0;
    g_enabled = 0;
    g_snapshot_enabled = 0;
    g_snapshot_full = 0;
    g_origmap_enabled = 0;
    g_pak_entry_count = 0;
    memset(g_pak_path, 0, sizeof(g_pak_path));
    memset(g_delta_path, 0, sizeof(g_delta_path));
    if (!root || !root[0] ||
        !path_join(g_sector_path, sizeof(g_sector_path), root, "origmap") ||
        !path_join(g_objects_path, sizeof(g_objects_path), root, "dat/objects.srv") ||
        !path_join(g_moveuse_path, sizeof(g_moveuse_path), root,
                   "dat/moveuse.dat")) {
        return 0;
    }
    snprintf(g_map_root_path, sizeof(g_map_root_path), "%s", root);

#if defined(ESP_PLATFORM)
    int meta_cached = 0;
    char meta_cache_path[WORLD_PATH_CAPACITY];
    meta_cache_path[0] = '\0';
    const size_t item_meta_bytes =
        (size_t)((const char*)&g_map_data->caches[0] - (const char*)&g_map_data->type_flags[0]);
    if (path_join(meta_cache_path, sizeof(meta_cache_path), root, "map_meta.bin")) {
        FILE* mf = fopen(meta_cache_path, "rb");
        if (mf) {
            char magic[8];
            uint32_t meta_sz = 0, pool_used = 0;
            uint16_t p_cnt = 0, cr_cnt = 0;
            if (fread(magic, 1, 8, mf) == 8 && memcmp(magic, "MAPMET01", 8) == 0 &&
                fread(&meta_sz, sizeof(uint32_t), 1, mf) == 1 && meta_sz == (uint32_t)item_meta_bytes &&
                fread(&p_cnt, sizeof(uint16_t), 1, mf) == 1 && p_cnt <= MAX_MOVEUSE_PORTALS &&
                fread(&cr_cnt, sizeof(uint16_t), 1, mf) == 1 && cr_cnt <= MAX_MOVEUSE_COORD_RULES &&
                fread(&pool_used, sizeof(uint32_t), 1, mf) == 1 && pool_used <= sizeof(g_coord_rule_pool) &&
                fread(&g_map_data->type_flags[0], 1, item_meta_bytes, mf) == item_meta_bytes &&
                fread(g_portals, sizeof(MoveUsePortal), p_cnt, mf) == p_cnt &&
                fread(g_coord_rules, sizeof(MoveUseCoordRule), cr_cnt, mf) == cr_cnt &&
                fread(g_coord_rule_pool, 1, pool_used, mf) == pool_used) {
                g_portal_count = p_cnt;
                g_coord_rule_count = cr_cnt;
                g_coord_rule_pool_used = pool_used;
                g_metadata_loaded = 1;
                g_world_map_type_flags = g_type_flags;
                g_world_map_type_speeds = g_type_speeds;
                g_world_map_type_weights = g_type_weights;
                meta_cached = 1;
            }
            fclose(mf);
        }
    }
    if (!meta_cached) {
        if (!load_object_types() || !load_collision_moves()) {
            return 0;
        }
        if (meta_cache_path[0]) {
            FILE* mf = fopen(meta_cache_path, "wb");
            if (mf) {
                uint32_t meta_sz = (uint32_t)item_meta_bytes;
                uint16_t p_cnt = g_portal_count;
                uint16_t cr_cnt = g_coord_rule_count;
                uint32_t pool_used = g_coord_rule_pool_used;
                fwrite("MAPMET01", 1, 8, mf);
                fwrite(&meta_sz, sizeof(uint32_t), 1, mf);
                fwrite(&p_cnt, sizeof(uint16_t), 1, mf);
                fwrite(&cr_cnt, sizeof(uint16_t), 1, mf);
                fwrite(&pool_used, sizeof(uint32_t), 1, mf);
                fwrite(&g_map_data->type_flags[0], 1, item_meta_bytes, mf);
                fwrite(g_portals, sizeof(MoveUsePortal), p_cnt, mf);
                fwrite(g_coord_rules, sizeof(MoveUseCoordRule), cr_cnt, mf);
                fwrite(g_coord_rule_pool, 1, pool_used, mf);
                fclose(mf);
            }
        }
    }
#else
    int pc_meta_cached = 0;
    char pc_meta_path[WORLD_PATH_CAPACITY];
    pc_meta_path[0] = '\0';
    const size_t pc_meta_bytes =
        (size_t)((const char*)&g_map_data->caches[0] - (const char*)&g_map_data->type_flags[0]);
    uint64_t pc_meta_fp = world_map_meta_fingerprint(g_objects_path, g_moveuse_path);
    if (pc_meta_fp != 0u &&
        path_join(pc_meta_path, sizeof(pc_meta_path), root, "map_meta_pc.bin")) {
        FILE* mf = fopen(pc_meta_path, "rb");
        if (mf) {
            char magic[8];
            uint64_t cached_fp = 0u;
            uint32_t meta_sz = 0u, pool_used = 0u;
            uint16_t p_cnt = 0u, cr_cnt = 0u;
            if (fread(magic, 1, 8, mf) == 8 && memcmp(magic, "MAPMET02", 8) == 0 &&
                fread(&cached_fp, sizeof(uint64_t), 1, mf) == 1 && cached_fp == pc_meta_fp &&
                fread(&meta_sz, sizeof(uint32_t), 1, mf) == 1 && meta_sz == (uint32_t)pc_meta_bytes &&
                fread(&p_cnt, sizeof(uint16_t), 1, mf) == 1 && p_cnt <= MAX_MOVEUSE_PORTALS &&
                fread(&cr_cnt, sizeof(uint16_t), 1, mf) == 1 && cr_cnt <= MAX_MOVEUSE_COORD_RULES &&
                fread(&pool_used, sizeof(uint32_t), 1, mf) == 1 && pool_used <= sizeof(g_coord_rule_pool) &&
                fread(&g_map_data->type_flags[0], 1, pc_meta_bytes, mf) == pc_meta_bytes &&
                fread(g_portals, sizeof(MoveUsePortal), p_cnt, mf) == p_cnt &&
                fread(g_coord_rules, sizeof(MoveUseCoordRule), cr_cnt, mf) == cr_cnt &&
                fread(g_coord_rule_pool, 1, pool_used, mf) == pool_used) {
                g_portal_count = p_cnt;
                g_coord_rule_count = cr_cnt;
                g_coord_rule_pool_used = pool_used;
                g_metadata_loaded = 1;
                g_world_map_type_flags = g_type_flags;
                g_world_map_type_speeds = g_type_speeds;
                g_world_map_type_weights = g_type_weights;
                pc_meta_cached = 1;
            }
            fclose(mf);
        }
    }
    if (!pc_meta_cached) {
        if (!load_object_types() || !load_collision_moves()) {
            return 0;
        }
        if (pc_meta_fp != 0u && pc_meta_path[0]) {
            char tmp_path[WORLD_PATH_CAPACITY + 8];
            snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", pc_meta_path);
            FILE* mf = fopen(tmp_path, "wb");
            if (mf) {
                uint32_t meta_sz = (uint32_t)pc_meta_bytes;
                uint16_t p_cnt = g_portal_count;
                uint16_t cr_cnt = g_coord_rule_count;
                uint32_t pool_used = g_coord_rule_pool_used;
                int ok = (fwrite("MAPMET02", 1, 8, mf) == 8 &&
                          fwrite(&pc_meta_fp, sizeof(uint64_t), 1, mf) == 1 &&
                          fwrite(&meta_sz, sizeof(uint32_t), 1, mf) == 1 &&
                          fwrite(&p_cnt, sizeof(uint16_t), 1, mf) == 1 &&
                          fwrite(&cr_cnt, sizeof(uint16_t), 1, mf) == 1 &&
                          fwrite(&pool_used, sizeof(uint32_t), 1, mf) == 1 &&
                          fwrite(&g_map_data->type_flags[0], 1, pc_meta_bytes, mf) == pc_meta_bytes &&
                          fwrite(g_portals, sizeof(MoveUsePortal), p_cnt, mf) == p_cnt &&
                          fwrite(g_coord_rules, sizeof(MoveUseCoordRule), cr_cnt, mf) == cr_cnt &&
                          fwrite(g_coord_rule_pool, 1, pool_used, mf) == pool_used);
                if (fclose(mf) == 0 && ok) {
                    remove(pc_meta_path);
                    rename(tmp_path, pc_meta_path);
                } else {
                    remove(tmp_path);
                }
            }
        }
    }
#endif
    rebuild_item_fast_tables();
    rebuild_portal_and_coord_rule_index();

    if (path_join(g_snapshot_path, sizeof(g_snapshot_path), root, "map")) {
        char probe_snap[WORLD_PATH_CAPACITY];
        int n_snap = snprintf(probe_snap, sizeof(probe_snap), "%s/%04d-%04d-%02d.sec",
                              g_snapshot_path, start_x / SECTOR_SIZE,
                              start_y / SECTOR_SIZE, start_z);
        if (n_snap > 0 && n_snap < (int)sizeof(probe_snap)) {
            FILE* f_snap = fopen(probe_snap, "rb");
            if (f_snap) {
                fclose(f_snap);
                g_snapshot_enabled = 1;
                int n_main = snprintf(probe_snap, sizeof(probe_snap), "%s/1011-1007-07.sec",
                                      g_snapshot_path);
                if (n_main > 0 && n_main < (int)sizeof(probe_snap)) {
                    FILE* f_main = fopen(probe_snap, "rb");
                    if (f_main) {
                        fclose(f_main);
                        g_snapshot_full = 1;
                    }
                }
            }
        }
    }

    /* Probe world.pak single big archive */
    if (path_join(g_pak_path, sizeof(g_pak_path), root, "world.pak")) {
        FILE* pf = fopen(g_pak_path, "rb");
        if (pf) {
            char magic[8];
            uint32_t count = 0, index_offset = 0;
            if (fread(magic, 1, 8, pf) == 8 && memcmp(magic, PAK_MAGIC, 8) == 0 &&
                fread(&count, 4, 1, pf) == 1 &&
                fread(&index_offset, 4, 1, pf) == 1) {
                size_t index_bytes = (size_t)count * 18u;
                if (fseek(pf, (long)index_offset, SEEK_SET) == 0 &&
                    count > 0 && count <= PAK_MAX_ENTRIES &&
                    index_bytes <= sizeof(g_uncomp_buf) &&
                    fread(g_uncomp_buf, 1, index_bytes, pf) == index_bytes) {
                    for (uint32_t i = 0; i < count; ++i) {
                        const uint8_t* entry_buf =
                            (const uint8_t*)g_uncomp_buf + (size_t)i * 18u;
                        PakSectorEntry* e = &g_pak_entries[i];
                        e->sx = (uint16_t)(entry_buf[0] | (entry_buf[1] << 8));
                        e->sy = (uint16_t)(entry_buf[2] | (entry_buf[3] << 8));
                        e->sz = entry_buf[4];
                        e->flags = entry_buf[5];
                        e->offset = (uint32_t)(entry_buf[6] | (entry_buf[7] << 8) |
                                               (entry_buf[8] << 16) | (entry_buf[9] << 24));
                        e->comp_size = (uint32_t)(entry_buf[10] | (entry_buf[11] << 8) |
                                                  (entry_buf[12] << 16) | (entry_buf[13] << 24));
                        e->uncomp_size = (uint32_t)(entry_buf[14] | (entry_buf[15] << 8) |
                                                    (entry_buf[16] << 16) | (entry_buf[17] << 24));
                    }
                    g_pak_entry_count = count;
                    if (g_pak_entry_count > 1) {
                        qsort(g_pak_entries, g_pak_entry_count,
                              sizeof(PakSectorEntry), compare_pak_entry);
                    }
                }
            }
            if (g_pak_entry_count > 0) {
                g_pak_file = pf;
            } else {
                fclose(pf);
            }
        }
    }

    int probe_ok = 0;
    if (g_pak_entry_count > 0) {
        if (find_pak_entry(start_x / SECTOR_SIZE, start_y / SECTOR_SIZE, start_z) != 0) {
            probe_ok = 1;
        }
    }

    if (!g_pak_entry_count) {
        char probe[WORLD_PATH_CAPACITY];
        int n = snprintf(probe, sizeof(probe), "%s/%04d-%04d-%02d.sec",
                         g_sector_path, start_x / SECTOR_SIZE,
                         start_y / SECTOR_SIZE, start_z);
        FILE* file = 0;
        if (n > 0 && n < (int)sizeof(probe)) {
            file = fopen(probe, "rb");
        }
        if (file) {
            fclose(file);
            g_origmap_enabled = 1;
            probe_ok = 1;
        }
    }
    if (g_snapshot_enabled) {
        probe_ok = 1;
    }

    if (!probe_ok) {
        return 0;
    }
#ifdef _WIN32
    if (!g_pak_entry_count && (g_origmap_enabled || g_snapshot_enabled)) {
        int dir_cached = 0;
        char dir_cache_path[WORLD_PATH_CAPACITY];
        dir_cache_path[0] = '\0';
        uint64_t dir_fp = 0u;
        {
            const uint64_t prime = (static_cast<uint64_t>(0x00000100u) << 32) | 0x000001B3u;
            uint64_t h = (static_cast<uint64_t>(0xCBF29CE4u) << 32) | 0x84222325u;
            h = (h ^ (uint64_t)(g_snapshot_enabled ? 1u : 0u)) * prime;
            h = (h ^ (uint64_t)(g_snapshot_full ? 2u : 0u)) * prime;
            h = (h ^ (uint64_t)(g_origmap_enabled ? 4u : 0u)) * prime;
            int got_attr = 1;
            WIN32_FILE_ATTRIBUTE_DATA da;
            if (g_snapshot_enabled) {
                if (GetFileAttributesExA(g_snapshot_path, GetFileExInfoStandard, &da)) {
                    h = (h ^ (uint64_t)da.ftLastWriteTime.dwLowDateTime) * prime;
                    h = (h ^ (uint64_t)da.ftLastWriteTime.dwHighDateTime) * prime;
                } else {
                    got_attr = 0;
                }
            }
            if (got_attr && g_origmap_enabled && !g_snapshot_full) {
                if (GetFileAttributesExA(g_sector_path, GetFileExInfoStandard, &da)) {
                    h = (h ^ (uint64_t)da.ftLastWriteTime.dwLowDateTime) * prime;
                    h = (h ^ (uint64_t)da.ftLastWriteTime.dwHighDateTime) * prime;
                } else {
                    got_attr = 0;
                }
            }
            if (got_attr) {
                dir_fp = h ? h : 1u;
            }
        }
        if (dir_fp != 0u &&
            path_join(dir_cache_path, sizeof(dir_cache_path), root, "sec_dir_pc.bin")) {
            FILE* df = fopen(dir_cache_path, "rb");
            if (df) {
                char dmagic[8];
                uint64_t cached_dfp = 0u;
                if (fread(dmagic, 1, 8, df) == 8 && memcmp(dmagic, "SECDIR01", 8) == 0 &&
                    fread(&cached_dfp, sizeof(uint64_t), 1, df) == 1 && cached_dfp == dir_fp &&
                    fread(g_map_data->sector_missing_bits, sizeof(uint64_t), 1024, df) == 1024) {
                    dir_cached = 1;
                }
                fclose(df);
            }
        }
        if (!dir_cached) {
            memset(g_map_data->sector_missing_bits, 0xFF,
                   sizeof(g_map_data->sector_missing_bits));
            if (g_snapshot_enabled) {
                mark_present_sec_dir(g_snapshot_path);
            }
            if (g_origmap_enabled && !g_snapshot_full) {
                mark_present_sec_dir(g_sector_path);
            }
            if (dir_fp != 0u && dir_cache_path[0]) {
                char dtmp[WORLD_PATH_CAPACITY + 8];
                snprintf(dtmp, sizeof(dtmp), "%s.tmp", dir_cache_path);
                FILE* df = fopen(dtmp, "wb");
                if (df) {
                    int ok = (fwrite("SECDIR01", 1, 8, df) == 8 &&
                              fwrite(&dir_fp, sizeof(uint64_t), 1, df) == 1 &&
                              fwrite(g_map_data->sector_missing_bits, sizeof(uint64_t), 1024, df) == 1024);
                    if (fclose(df) == 0 && ok) {
                        MoveFileExA(dtmp, dir_cache_path, MOVEFILE_REPLACE_EXISTING);
                    } else {
                        remove(dtmp);
                    }
                }
            }
        }
    }
#endif
    refresh_delta_dir_presence();
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
    pc_sec_cache_open(root, pc_meta_fp);
#endif
    g_enabled = 1;
    ++g_sector_mutation_epoch;
    return 1;
}

const char* world_map_root_path(void)
{
    return (g_enabled && g_map_root_path[0]) ? g_map_root_path : 0;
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

static int object_string_attribute(const char* begin, const char* end,
                                   const char* name, char* out, int outcap)
{
    size_t name_len = strlen(name);
    int depth = 1;
    int quoted = 0;
    int escaped = 0;
    if (!out || outcap <= 0) {
        return 0;
    }
    out[0] = 0;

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
        } else if (depth == 1 && p + name_len + 2 <= end &&
                   strncmp(p, name, name_len) == 0 && p[name_len] == '=' &&
                   p[name_len + 1] == '"') {
            const char* source = p + name_len + 2;
            int written = 0;
            while (source < end && *source != '"') {
                char value = *source++;
                if (value == '\\' && source < end) {
                    char escape = *source++;
                    if (escape == 'n') {
                        value = '\n';
                    } else if (escape == 'r') {
                        value = '\r';
                    } else if (escape == 't') {
                        value = '\t';
                    } else {
                        value = escape;
                    }
                }
                if (written + 1 < outcap) {
                    out[written++] = value;
                }
            }
            out[written] = 0;
            return 1;
        }
    }
    return 0;
}

static void add_sector_item(SectorCache* cache, SectorTileIndex* tile, int id,
                            const char* attributes, const char* end)
{
    if (id < 100 || id >= WORLD_ITEM_TYPE_COUNT ||
        tile->count >= WORLD_MAP_TILE_ITEMS ||
        cache->item_count >= SECTOR_ITEM_CAPACITY) {
        return;
    }

    uint16_t flags = g_type_flags[id];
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
                           WORLD_MAP_ITEM_BEFORE_CREATURE |
                           WORLD_MAP_ITEM_FLUID | WORLD_MAP_ITEM_USE |
                           WORLD_MAP_ITEM_ROPE_SPOT | WORLD_MAP_ITEM_TEXT |
                           WORLD_MAP_ITEM_CHANGE_USE));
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

static const PakSectorEntry* find_pak_entry(int sx, int sy, int sz)
{
    if (!g_map_data || !g_pak_entry_count || sx < 0 || sy < 0 || sz < 0 || sz > 15) return 0;
    uint16_t usx = (uint16_t)sx;
    uint16_t usy = (uint16_t)sy;
    uint8_t usz = (uint8_t)sz;
    int lo = 0;
    int hi = (int)g_pak_entry_count;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        const PakSectorEntry* e = &g_pak_entries[mid];
        if (e->sz < usz || (e->sz == usz && (e->sx < usx || (e->sx == usx && e->sy < usy)))) {
            lo = mid + 1;
        } else if (e->sz > usz || (e->sz == usz && (e->sx > usx || (e->sx == usx && e->sy > usy)))) {
            hi = mid;
        } else {
            return e;
        }
    }
    return 0;
}

static int load_pak_sector_content(const PakSectorEntry* entry, char* out_buf, size_t out_cap, size_t* out_len)
{
    if (!entry || !g_pak_path[0]) return 0;
    if (entry->comp_size > sizeof(g_comp_buf) || entry->uncomp_size > out_cap) {
        return 0;
    }
    FILE* f = g_pak_file ? g_pak_file : fopen(g_pak_path, "rb");
    if (!f) return 0;
    if (fseek(f, (long)entry->offset, SEEK_SET) != 0) {
        if (f != g_pak_file) fclose(f);
        return 0;
    }
    if (fread(g_comp_buf, 1, entry->comp_size, f) != entry->comp_size) {
        if (f != g_pak_file) fclose(f);
        return 0;
    }
    if (f != g_pak_file) fclose(f);

    tinfl_init(&g_map_data->decomp);
    size_t src_len = entry->comp_size;
    size_t dst_len = out_cap;
    tinfl_status status = tinfl_decompress(
        &g_map_data->decomp,
        (const mz_uint8*)g_comp_buf, &src_len,
        (mz_uint8*)out_buf, (mz_uint8*)out_buf, &dst_len,
        TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (status != TINFL_STATUS_DONE || dst_len != entry->uncomp_size) {
        return 0;
    }
    if (out_len) *out_len = dst_len;
    return 1;
}

static inline uint32_t sector_hash_bucket(int sx, int sy, int sz)
{
    uint32_t h = ((uint32_t)sx * 73856093u) ^
                 ((uint32_t)sy * 19349663u) ^
                 ((uint32_t)sz * 83492791u);
    return h & (SECTOR_HASH_SIZE - 1);
}

static inline int sector_bitmap_index(int sx, int sy, int sz,
                                      uint32_t* word_idx, uint64_t* bit_mask)
{
    int rx = sx - 992;
    int ry = sy - 976;
    if (rx < 0 || rx >= 64 || ry < 0 || ry >= 64 || sz < 0 || sz >= 16) {
        return 0;
    }
    uint32_t bit = (uint32_t)((sz << 12) | (rx << 6) | ry);
    *word_idx = bit >> 6;
    *bit_mask = static_cast<uint64_t>(1) << (bit & 63u);
    return 1;
}

static int parse_tile_coord_prefix(const char* line_start, const char* line_end,
                                   int* out_lx, int* out_ly,
                                   const char** out_after_colon)
{
    const char* lp = line_start;
    while (lp < line_end && (*lp == ' ' || *lp == '\t')) ++lp;
    if (lp >= line_end || *lp < '0' || *lp > '9') {
        return 0;
    }
    int local_x = 0;
    while (lp < line_end && *lp >= '0' && *lp <= '9') {
        local_x = local_x * 10 + (*lp - '0');
        ++lp;
    }
    if (lp >= line_end || *lp != '-') {
        return 0;
    }
    ++lp;
    if (lp >= line_end || *lp < '0' || *lp > '9') {
        return 0;
    }
    int local_y = 0;
    while (lp < line_end && *lp >= '0' && *lp <= '9') {
        local_y = local_y * 10 + (*lp - '0');
        ++lp;
    }
    if (lp >= line_end || *lp != ':' ||
        local_x < 0 || local_x >= SECTOR_SIZE ||
        local_y < 0 || local_y >= SECTOR_SIZE) {
        return 0;
    }
    ++lp;
    if (out_lx) *out_lx = local_x;
    if (out_ly) *out_ly = local_y;
    if (out_after_colon) *out_after_colon = lp;
    return 1;
}

static void parse_sector_buffer(SectorCache* cache, const char* buffer, size_t len)
{
    const char* p = buffer;
    const char* end = buffer + len;
    while (p < end) {
        const char* line_start = p;
        while (p < end && *p != '\n' && *p != '\r') {
            ++p;
        }
        const char* line_end = p;
        if (p < end && *p == '\r') ++p;
        if (p < end && *p == '\n') ++p;

        int local_x = 0, local_y = 0;
        const char* lp = 0;
        if (!parse_tile_coord_prefix(line_start, line_end, &local_x, &local_y, &lp)) {
            continue;
        }

        const char* content = 0;
        while (lp + 9 <= line_end) {
            if (lp[0] == 'C' && memcmp(lp, "Content={", 9) == 0) {
                content = lp + 9;
                break;
            }
            ++lp;
        }
        if (!content) {
            continue;
        }
        SectorTileIndex* tile = &cache->tiles[local_x * SECTOR_SIZE + local_y];
        tile->first = cache->item_count;
        parse_content(cache, tile, content);
    }
}

static void apply_sector_delta(SectorCache* cache, int sector_x, int sector_y, int sector_z)
{
    if (!g_delta_dir_has_files) {
        return;
    }
    const char* primary_dir = g_delta_path[0] ? g_delta_path : g_snapshot_path;
    if (!primary_dir[0]) {
        return;
    }
    uint32_t d_word = 0;
    uint64_t d_bit = 0;
    int in_bmap = sector_bitmap_index(sector_x, sector_y, sector_z, &d_word, &d_bit);
    if (in_bmap && (g_map_data->sector_no_delta_bits[d_word] & d_bit)) {
        return;
    }

    char delta_file[WORLD_PATH_CAPACITY];
    int n = snprintf(delta_file, sizeof(delta_file), "%s/%04d-%04d-%02d.delta",
                     primary_dir, sector_x, sector_y, sector_z);
    if (n <= 0 || n >= (int)sizeof(delta_file)) return;

    FILE* df = fopen(delta_file, "rb");
    if (!df && g_delta_path[0] && g_snapshot_path[0] &&
        strcmp(g_delta_path, g_snapshot_path) != 0) {
        n = snprintf(delta_file, sizeof(delta_file), "%s/%04d-%04d-%02d.delta",
                     g_snapshot_path, sector_x, sector_y, sector_z);
        if (n > 0 && n < (int)sizeof(delta_file)) {
            df = fopen(delta_file, "rb");
        }
    }
    if (!df) {
        if (in_bmap) {
            g_map_data->sector_no_delta_bits[d_word] |= d_bit;
        }
        return;
    }

    char magic[4];
    uint8_t version = 0;
    uint8_t count_bytes[2];
    if (fread(magic, 1, 4, df) == 4 && memcmp(magic, DELTA_MAGIC, 4) == 0 &&
        fread(&version, 1, 1, df) == 1 && version == 1 &&
        fread(count_bytes, 1, 2, df) == 2) {
        uint16_t mod_count = (uint16_t)(count_bytes[0] | (count_bytes[1] << 8));
        for (uint16_t m = 0; m < mod_count; ++m) {
            uint8_t lx = 0, ly = 0, item_cnt = 0;
            if (fread(&lx, 1, 1, df) != 1 ||
                fread(&ly, 1, 1, df) != 1 ||
                fread(&item_cnt, 1, 1, df) != 1) {
                break;
            }
            if (lx >= SECTOR_SIZE || ly >= SECTOR_SIZE) continue;
            SectorTileIndex* tile = &cache->tiles[lx * SECTOR_SIZE + ly];
            tile->first = cache->item_count;
            tile->count = 0;
            for (uint8_t it = 0; it < item_cnt; ++it) {
                uint8_t id_bytes[2];
                uint8_t subtype = 0, flags = 0;
                if (fread(id_bytes, 1, 2, df) != 2 ||
                    fread(&subtype, 1, 1, df) != 1 ||
                    fread(&flags, 1, 1, df) != 1) {
                    break;
                }
                uint16_t item_id = (uint16_t)(id_bytes[0] | (id_bytes[1] << 8));
                if (cache->item_count < SECTOR_ITEM_CAPACITY && tile->count < WORLD_MAP_TILE_ITEMS) {
                    cache->item_ids[cache->item_count] = item_id;
                    cache->item_subtypes[cache->item_count] = subtype;
                    cache->item_flags[cache->item_count] = flags;
                    ++cache->item_count;
                    ++tile->count;
                }
            }
        }
    }
    fclose(df);
}

static int save_sector_delta_internal(SectorCache* cache)
{
    if (!cache || !cache->valid || !cache->exists || !cache->dirty) {
        return 0;
    }
    const char* target_dir = g_delta_path[0] ? g_delta_path : g_snapshot_path;
    if (!target_dir[0]) return 0;
    char delta_file[WORLD_PATH_CAPACITY];
    int n = snprintf(delta_file, sizeof(delta_file), "%s/%04d-%04d-%02d.delta",
                     target_dir, cache->sector_x, cache->sector_y, cache->sector_z);
    if (n <= 0 || n >= (int)sizeof(delta_file)) return 0;

    uint16_t dirty_count = 0;
    for (int x = 0; x < SECTOR_SIZE; ++x) {
        uint32_t mask = cache->dirty_tiles[x];
        for (int y = 0; y < SECTOR_SIZE; ++y) {
            if (mask & (1u << y)) {
                ++dirty_count;
            }
        }
    }

    if (dirty_count == 0) {
        cache->dirty = 0;
        return 1;
    }

    FILE* df = fopen(delta_file, "wb");
    if (!df) return 0;
    g_delta_dir_has_files = 1;

    uint32_t d_word = 0;
    uint64_t d_bit = 0;
    if (sector_bitmap_index(cache->sector_x, cache->sector_y, cache->sector_z, &d_word, &d_bit)) {
        g_map_data->sector_no_delta_bits[d_word] &= ~d_bit;
    }

    uint8_t hdr[7];
    memcpy(hdr, DELTA_MAGIC, 4);
    hdr[4] = 1; /* version */
    hdr[5] = (uint8_t)(dirty_count & 0xFF);
    hdr[6] = (uint8_t)((dirty_count >> 8) & 0xFF);
    if (fwrite(hdr, 1, 7, df) != 7) {
        fclose(df);
        return 0;
    }

    for (int x = 0; x < SECTOR_SIZE; ++x) {
        uint32_t mask = cache->dirty_tiles[x];
        for (int y = 0; y < SECTOR_SIZE; ++y) {
            if (mask & (1u << y)) {
                SectorTileIndex* tile = &cache->tiles[x * SECTOR_SIZE + y];
                uint8_t tile_hdr[3];
                tile_hdr[0] = (uint8_t)x;
                tile_hdr[1] = (uint8_t)y;
                tile_hdr[2] = tile->count;
                if (fwrite(tile_hdr, 1, 3, df) != 3) {
                    fclose(df);
                    return 0;
                }
                for (uint8_t i = 0; i < tile->count; ++i) {
                    uint16_t slot = (uint16_t)(tile->first + i);
                    uint16_t id = cache->item_ids[slot];
                    uint8_t item_rec[4];
                    item_rec[0] = (uint8_t)(id & 0xFF);
                    item_rec[1] = (uint8_t)((id >> 8) & 0xFF);
                    item_rec[2] = cache->item_subtypes[slot];
                    item_rec[3] = cache->item_flags[slot];
                    if (fwrite(item_rec, 1, 4, df) != 4) {
                        fclose(df);
                        return 0;
                    }
                }
            }
        }
    }

    fclose(df);
    cache->dirty = 0;
    memset(cache->dirty_tiles, 0, sizeof(cache->dirty_tiles));
    return 1;
}

static void load_sector_from(SectorCache* cache, int sector_x, int sector_y,
                             int sector_z, const PakSectorEntry* pak_entry,
                             FILE* file)
{
    cache->valid = 1;
    cache->exists = 0;
    cache->sector_x = sector_x;
    cache->sector_y = sector_y;
    cache->sector_z = sector_z;
    cache->age = ++g_cache_age;
    cache->item_count = 0;
    cache->dirty = 0;
    memset(cache->dirty_tiles, 0, sizeof(cache->dirty_tiles));
    memset(cache->tiles, 0, sizeof(cache->tiles));

    int loaded_base = 0;
    if (pak_entry) {
        size_t uncomp_len = 0;
        if (load_pak_sector_content(pak_entry, g_uncomp_buf, sizeof(g_uncomp_buf) - 1, &uncomp_len)) {
            g_uncomp_buf[uncomp_len] = '\0';
            parse_sector_buffer(cache, g_uncomp_buf, uncomp_len);
            cache->exists = 1;
            loaded_base = 1;
        }
    }

    if (!loaded_base && file) {
        size_t nread = fread(g_uncomp_buf, 1, sizeof(g_uncomp_buf) - 1, file);
        if (feof(file)) {
            g_uncomp_buf[nread] = '\0';
            parse_sector_buffer(cache, g_uncomp_buf, nread);
        } else {
            fseek(file, 0, SEEK_SET);
            while (fgets(g_sector_line, sizeof(g_sector_line), file)) {
                parse_sector_buffer(cache, g_sector_line, strlen(g_sector_line));
            }
        }
        fclose(file);
        cache->exists = 1;
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
        pc_sec_cache_append(cache);
#endif
    } else if (file) {
        fclose(file);
    }

    if (cache->exists) {
        apply_sector_delta(cache, sector_x, sector_y, sector_z);
    }
    cache->dirty = 0;
    memset(cache->dirty_tiles, 0, sizeof(cache->dirty_tiles));
}

static SectorCache* find_loaded_sector(int sector_x, int sector_y, int sector_z)
{
#if !defined(ESP_PLATFORM)
    int gx = sector_x - 992;
    int gy = sector_y - 976;
    if ((unsigned)sector_z < 16u && (unsigned)gx < 64u && (unsigned)gy < 64u) {
        int16_t idx = g_map_data->sector_grid[sector_z][gx][gy];
        if (idx >= 0 && idx < g_sector_used_count) {
            SectorCache* c = &g_caches[idx];
            if (c->valid && c->sector_x == sector_x &&
                c->sector_y == sector_y && c->sector_z == sector_z) {
                return c;
            }
        }
        return 0;
    }
#endif
    uint32_t h = sector_hash_bucket(sector_x, sector_y, sector_z);
    for (int probe = 0; probe < 4; ++probe) {
        int16_t h_idx = g_map_data->sector_hash[(h + (uint32_t)probe) & (SECTOR_HASH_SIZE - 1)];
        if (h_idx < 0) break;
        if (h_idx < g_sector_used_count) {
            SectorCache* c = &g_caches[h_idx];
            if (c->valid && c->sector_x == sector_x &&
                c->sector_y == sector_y && c->sector_z == sector_z) {
                return c;
            }
        }
    }
    for (int i = 0; i < g_sector_used_count; ++i) {
        SectorCache* cache = &g_caches[i];
        if (cache->valid && cache->sector_x == sector_x &&
            cache->sector_y == sector_y && cache->sector_z == sector_z) {
            g_map_data->sector_hash[h] = (int16_t)i;
            return cache;
        }
    }
    return 0;
}

static SectorCache* get_sector(int sector_x, int sector_y, int sector_z)
{
    if (g_last_sector && g_last_sector->valid &&
        g_last_sector->sector_x == sector_x &&
        g_last_sector->sector_y == sector_y &&
        g_last_sector->sector_z == sector_z) {
        return g_last_sector;
    }
#if !defined(ESP_PLATFORM)
    int gx = sector_x - 992;
    int gy = sector_y - 976;
    if ((unsigned)sector_z < 16u && (unsigned)gx < 64u && (unsigned)gy < 64u) {
        int16_t g_idx = g_map_data->sector_grid[sector_z][gx][gy];
        if (g_idx >= 0) {
            SectorCache* c = &g_caches[g_idx];
            if (g_sector_used_count >= SECTOR_CACHE_COUNT) {
                uint32_t age = ++g_cache_age;
                c->age = age;
                g_map_data->sector_ages[g_idx] = age;
            }
            g_last_sector = c;
            return c;
        }
    }
#endif
    uint32_t m_word = 0;
    uint64_t m_bit = 0;
    int in_bmap = sector_bitmap_index(sector_x, sector_y, sector_z, &m_word, &m_bit);
    if (in_bmap && (g_map_data->sector_missing_bits[m_word] & m_bit)) {
        SectorCache* empty = &g_map_data->empty_sector;
        empty->valid = 1;
        empty->exists = 0;
        empty->sector_x = sector_x;
        empty->sector_y = sector_y;
        empty->sector_z = sector_z;
        g_last_sector = empty;
        return empty;
    }

#if !defined(ESP_PLATFORM)
    if (!in_bmap)
#endif
    {
        SectorCache* found = find_loaded_sector(sector_x, sector_y, sector_z);
        if (found) {
            if (g_sector_used_count >= SECTOR_CACHE_COUNT) {
                int fidx = (int)(found - g_caches);
                uint32_t age = ++g_cache_age;
                found->age = age;
                g_map_data->sector_ages[fidx] = age;
            }
            g_last_sector = found;
            return found;
        }
    }

    const PakSectorEntry* pak_entry = find_pak_entry(sector_x, sector_y, sector_z);
    FILE* sec_file = 0;
    int pc_sec_hit = 0;
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
    if (!pak_entry && in_bmap && g_pc_sec_buf) {
        uint32_t off = g_pc_sec_off[sector_z][sector_x - 992][sector_y - 976];
        if (off >= 24u && off != 0xFFFFFFFFu) {
            pc_sec_hit = 1;
        }
    }
#endif
    if (!pak_entry && !pc_sec_hit) {
        char filename[WORLD_PATH_CAPACITY];
        if (g_snapshot_enabled) {
            int n = snprintf(filename, sizeof(filename), "%s/%04d-%04d-%02d.sec",
                             g_snapshot_path, sector_x, sector_y, sector_z);
            if (n > 0 && n < (int)sizeof(filename)) {
                sec_file = fopen(filename, "rb");
            }
        }
        if (!sec_file && g_origmap_enabled && !g_snapshot_full) {
            int n = snprintf(filename, sizeof(filename), "%s/%04d-%04d-%02d.sec",
                             g_sector_path, sector_x, sector_y, sector_z);
            if (n > 0 && n < (int)sizeof(filename)) {
                sec_file = fopen(filename, "rb");
            }
        }
        if (!sec_file) {
            if (in_bmap) {
                g_map_data->sector_missing_bits[m_word] |= m_bit;
            }
            SectorCache* empty = &g_map_data->empty_sector;
            empty->valid = 1;
            empty->exists = 0;
            empty->sector_x = sector_x;
            empty->sector_y = sector_y;
            empty->sector_z = sector_z;
            g_last_sector = empty;
            return empty;
        }
    }

    int slot_idx = 0;
    if (g_sector_used_count < SECTOR_CACHE_COUNT) {
        slot_idx = g_sector_used_count++;
    } else {
        uint32_t min_age = g_map_data->sector_ages[0];
        slot_idx = 0;
        for (int i = 1; i < SECTOR_CACHE_COUNT; ++i) {
            if (g_map_data->sector_ages[i] < min_age) {
                min_age = g_map_data->sector_ages[i];
                slot_idx = i;
            }
        }
        SectorCache* evict = &g_caches[slot_idx];
        if (evict->valid) {
            if (evict->dirty) {
                save_sector_delta_internal(evict);
            }
#if !defined(ESP_PLATFORM)
            int ogx = evict->sector_x - 992;
            int ogy = evict->sector_y - 976;
            if ((unsigned)evict->sector_z < 16u &&
                (unsigned)ogx < 64u && (unsigned)ogy < 64u) {
                g_map_data->sector_grid[evict->sector_z][ogx][ogy] = -1;
            }
#endif
        }
    }

    SectorCache* oldest = &g_caches[slot_idx];
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
    if (pc_sec_hit) {
        oldest->valid = 1;
        oldest->exists = 0;
        oldest->sector_x = sector_x;
        oldest->sector_y = sector_y;
        oldest->sector_z = sector_z;
        oldest->age = ++g_cache_age;
        oldest->item_count = 0;
        oldest->dirty = 0;
        memset(oldest->dirty_tiles, 0, sizeof(oldest->dirty_tiles));
        if (pc_sec_cache_load_into(oldest, sector_x, sector_y, sector_z)) {
            apply_sector_delta(oldest, sector_x, sector_y, sector_z);
        }
        oldest->dirty = 0;
        memset(oldest->dirty_tiles, 0, sizeof(oldest->dirty_tiles));
    } else
#endif
    {
        load_sector_from(oldest, sector_x, sector_y, sector_z, pak_entry, sec_file);
    }
    g_map_data->sector_ages[slot_idx] = oldest->age;
#if !defined(ESP_PLATFORM)
    if (in_bmap) {
        g_map_data->sector_grid[sector_z][sector_x - 992][sector_y - 976] = (int16_t)slot_idx;
    } else
#endif
    {
        uint32_t h = sector_hash_bucket(sector_x, sector_y, sector_z);
        int placed = 0;
        for (int probe = 0; probe < 4; ++probe) {
            uint32_t ph = (h + (uint32_t)probe) & (SECTOR_HASH_SIZE - 1);
            int16_t cur = g_map_data->sector_hash[ph];
            if (cur < 0 || cur >= g_sector_used_count || !g_caches[cur].valid) {
                g_map_data->sector_hash[ph] = (int16_t)slot_idx;
                placed = 1;
                break;
            }
        }
        if (!placed) {
            g_map_data->sector_hash[h] = (int16_t)slot_idx;
        }
    }
    g_last_sector = oldest;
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

    int sector_x = (int)((unsigned)x >> 5);
    int sector_y = (int)((unsigned)y >> 5);
    SectorCache* cache = get_sector(sector_x, sector_y, z);
    if (!cache->exists) {
        return 0;
    }

    const SectorTileIndex* index =
        &cache->tiles[(((unsigned)x & 31u) << 5) | ((unsigned)y & 31u)];
    tile->count = index->count;
    for (uint8_t i = 0; i < index->count; ++i) {
        uint16_t source = (uint16_t)(index->first + i);
        tile->items[i].id = cache->item_ids[source];
        tile->items[i].subtype = cache->item_subtypes[source];
        tile->items[i].flags = cache->item_flags[source];
    }
    return tile->count > 0;
}

const void* world_map_acquire_sector(int sector_x, int sector_y, int z)
{
    if (!g_enabled || sector_x < 0 || sector_y < 0 || z < 0 || z > 15) {
        return 0;
    }
    SectorCache* cache = get_sector(sector_x, sector_y, z);
    return (cache && cache->exists) ? (const void*)cache : 0;
}

int world_map_sector_tile(const void* sec_handle, int rx, int ry, WorldMapTile* tile)
{
    if (!sec_handle || !tile || (unsigned)rx >= 32u || (unsigned)ry >= 32u) {
        if (tile) tile->count = 0;
        return 0;
    }
    const SectorCache* cache = (const SectorCache*)sec_handle;
    const SectorTileIndex* index =
        &cache->tiles[(((unsigned)rx) << 5) | ((unsigned)ry)];
    uint8_t cnt = index->count;
    tile->count = cnt;
    if (cnt == 0u) {
        return 0;
    }
    uint16_t first = index->first;
    for (uint8_t i = 0; i < cnt; ++i) {
        uint16_t source = (uint16_t)(first + i);
        tile->items[i].id = cache->item_ids[source];
        tile->items[i].subtype = cache->item_subtypes[source];
        tile->items[i].flags = cache->item_flags[source];
    }
    return 1;
}

int world_map_is_walkable(int x, int y, int z)
{
    if (!g_enabled || x < 0 || y < 0 || (unsigned)z > 15u) {
        return 0;
    }
    SectorCache* cache = get_sector((int)((unsigned)x >> 5), (int)((unsigned)y >> 5), z);
    if (!cache->exists) {
        return 0;
    }
    const SectorTileIndex* index =
        &cache->tiles[(((unsigned)x & 31u) << 5) | ((unsigned)y & 31u)];
    uint8_t cnt = index->count;
    if (cnt == 0u) {
        return 0;
    }
    const uint8_t* flags = &cache->item_flags[index->first];
    for (uint8_t i = 0; i < cnt; ++i) {
        if (flags[i] & WORLD_MAP_ITEM_BLOCKS) {
            return 0;
        }
    }
    return 1;
}

uint16_t world_map_walk_speed(int x, int y, int z, uint16_t fallback)
{
    if (!g_enabled || x < 0 || y < 0 || (unsigned)z > 15u) {
        return fallback;
    }
    SectorCache* cache = get_sector((int)((unsigned)x >> 5), (int)((unsigned)y >> 5), z);
    if (!cache->exists) {
        return fallback;
    }
    const SectorTileIndex* index =
        &cache->tiles[(((unsigned)x & 31u) << 5) | ((unsigned)y & 31u)];
    if (index->count == 0u) {
        return fallback;
    }
    uint16_t speed = g_type_speeds[cache->item_ids[index->first]];
    return speed ? speed : fallback;
}

uint8_t world_map_item_read_range(uint16_t item_id)
{
    return g_metadata_loaded && item_id < WORLD_ITEM_TYPE_COUNT
        ? g_type_font_sizes[item_id] : 0;
}

int world_map_collision_displacement(uint16_t item_id,
                                     int8_t* dx, int8_t* dy, int8_t* dz)
{
    if (!dx || !dy || !dz || !g_metadata_loaded ||
        item_id >= WORLD_ITEM_TYPE_COUNT) {
        return 0;
    }
    const uint8_t encoded = g_type_collision_moves[item_id];
    if (!(encoded & 0x20u)) {
        return 0;
    }
    *dx = (int8_t)((int)(encoded & 0x03u) - 1);
    *dy = (int8_t)((int)((encoded >> 2) & 0x03u) - 1);
    *dz = (encoded & 0x10u) ? 1 : -1;
    return 1;
}

uint8_t world_map_source_liquid_type(uint16_t item_id)
{
    return (g_metadata_loaded && item_id < WORLD_ITEM_TYPE_COUNT)
        ? g_type_source_liquids[item_id] : 0;
}

int world_map_item_can_expire(uint16_t item_id)
{
    return g_metadata_loaded && item_id < WORLD_ITEM_TYPE_COUNT &&
           (g_type_flags[item_id] & (TYPE_EXISTS | TYPE_EXPIRE)) ==
               (TYPE_EXISTS | TYPE_EXPIRE);
}

uint8_t world_map_container_capacity(uint16_t item_id)
{
    if (!g_metadata_loaded) {
        if (item_id == 2854u || item_id == 3502u ||
            (item_id >= 3497u && item_id <= 3500u)) {
            return 20u;
        }
        if (item_id == 2853u) {
            return 8u;
        }
        return 0;
    }
    return (item_id < WORLD_ITEM_TYPE_COUNT &&
            (g_type_flags[item_id] & (TYPE_EXISTS | TYPE_CONTAINER)) ==
                (TYPE_EXISTS | TYPE_CONTAINER))
        ? g_type_capacities[item_id] : 0;
}

int world_map_item_equipment_info(uint16_t item_id,
                                  WorldMapEquipmentInfo* info)
{
    if (!info) {
        return 0;
    }
#if !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
    if (!g_metadata_loaded || item_id >= WORLD_ITEM_TYPE_COUNT) {
        memset(info, 0, sizeof(*info));
        return 0;
    }
    const PcEquipInfoEntry* e = &s_pc_equip_info[item_id];
    if (!e->exists) {
        memset(info, 0, sizeof(*info));
        return 0;
    }
    info->weight = e->weight;
    info->flags = e->flags;
    info->body_position = e->body_position;
    info->weapon_type = e->weapon_type;
    info->attack = e->attack;
    info->defense = e->defense;
    info->armor = e->armor;
    info->range = e->range;
    info->ammo_type = e->ammo_type;
    return 1;
#else
    if (!g_metadata_loaded || item_id >= WORLD_ITEM_TYPE_COUNT ||
        (g_type_flags[item_id] & TYPE_EXISTS) == 0u) {
        memset(info, 0, sizeof(*info));
        return 0;
    }

    info->weight = g_type_weights[item_id];
    info->flags = (uint16_t)((g_type_flags[item_id] >> 14) & 0x1FFu);
    info->body_position = g_type_body_positions[item_id];
    info->weapon_type = g_type_weapon_types[item_id];
    info->attack = g_type_attacks[item_id];
    info->defense = g_type_defenses[item_id];
    info->armor = g_type_armors[item_id];
    info->range = g_type_ranges[item_id];
    info->ammo_type = g_type_ammo_types[item_id];
    return 1;
#endif
}

int world_map_item_prefers_loot_bag(uint16_t item_id)
{
    return g_metadata_loaded && item_id < WORLD_ITEM_TYPE_COUNT &&
           (g_type_flags[item_id] & (TYPE_EXISTS | TYPE_LOOT_BAG)) ==
               (TYPE_EXISTS | TYPE_LOOT_BAG);
}

static int parse_u32_attribute(const char* line, const char* name,
                               uint32_t* out)
{
    const size_t name_len = strlen(name);
    const char* attribute = line;
    while ((attribute = strstr(attribute, name)) != 0) {
        const char before = attribute == line ? 0 : attribute[-1];
        if ((attribute == line || before == '{' || before == ',' ||
             before == ' ' || before == '\t') &&
            attribute[name_len] == '=') {
            char* end = 0;
            unsigned long parsed = strtoul(attribute + name_len + 1, &end, 10);
            if (end != attribute + name_len + 1 && parsed <= 0xFFFFFFFFUL) {
                *out = (uint32_t)parsed;
                return 1;
            }
        }
        attribute += name_len;
    }
    return 0;
}

static uint32_t object_action_cache_next_age(void)
{
    ++g_object_action_cache_age;
    if (g_object_action_cache_age == 0) {
        /* This is only reachable after roughly four billion cache accesses.
         * Equalising ages is a safe bounded reset; normal LRU ordering resumes
         * immediately with the next touches. */
        for (int i = 0; i < OBJECT_ACTION_CACHE_COUNT; ++i) {
            if (g_object_action_cache[i].valid) {
                g_object_action_cache[i].age = 1;
            }
        }
        g_object_action_cache_age = 2;
    }
    return g_object_action_cache_age;
}

static const ObjectActionCacheEntry* object_action_attributes(uint16_t item_id)
{
    if (!g_metadata_loaded || item_id >= WORLD_ITEM_TYPE_COUNT ||
        g_type_offsets[item_id] < 0) {
        return 0;
    }

    ObjectActionCacheEntry* victim = &g_object_action_cache[0];
#if !defined(ESP_PLATFORM)
    int16_t direct_idx = g_object_action_idx[item_id];
    if (direct_idx >= 0 && direct_idx < g_object_action_used) {
        ObjectActionCacheEntry* entry = &g_object_action_cache[direct_idx];
        if (entry->valid && entry->item_id == item_id) {
            entry->age = object_action_cache_next_age();
            return entry;
        }
    }
    if (g_object_action_used < OBJECT_ACTION_CACHE_COUNT) {
        victim = &g_object_action_cache[g_object_action_used];
    } else {
        for (int i = 1; i < OBJECT_ACTION_CACHE_COUNT; ++i) {
            if (g_object_action_cache[i].age < victim->age) {
                victim = &g_object_action_cache[i];
            }
        }
    }
#else
    for (int i = 0; i < OBJECT_ACTION_CACHE_COUNT; ++i) {
        ObjectActionCacheEntry* entry = &g_object_action_cache[i];
        if (entry->valid && entry->item_id == item_id) {
            entry->age = object_action_cache_next_age();
            return entry;
        }
        if (!entry->valid ||
            (victim->valid && entry->age < victim->age)) {
            victim = entry;
        }
    }
#endif

    FILE* file = fopen(g_objects_path, "rb");
    if (!file || fseek(file, g_type_offsets[item_id], SEEK_SET) != 0) {
        if (file) {
            fclose(file);
        }
        return 0;
    }

    ObjectActionCacheEntry loaded;
    memset(&loaded, 0, sizeof(loaded));
    loaded.item_id = item_id;
    char line[512];
    int first_type = 1;
    int found = 0;
    while (fgets(line, sizeof(line), file)) {
        int parsed_id;
        if (sscanf(line, "TypeID = %d", &parsed_id) == 1) {
            if (!first_type) {
                break;
            }
            first_type = 0;
            continue;
        }

        uint32_t value = 0;
        if (!(found & 1) && parse_u32_attribute(line, "ChangeTarget", &value)) {
            loaded.change_target = value <= 0xFFFFu ? (uint16_t)value : 0;
            found |= 1;
        }
        if (!(found & 2) && parse_u32_attribute(line, "ExpireTarget", &value)) {
            loaded.expire_target = value <= 0xFFFFu ? (uint16_t)value : 0;
            found |= 2;
        }
        if (!(found & 4) &&
            parse_u32_attribute(line, "TotalExpireTime", &value)) {
            loaded.total_expire_time = value;
            found |= 4;
        }
        if (!(found & 8) && parse_u32_attribute(line, "Brightness", &value)) {
            loaded.brightness = (uint8_t)(value > 255u ? 255u : value);
            found |= 8;
        }
        if (!(found & 16) && parse_u32_attribute(line, "LightColor", &value)) {
            loaded.light_color = (uint8_t)(value > 255u ? 255u : value);
            found |= 16;
        }
        if (!(found & 32) && parse_u32_attribute(line, "KeydoorTarget", &value)) {
            loaded.keydoor_target = value <= 0xFFFFu ? (uint16_t)value : 0;
            found |= 32;
        }
        if (!(found & 64) && parse_u32_attribute(line, "RotateTarget", &value)) {
            loaded.rotate_target = value <= 0xFFFFu ? (uint16_t)value : 0;
            found |= 64;
        }
        if (found == 127) {
            break;
        }
    }
    const int read_failed = ferror(file);
    fclose(file);
    if (read_failed) {
        return 0;
    }
    loaded.valid = 1;
    loaded.age = object_action_cache_next_age();
#if !defined(ESP_PLATFORM)
    if (victim->valid && victim->item_id < WORLD_ITEM_TYPE_COUNT &&
        g_object_action_idx[victim->item_id] == (int16_t)(victim - g_object_action_cache)) {
        g_object_action_idx[victim->item_id] = -1;
    }
    int v_slot = (int)(victim - g_object_action_cache);
    if (v_slot >= g_object_action_used) {
        g_object_action_used = v_slot + 1;
    }
    g_object_action_idx[item_id] = (int16_t)v_slot;
#endif
    *victim = loaded;
    return victim;
}

uint16_t world_map_change_target(uint16_t item_id)
{
    const ObjectActionCacheEntry* entry = object_action_attributes(item_id);
    return entry ? entry->change_target : 0;
}

uint16_t world_map_keydoor_target(uint16_t item_id)
{
    const ObjectActionCacheEntry* entry = object_action_attributes(item_id);
    return entry ? entry->keydoor_target : 0;
}

uint16_t world_map_rotate_target(uint16_t item_id)
{
    const ObjectActionCacheEntry* entry = object_action_attributes(item_id);
    return entry ? entry->rotate_target : 0;
}

int world_map_item_is_rotatable(uint16_t item_id)
{
    return g_metadata_loaded && item_id < WORLD_ITEM_TYPE_COUNT &&
           (g_type_flags[item_id] & (TYPE_EXISTS | TYPE_ROTATE)) ==
               (TYPE_EXISTS | TYPE_ROTATE);
}

int world_map_item_is_writable(uint16_t item_id)
{
    return g_metadata_loaded && item_id < WORLD_ITEM_TYPE_COUNT &&
           (g_type_flags[item_id] & (TYPE_EXISTS | TYPE_WRITE)) ==
               (TYPE_EXISTS | TYPE_WRITE);
}

uint16_t world_map_expire_target(uint16_t item_id)
{
    const ObjectActionCacheEntry* entry = object_action_attributes(item_id);
    return entry ? entry->expire_target : 0;
}

uint32_t world_map_total_expire_time(uint16_t item_id)
{
    const ObjectActionCacheEntry* entry = object_action_attributes(item_id);
    return entry ? entry->total_expire_time : 0;
}

uint8_t world_map_item_brightness(uint16_t item_id)
{
    const ObjectActionCacheEntry* entry = object_action_attributes(item_id);
    return entry ? entry->brightness : 0;
}

uint8_t world_map_item_light_color(uint16_t item_id)
{
    const ObjectActionCacheEntry* entry = object_action_attributes(item_id);
    return entry ? entry->light_color : 0;
}

int world_map_item_name(uint16_t item_id, char* out, int outcap)
{
    if (!out || outcap <= 0) {
        return 0;
    }
    out[0] = 0;
    if (!world_map_item_exists(item_id)) {
        return 0;
    }

    for (int i = 0; i < OBJECT_NAME_CACHE_COUNT; ++i) {
        const ObjectNameCacheEntry* entry = &g_object_name_cache[i];
        if (entry->valid && entry->item_id == item_id) {
            snprintf(out, (size_t)outcap, "%s", entry->name);
            out[outcap - 1] = 0;
            return 1;
        }
    }

    FILE* file = fopen(g_objects_path, "rb");
    if (!file || fseek(file, g_type_offsets[item_id], SEEK_SET) != 0) {
        if (file) {
            fclose(file);
        }
        return 0;
    }

    char line[512];
    int first_type = 1;
    char name[256];
    name[0] = 0;
    int found = 0;
    while (fgets(line, sizeof(line), file)) {
        int parsed_id;
        if (sscanf(line, "TypeID = %d", &parsed_id) == 1) {
            if (!first_type) {
                break;
            }
            first_type = 0;
            continue;
        }
        if (sscanf(line, "Name = \"%255[^\"]\"", name) == 1) {
            found = 1;
            break;
        }
    }
    const int read_failed = ferror(file);
    fclose(file);
    if (read_failed || !found) {
        return 0;
    }

    snprintf(out, (size_t)outcap, "%s", name);
    out[outcap - 1] = 0;
    if (strlen(name) < OBJECT_NAME_CACHE_CAPACITY) {
        ObjectNameCacheEntry* entry =
            &g_object_name_cache[g_object_name_cache_next];
        snprintf(entry->name, sizeof(entry->name), "%s", name);
        entry->item_id = item_id;
        entry->valid = 1;
        g_object_name_cache_next = (uint8_t)(
            (g_object_name_cache_next + 1) % OBJECT_NAME_CACHE_COUNT);
    }
    return found;
}

int world_map_item_text(int x, int y, int z, uint8_t item_index,
                        char* out, int outcap)
{
    if (!out || outcap <= 0) {
        return 0;
    }
    out[0] = 0;
    if (!g_enabled || x < 0 || y < 0 || z < 0 || z > 15 ||
        item_index >= WORLD_MAP_TILE_ITEMS) {
        return 0;
    }

    const PakSectorEntry* pak_entry = find_pak_entry(x / SECTOR_SIZE, y / SECTOR_SIZE, z);
    if (pak_entry) {
        size_t uncomp_len = 0;
        if (load_pak_sector_content(pak_entry, g_uncomp_buf, sizeof(g_uncomp_buf), &uncomp_len)) {
            const char* p = g_uncomp_buf;
            const char* end = g_uncomp_buf + uncomp_len;
            while (p < end) {
                const char* line_start = p;
                while (p < end && *p != '\n' && *p != '\r') ++p;
                size_t line_len = (size_t)(p - line_start);
                if (p < end && *p == '\r') ++p;
                if (p < end && *p == '\n') ++p;

                if (line_len >= sizeof(g_sector_line)) line_len = sizeof(g_sector_line) - 1;
                memcpy(g_sector_line, line_start, line_len);
                g_sector_line[line_len] = '\0';

                int local_x, local_y;
                if (sscanf(g_sector_line, "%d-%d:", &local_x, &local_y) != 2 ||
                    local_x != x % SECTOR_SIZE || local_y != y % SECTOR_SIZE) {
                    continue;
                }
                const char* content = strstr(g_sector_line, "Content={");
                if (!content) break;
                const char* cp = content + 9;
                uint8_t visible_index = 0;
                while (*cp && visible_index < WORLD_MAP_TILE_ITEMS) {
                    while (*cp == ' ' || *cp == '\t' || *cp == ',') ++cp;
                    if (*cp == '}' || *cp == '\r' || *cp == '\n' || *cp == 0) break;
                    if (*cp < '0' || *cp > '9') { ++cp; continue; }

                    char* after_id = 0;
                    int id = (int)strtol(cp, &after_id, 10);
                    if (after_id == cp) break;
                    const char* obj_end = find_object_end(after_id);
                    if (id >= 100 && id < WORLD_ITEM_TYPE_COUNT) {
                        if (visible_index == item_index) {
                            return object_string_attribute(after_id, obj_end, "String", out, outcap);
                        }
                        ++visible_index;
                    }
                    if (*obj_end != ',') break;
                    cp = obj_end + 1;
                }
                break;
            }
        }
    }

    char filename[WORLD_PATH_CAPACITY];
    int n = snprintf(filename, sizeof(filename), "%s/%04d-%04d-%02d.sec",
                     g_sector_path, x / SECTOR_SIZE, y / SECTOR_SIZE, z);
    if (n <= 0 || n >= (int)sizeof(filename)) {
        return 0;
    }
    FILE* file = fopen(filename, "rb");
    if (!file) {
        return 0;
    }

    int found = 0;
    while (fgets(g_sector_line, sizeof(g_sector_line), file)) {
        int local_x;
        int local_y;
        if (sscanf(g_sector_line, "%d-%d:", &local_x, &local_y) != 2 ||
            local_x != x % SECTOR_SIZE || local_y != y % SECTOR_SIZE) {
            continue;
        }
        const char* content = strstr(g_sector_line, "Content={");
        if (!content) {
            break;
        }
        const char* p = content + 9;
        uint8_t visible_index = 0;
        while (*p && visible_index < WORLD_MAP_TILE_ITEMS) {
            while (*p == ' ' || *p == '\t' || *p == ',') {
                ++p;
            }
            if (*p == '}' || *p == '\r' || *p == '\n' || *p == 0) {
                break;
            }
            if (*p < '0' || *p > '9') {
                ++p;
                continue;
            }

            char* after_id = 0;
            int id = (int)strtol(p, &after_id, 10);
            if (after_id == p) {
                break;
            }
            const char* end = find_object_end(after_id);
            if (id >= 100 && id < WORLD_ITEM_TYPE_COUNT) {
                if (visible_index == item_index) {
                    found = object_string_attribute(after_id, end, "String",
                                                    out, outcap);
                    break;
                }
                ++visible_index;
            }
            if (*end != ',') {
                break;
            }
            p = end + 1;
        }
        break;
    }
    fclose(file);
    return found;
}

void world_map_look_text(uint16_t item_id, char* out, int outcap)
{
    if (!out || outcap <= 0) {
        return;
    }
    out[0] = 0;
    char name[256];
    if (world_map_item_name(item_id, name, sizeof(name)) && name[0]) {
        snprintf(out, (size_t)outcap, "You see %s.", name);
    }
    if (!out[0]) {
        snprintf(out, (size_t)outcap, "You see an item (client id %u).",
                 (unsigned)item_id);
    }
    out[outcap - 1] = 0;
}

static int item_affects_nav_cache(uint16_t item_id, uint8_t flags, uint8_t item_index)
{
    if (item_index == 0u) return 1;
    if ((flags & (WORLD_MAP_ITEM_BLOCKS | WORLD_MAP_ITEM_USE |
                  WORLD_MAP_ITEM_ROPE_SPOT | WORLD_MAP_ITEM_CHANGE_USE)) != 0u) {
        return 1;
    }
    if (item_id < WORLD_ITEM_TYPE_COUNT && g_type_collision_moves[item_id] != 0u) {
        return 1;
    }
    return 0;
}

int world_map_remove_item(int x, int y, int z, uint8_t item_index)
{
    if (!g_enabled || x < 0 || y < 0 || z < 0 || z > 15) {
        return 0;
    }
    int sector_x = x / SECTOR_SIZE;
    int sector_y = y / SECTOR_SIZE;
    SectorCache* cache = get_sector(sector_x, sector_y, z);
    if (!cache->exists) {
        return 0;
    }
    SectorTileIndex* index =
        &cache->tiles[(x % SECTOR_SIZE) * SECTOR_SIZE + (y % SECTOR_SIZE)];
    if (item_index >= index->count) {
        return 0;
    }
    uint16_t removed_id = cache->item_ids[index->first + item_index];
    uint8_t removed_flags = cache->item_flags[index->first + item_index];
    for (uint8_t i = item_index; i + 1 < index->count; ++i) {
        uint16_t dst = (uint16_t)(index->first + i);
        uint16_t src = (uint16_t)(index->first + i + 1);
        cache->item_ids[dst] = cache->item_ids[src];
        cache->item_subtypes[dst] = cache->item_subtypes[src];
        cache->item_flags[dst] = cache->item_flags[src];
    }
    --index->count;
    cache->dirty = 1;
    cache->dirty_tiles[x % SECTOR_SIZE] |= (1u << (y % SECTOR_SIZE));
    if (item_affects_nav_cache(removed_id, removed_flags, item_index)) {
        ++g_sector_mutation_epoch;
    }
    return 1;
}

int world_map_set_subtype(int x, int y, int z, uint8_t item_index, uint8_t subtype)
{
    if (!g_enabled || x < 0 || y < 0 || z < 0 || z > 15) {
        return 0;
    }
    int sector_x = x / SECTOR_SIZE;
    int sector_y = y / SECTOR_SIZE;
    SectorCache* cache = get_sector(sector_x, sector_y, z);
    if (!cache->exists) {
        return 0;
    }
    SectorTileIndex* index =
        &cache->tiles[(x % SECTOR_SIZE) * SECTOR_SIZE + (y % SECTOR_SIZE)];
    if (item_index >= index->count) {
        return 0;
    }
    cache->item_subtypes[index->first + item_index] = subtype;
    cache->dirty = 1;
    cache->dirty_tiles[x % SECTOR_SIZE] |= (1u << (y % SECTOR_SIZE));
    return 1;
}

int world_map_add_item(int x, int y, int z, uint16_t item_id, uint8_t subtype, uint8_t flags)
{
    if (!g_enabled || x < 0 || y < 0 || z < 0 || z > 15) {
        return 0;
    }
    int sector_x = x / SECTOR_SIZE;
    int sector_y = y / SECTOR_SIZE;
    SectorCache* cache = get_sector(sector_x, sector_y, z);
    if (!cache->exists) {
        return 0;
    }
    int lx = x % SECTOR_SIZE;
    int ly = y % SECTOR_SIZE;
    SectorTileIndex* index = &cache->tiles[lx * SECTOR_SIZE + ly];
    if (index->count >= WORLD_MAP_TILE_ITEMS || cache->item_count >= SECTOR_ITEM_CAPACITY) {
        return 0;
    }
    uint8_t added_index = index->count;
    uint16_t slot = (uint16_t)(index->first + added_index);
    cache->item_ids[slot] = item_id;
    cache->item_subtypes[slot] = subtype;
    cache->item_flags[slot] = flags;
    ++index->count;
    cache->dirty = 1;
    cache->dirty_tiles[lx] |= (1u << ly);
    if (item_affects_nav_cache(item_id, flags, added_index)) {
        ++g_sector_mutation_epoch;
    }
    return 1;
}

int world_map_sector_is_dirty(int sector_x, int sector_y, int sector_z)
{
    SectorCache* cache = find_loaded_sector(sector_x, sector_y, sector_z);
    return cache ? cache->dirty : 0;
}

int world_map_save_sector_delta(int sector_x, int sector_y, int sector_z)
{
    SectorCache* cache = find_loaded_sector(sector_x, sector_y, sector_z);
    return cache ? save_sector_delta_internal(cache) : 0;
}

int world_map_save_all_dirty(void)
{
    int saved = 0;
    for (int i = 0; i < g_sector_used_count; ++i) {
        SectorCache* cache = &g_caches[i];
        if (cache->valid && cache->dirty) {
            if (save_sector_delta_internal(cache)) {
                ++saved;
            }
        }
    }
    return saved;
}

int world_map_pak_enabled(void)
{
    return (g_pak_entry_count > 0);
}

int world_map_find_portal(int x, int y, int z,
                          uint16_t* dst_x, uint16_t* dst_y, uint8_t* dst_z,
                          uint8_t* set_start)
{
    if (!g_metadata_loaded || g_portal_count == 0 || x < 0 || y < 0 || (unsigned)z >= 16u) {
        return 0;
    }
    uint8_t uz = (uint8_t)z;
    if (!(g_portal_z_mask & (uint16_t)(1u << uz))) {
        return 0;
    }
    uint16_t ux = (uint16_t)x;
    uint16_t uy = (uint16_t)y;
    uint32_t h = coord_spatial_hash(ux, uy);
    uint32_t b1 = h & 255u;
    uint32_t b2 = (h >> 8) & 255u;
    if (!(g_portal_z_bloom[uz][b1 >> 6] & ((uint64_t)1u << (b1 & 63u))) ||
        !(g_portal_z_bloom[uz][b2 >> 6] & ((uint64_t)1u << (b2 & 63u)))) {
        return 0;
    }
    int lo = (int)g_portal_z_lo[uz];
    int hi = (int)g_portal_z_hi[uz];
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        const MoveUsePortal* p = &g_portals[mid];
        if (p->src_x < ux || (p->src_x == ux && p->src_y < uy)) {
            lo = mid + 1;
        } else if (p->src_x > ux || (p->src_x == ux && p->src_y > uy)) {
            hi = mid;
        } else {
            if (dst_x) *dst_x = p->dst_x;
            if (dst_y) *dst_y = p->dst_y;
            if (dst_z) *dst_z = p->dst_z;
            if (set_start) *set_start = p->set_start;
            return 1;
        }
    }
    return 0;
}

static int read_sector_tile_line(int x, int y, int z)
{
    if (!g_enabled || x < 0 || y < 0 || z < 0 || z > 15) {
        return 0;
    }
    int target_lx = x % SECTOR_SIZE;
    int target_ly = y % SECTOR_SIZE;
    const PakSectorEntry* pak_entry = find_pak_entry(x / SECTOR_SIZE, y / SECTOR_SIZE, z);
    if (pak_entry) {
        size_t uncomp_len = 0;
        if (load_pak_sector_content(pak_entry, g_uncomp_buf, sizeof(g_uncomp_buf), &uncomp_len)) {
            const char* p = g_uncomp_buf;
            const char* end = g_uncomp_buf + uncomp_len;
            while (p < end) {
                const char* line_start = p;
                while (p < end && *p != '\n' && *p != '\r') ++p;
                const char* line_end = p;
                if (p < end && *p == '\r') ++p;
                if (p < end && *p == '\n') ++p;
                int local_x = 0, local_y = 0;
                if (parse_tile_coord_prefix(line_start, line_end, &local_x, &local_y, 0) &&
                    local_x == target_lx && local_y == target_ly) {
                    size_t line_len = (size_t)(line_end - line_start);
                    if (line_len >= sizeof(g_sector_line)) line_len = sizeof(g_sector_line) - 1;
                    memcpy(g_sector_line, line_start, line_len);
                    g_sector_line[line_len] = '\0';
                    return 1;
                }
            }
        }
    }
    if (!g_origmap_enabled) {
        return 0;
    }
    char filename[WORLD_PATH_CAPACITY];
    int n = snprintf(filename, sizeof(filename), "%s/%04d-%04d-%02d.sec",
                     g_sector_path, x / SECTOR_SIZE, y / SECTOR_SIZE, z);
    if (n <= 0 || n >= (int)sizeof(filename)) {
        return 0;
    }
    FILE* file = fopen(filename, "rb");
    if (!file) {
        return 0;
    }
    int matched = 0;
    while (fgets(g_sector_line, sizeof(g_sector_line), file)) {
        int local_x = 0, local_y = 0;
        if (parse_tile_coord_prefix(g_sector_line, g_sector_line + strlen(g_sector_line),
                                    &local_x, &local_y, 0) &&
            local_x == target_lx && local_y == target_ly) {
            matched = 1;
            break;
        }
    }
    fclose(file);
    return matched;
}

int world_map_get_quest_chest(int x, int y, int z,
                              uint16_t* out_quest_id,
                              uint16_t out_items[4],
                              uint8_t out_counts[4],
                              uint16_t out_actions[4],
                              int* out_item_count)
{
    if (out_quest_id) *out_quest_id = 0;
    if (out_item_count) *out_item_count = 0;
    for (int i = 0; i < 4; ++i) {
        if (out_items) out_items[i] = 0;
        if (out_counts) out_counts[i] = 0;
        if (out_actions) out_actions[i] = 0;
    }
    if (!read_sector_tile_line(x, y, z)) {
        return 0;
    }
    const char* qptr = strstr(g_sector_line, "ChestQuestNumber=");
    if (!qptr) {
        return 0;
    }
    unsigned qid = (unsigned)strtoul(qptr + 17, 0, 10);
    if (out_quest_id) *out_quest_id = (uint16_t)qid;

    const char* cptr = strstr(qptr, "Content={");
    if (!cptr) {
        return 1;
    }
    cptr += 9;
    /* If first object inside ChestQuestNumber Content={...} is a container with nested Content={...},
     * descend into the nested Content={...} so players receive the items inside! */
    const char* nested = strstr(cptr, "Content={");
    const char* close_brace = strchr(cptr, '}');
    if (nested && (!close_brace || nested < close_brace)) {
        cptr = nested + 9;
    }

    int count = 0;
    const char* p = cptr;
    while (*p && count < 4) {
        while (*p == ' ' || *p == '\t' || *p == ',') ++p;
        if (*p == '}' || *p == '\r' || *p == '\n' || *p == 0) break;
        if (*p < '0' || *p > '9') { ++p; continue; }
        char* after_id = 0;
        unsigned long item_id = strtoul(p, &after_id, 10);
        if (after_id == p) break;
        const char* obj_end = find_object_end(after_id);
        if (item_id >= 100 && item_id < WORLD_ITEM_TYPE_COUNT) {
            int amt = object_attribute(after_id, obj_end, "Amount", 1);
            int key = object_attribute(after_id, obj_end, "KeyNumber", 0);
            if (amt < 1) amt = 1;
            if (amt > 100) amt = 100;
            if (out_items) out_items[count] = (uint16_t)item_id;
            if (out_counts) out_counts[count] = (uint8_t)amt;
            if (out_actions) out_actions[count] = (uint16_t)(key > 0 ? key : 0);
            ++count;
        }
        if (*obj_end != ',') break;
        p = obj_end + 1;
    }
    if (out_item_count) *out_item_count = count;
    return 1;
}

int world_map_get_door_info(int x, int y, int z,
                            uint16_t* out_key_hole,
                            uint16_t* out_level,
                            uint16_t* out_quest)
{
    if (out_key_hole) *out_key_hole = 0;
    if (out_level) *out_level = 0;
    if (out_quest) *out_quest = 0;
    if (x >= 0 && y >= 0 && (unsigned)z < 16u) {
        uint16_t ux = (uint16_t)x;
        uint16_t uy = (uint16_t)y;
        uint8_t uz = (uint8_t)z;
        for (int i = 0; i < 64; ++i) {
            const DoorInfoCacheEntry* e = &g_door_info_cache[i];
            if (e->valid && e->x == ux && e->y == uy && e->z == uz) {
                if (out_key_hole) *out_key_hole = e->key_hole;
                if (out_level) *out_level = e->level;
                if (out_quest) *out_quest = e->quest;
                return (int)e->found;
            }
        }
    }
    uint16_t key_hole = 0, level = 0, quest = 0;
    int found = 0;
    if (read_sector_tile_line(x, y, z)) {
        const char* kh = strstr(g_sector_line, "KeyholeNumber=");
        if (kh) {
            key_hole = (uint16_t)strtoul(kh + 14, 0, 10);
            found = 1;
        }
        const char* dl = strstr(g_sector_line, "DoorLevel=");
        if (dl) {
            level = (uint16_t)strtoul(dl + 10, 0, 10);
            found = 1;
        }
        const char* dq = strstr(g_sector_line, "DoorQuestNumber=");
        if (dq) {
            quest = (uint16_t)strtoul(dq + 16, 0, 10);
            found = 1;
        }
    }
    if (x >= 0 && y >= 0 && (unsigned)z < 16u) {
        DoorInfoCacheEntry* dst = &g_door_info_cache[g_door_info_cache_next & 63u];
        g_door_info_cache_next = (uint8_t)((g_door_info_cache_next + 1u) & 63u);
        dst->x = (uint16_t)x;
        dst->y = (uint16_t)y;
        dst->z = (uint8_t)z;
        dst->found = (uint8_t)found;
        dst->key_hole = key_hole;
        dst->level = level;
        dst->quest = quest;
        dst->valid = 1;
    }
    if (out_key_hole) *out_key_hole = key_hole;
    if (out_level) *out_level = level;
    if (out_quest) *out_quest = quest;
    return found;
}

int world_map_has_coord_rule_at(uint8_t trigger, int x, int y, int z)
{
    if (!g_metadata_loaded || !g_coord_rule_count ||
        x < 0 || y < 0 || (unsigned)z >= 16u) {
        return 0;
    }
    uint8_t uz = (uint8_t)z;
    if (!(g_coord_rule_z_mask & (uint16_t)(1u << uz))) {
        return 0;
    }
    uint16_t ux = (uint16_t)x;
    uint16_t uy = (uint16_t)y;
    uint32_t h = coord_spatial_hash(ux, uy);
    uint32_t b1 = h & 511u;
    uint32_t b2 = (h >> 9) & 511u;
    if (!(g_coord_rule_z_bloom[uz][b1 >> 6] & ((uint64_t)1u << (b1 & 63u))) ||
        !(g_coord_rule_z_bloom[uz][b2 >> 6] & ((uint64_t)1u << (b2 & 63u)))) {
        return 0;
    }
    int lo = (int)g_coord_rule_z_lo[uz];
    int hi = (int)g_coord_rule_z_hi[uz];
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        const MoveUseCoordRule* r = &g_coord_rules[mid];
        int cmp = 0;
        if (r->x != ux) cmp = (int)r->x - (int)ux;
        else if (r->y != uy) cmp = (int)r->y - (int)uy;
        else cmp = (int)r->trigger - (int)trigger;
        if (cmp < 0) lo = mid + 1;
        else hi = mid;
    }
    if (lo < (int)g_coord_rule_count) {
        const MoveUseCoordRule* r = &g_coord_rules[lo];
        if (r->z == uz && r->x == ux && r->y == uy && r->trigger == trigger) {
            return 1;
        }
    }
    return 0;
}

void world_map_fill_sector_step_rules(int sector_x, int sector_y, int z,
                                      uint32_t sep_rows[32], uint32_t col_rows[32])
{
    memset(sep_rows, 0, 32 * sizeof(uint32_t));
    memset(col_rows, 0, 32 * sizeof(uint32_t));
    if (!g_metadata_loaded || !g_coord_rule_count || (unsigned)z >= 16u ||
        sector_x < 0 || sector_y < 0) {
        return;
    }
    uint8_t uz = (uint8_t)z;
    if (!(g_coord_rule_z_mask & (uint16_t)(1u << uz))) {
        return;
    }
    int base_x = sector_x << 5;
    int base_y = sector_y << 5;
    uint16_t min_x = (uint16_t)base_x;
    uint16_t max_x = (uint16_t)(base_x + 31);
    int lo = (int)g_coord_rule_z_lo[uz];
    int hi = (int)g_coord_rule_z_hi[uz];
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if (g_coord_rules[mid].x < min_x) lo = mid + 1;
        else hi = mid;
    }
    for (int i = lo; i < (int)g_coord_rule_z_hi[uz]; ++i) {
        const MoveUseCoordRule* r = &g_coord_rules[i];
        if (r->z != uz || r->x > max_x) break;
        int ry = (int)r->y - base_y;
        if ((unsigned)ry >= 32u) continue;
        uint32_t bit = 1u << ((unsigned)r->x - (unsigned)base_x);
        if (r->trigger == MOVEUSE_TRIGGER_SEPARATION) {
            sep_rows[ry] |= bit;
        } else if (r->trigger == MOVEUSE_TRIGGER_COLLISION) {
            col_rows[ry] |= bit;
        }
    }
}

int world_map_get_coord_rules(uint8_t trigger, int x, int y, int z,
                              uint16_t item_id,
                              char rule_lines[][512], int max_rules)
{
    if (!g_metadata_loaded || !g_coord_rule_count || !rule_lines || max_rules <= 0 ||
        x < 0 || y < 0 || (unsigned)z >= 16u) {
        return 0;
    }
    uint8_t uz = (uint8_t)z;
    if (!(g_coord_rule_z_mask & (uint16_t)(1u << uz))) {
        return 0;
    }
    uint16_t ux = (uint16_t)x;
    uint16_t uy = (uint16_t)y;
    uint32_t h = coord_spatial_hash(ux, uy);
    uint32_t b1 = h & 511u;
    uint32_t b2 = (h >> 9) & 511u;
    if (!(g_coord_rule_z_bloom[uz][b1 >> 6] & ((uint64_t)1u << (b1 & 63u))) ||
        !(g_coord_rule_z_bloom[uz][b2 >> 6] & ((uint64_t)1u << (b2 & 63u)))) {
        return 0;
    }

    /* Binary search for the first rule matching (z, x, y, trigger) */
    int lo = (int)g_coord_rule_z_lo[uz];
    int hi = (int)g_coord_rule_z_hi[uz];
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        const MoveUseCoordRule* r = &g_coord_rules[mid];
        int cmp = 0;
        if (r->x != ux) cmp = (int)r->x - (int)ux;
        else if (r->y != uy) cmp = (int)r->y - (int)uy;
        else cmp = (int)r->trigger - (int)trigger;
        if (cmp < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    /* Fast check: do any rules at (z, x, y, trigger) match item_id? */
    int any_match = 0;
    for (int i = lo; i < (int)g_coord_rule_count; ++i) {
        const MoveUseCoordRule* r = &g_coord_rules[i];
        if (r->z != uz || r->x != ux || r->y != uy || r->trigger != trigger) {
            break;
        }
        if (item_id == 0 || r->obj_type == 0 || r->obj_type == item_id) {
            any_match = 1;
            break;
        }
    }
    if (!any_match) {
        return 0;
    }

    int count = 0;
    FILE* file = 0;
    for (int i = lo; i < (int)g_coord_rule_count && count < max_rules; ++i) {
        const MoveUseCoordRule* r = &g_coord_rules[i];
        if (r->z != uz || r->x != ux || r->y != uy || r->trigger != trigger) {
            break;
        }
        if (item_id != 0 && r->obj_type != 0 && r->obj_type != item_id) {
            continue;
        }
        if (r->offset & 0x80000000u) {
            uint32_t pool_off = r->offset & 0x7FFFFFFFu;
            if (pool_off < g_coord_rule_pool_used) {
                snprintf(rule_lines[count], 512, "%s", g_coord_rule_pool + pool_off);
                ++count;
            }
        } else {
            if (!file) {
                file = fopen(g_moveuse_path, "rb");
                if (!file) break;
            }
            if (fseek(file, (long)r->offset, SEEK_SET) == 0 &&
                fgets(rule_lines[count], 512, file)) {
                rule_lines[count][511] = '\0';
                ++count;
            }
        }
    }
    if (file) {
        fclose(file);
    }
    return count;
}

int world_map_portal_count(void)
{
    return g_map_data ? (int)g_portal_count : 0;
}

void world_map_invalidate_sector_cache(void)
{
    ++g_sector_mutation_epoch;
    if (!g_map_data) return;
    for (int i = 0; i < g_sector_used_count; ++i) {
        g_caches[i].valid = 0;
        g_caches[i].dirty = 0;
    }
    g_sector_used_count = 0;
    memset(&g_map_data->empty_sector, 0, sizeof(g_map_data->empty_sector));
    memset(g_map_data->sector_ages, 0, sizeof(g_map_data->sector_ages));
#if !defined(ESP_PLATFORM)
    memset(g_map_data->sector_grid, 0xFF, sizeof(g_map_data->sector_grid));
#endif
    memset(g_map_data->sector_hash, 0xFF, sizeof(g_map_data->sector_hash));
    memset(g_map_data->sector_no_delta_bits, 0, sizeof(g_map_data->sector_no_delta_bits));
    g_cache_age = 0;
    g_last_sector = 0;
}

int world_map_set_delta_root(const char* state_root)
{
    memset(g_delta_path, 0, sizeof(g_delta_path));
    if (state_root && state_root[0]) {
        if (!path_join(g_delta_path, sizeof(g_delta_path), state_root, "map")) {
            return 0;
        }
        WM_MKDIR(state_root);
        WM_MKDIR(g_delta_path);
    }
    world_map_invalidate_sector_cache();
    refresh_delta_dir_presence();
    return 1;
}

int world_map_coord_rule_count(void)
{
    return g_map_data ? (int)g_coord_rule_count : 0;
}

static int ascii_contains_ci(const char* haystack, const char* needle)
{
    if (!haystack || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (const char* h = haystack; *h; ++h) {
        size_t i = 0;
        while (i < nlen && h[i]) {
            char c1 = h[i];
            char c2 = needle[i];
            if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 - 'A' + 'a');
            if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 - 'A' + 'a');
            if (c1 != c2) break;
            ++i;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

int world_map_search_items(const char* query, uint16_t* out_ids,
                           char out_names[][32], int max_results)
{
    if (!g_metadata_loaded || !query || !query[0] || !out_ids || !out_names || max_results <= 0) {
        return 0;
    }
    FILE* file = fopen(g_objects_path, "rb");
    if (!file) {
        return 0;
    }
    setvbuf(file, (char*)g_comp_buf, _IOFBF, sizeof(g_comp_buf));
    char line[512];
    int type_id = -1;
    int found = 0;
    while (found < max_results && fgets(line, sizeof(line), file)) {
        if (line[0] == 'T' && strncmp(line, "TypeID", 6) == 0) {
            const char* eq = strchr(line + 6, '=');
            type_id = eq ? (int)strtol(eq + 1, 0, 10) : -1;
            continue;
        }
        if (type_id < 100 || type_id >= WORLD_ITEM_TYPE_COUNT) {
            continue;
        }
        if (line[0] == 'N' && strncmp(line, "Name", 4) == 0) {
            const char* q1 = strchr(line + 4, '"');
            const char* q2 = q1 ? strchr(q1 + 1, '"') : 0;
            if (q1 && q2 && q2 > q1 + 1) {
                char name[64];
                size_t len = (size_t)(q2 - (q1 + 1));
                if (len >= sizeof(name)) len = sizeof(name) - 1;
                memcpy(name, q1 + 1, len);
                name[len] = '\0';
                /* Skip pure article prefix "a " or "an " for cleaner display */
                const char* clean = name;
                if (strncmp(clean, "a ", 2) == 0) clean += 2;
                else if (strncmp(clean, "an ", 3) == 0) clean += 3;
                if (ascii_contains_ci(clean, query)) {
                    out_ids[found] = (uint16_t)type_id;
                    snprintf(out_names[found], 32, "%s", clean);
                    ++found;
                }
            }
        }
    }
    fclose(file);
    return found;
}


