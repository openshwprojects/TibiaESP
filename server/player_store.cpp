/*
 * player_store.cpp - see player_store.h
 */
#include "player_store.h"
#include "accounts.h"
#include "inventory.h"
#include "houses.h"
#include "world_map.h"
#include "net.h"
#include "save_queue.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define MKDIR(p) _mkdir(p)
#else
#include <dirent.h>
#include <sys/stat.h>
#define MKDIR(p) mkdir(p, 0777)
#endif

static const char PLAYER_STORE_MAGIC[8] = {'T', 'I', 'B', 'P', 'L', 'Y', '0', '1'};
static const char HOUSE_ITEMS_MAGIC[8]  = {'T', 'I', 'B', 'H', 'S', 'E', '0', '1'};
static const char WORLD_FLOOR_MAGIC[8]  = {'T', 'I', 'B', 'F', 'L', 'R', '0', '1'};
#define PLAYER_STORE_VERSION 6
#define PATH_CAPACITY        512

static char g_players_dir[PATH_CAPACITY] = {0};
static int g_enabled = 0;
static int g_assume_empty = 0;
static uint64_t g_last_house_items_hash = 0;
static int g_house_items_saved_once = 0;
static int g_house_items_load_incomplete = 0;
static uint64_t g_last_world_floor_hash = 0;
static int g_world_floor_saved_once = 0;
static uint64_t g_last_player_save_hash[ACCOUNT_COUNT];
static uint8_t g_player_saved_once[ACCOUNT_COUNT];

/* Keep ordinary belongings recovered from old saves even when a removed
 * test house no longer owns their tile. Only saved item locations qualify. */
struct RestoredFloorPosition {
    uint16_t x, y;
    uint8_t z;
};
static RestoredFloorPosition g_restored_floor_positions[FLOOR_ITEM_CAPACITY];
static uint16_t g_restored_floor_position_count = 0;

static int synthetic_house_door(uint16_t type)
{
    return type == ITEM_HOUSE_DOOR_CLOSED || type == ITEM_HOUSE_DOOR_OPEN;
}

static int restored_floor_position(uint16_t x, uint16_t y, uint8_t z)
{
    for (uint16_t i = 0; i < g_restored_floor_position_count; ++i) {
        const RestoredFloorPosition* position = &g_restored_floor_positions[i];
        if (position->x == x && position->y == y && position->z == z) return 1;
    }
    return 0;
}

static void remember_restored_floor_position(uint16_t x, uint16_t y, uint8_t z)
{
    if (restored_floor_position(x, y, z) ||
        g_restored_floor_position_count >= FLOOR_ITEM_CAPACITY) return;
    RestoredFloorPosition* position =
        &g_restored_floor_positions[g_restored_floor_position_count++];
    position->x = x;
    position->y = y;
    position->z = z;
}

static int make_account_path(char* out, size_t out_cap, uint32_t account_number, const char* ext)
{
    if (!g_players_dir[0]) {
        return 0;
    }
    int n = snprintf(out, out_cap, "%s/%u.%s", g_players_dir, (unsigned)account_number, ext);
    return n > 0 && (size_t)n < out_cap;
}

static int make_character_path(char* out, size_t out_cap, const AccountRecord* acc, const char* ext)
{
    if (!g_players_dir[0] || !acc) {
        return 0;
    }
    const AccountRecord* primary = account_by_number(acc->number);
    int n;
    if (primary && primary->player_index != acc->player_index) {
        n = snprintf(out, out_cap, "%s/%u_%u.%s",
                     g_players_dir, (unsigned)acc->number, (unsigned)acc->player_index, ext);
    } else {
        n = snprintf(out, out_cap, "%s/%u.%s",
                     g_players_dir, (unsigned)acc->number, ext);
    }
    return n > 0 && (size_t)n < out_cap;
}

static int make_path(char* out, size_t out_cap, uint32_t account_number)
{
    return make_account_path(out, out_cap, account_number, "dat");
}

int player_store_init(const char* base_dir)
{
    g_enabled = 0;
    g_assume_empty = 0;
    g_last_house_items_hash = 0;
    g_house_items_saved_once = 0;
    g_house_items_load_incomplete = 0;
    g_last_world_floor_hash = 0;
    g_world_floor_saved_once = 0;
    g_restored_floor_position_count = 0;
    memset(g_last_player_save_hash, 0, sizeof(g_last_player_save_hash));
    memset(g_player_saved_once, 0, sizeof(g_player_saved_once));
    memset(g_players_dir, 0, sizeof(g_players_dir));

    if (!base_dir || !base_dir[0]) {
        return 0;
    }

    int n = snprintf(g_players_dir, sizeof(g_players_dir), "%s/players", base_dir);
    if (n <= 0 || (size_t)n >= sizeof(g_players_dir)) {
        return 0;
    }

    /* Ensure the base and players directories exist */
    MKDIR(base_dir);
    MKDIR(g_players_dir);

    g_enabled = 1;
    return 1;
}

int player_store_enabled(void)
{
    return g_enabled;
}

int player_store_exists(uint32_t account_number)
{
    if (!g_enabled) {
        return 0;
    }
    char path[PATH_CAPACITY];
    if (!make_path(path, sizeof(path), account_number)) {
        return 0;
    }
    FILE* f = fopen(path, "rb");
    if (f) {
        fclose(f);
        return 1;
    }
    return 0;
}

int player_store_delete(uint32_t account_number)
{
    if (!g_enabled) {
        return 0;
    }
    for (uint16_t i = 0; i < ACCOUNT_COUNT; ++i) {
        const AccountRecord* acc = account_by_index(i);
        if (acc && acc->number == account_number) {
            g_last_player_save_hash[i] = 0;
            g_player_saved_once[i] = 0;
        }
    }
    char path[PATH_CAPACITY];
    if (!make_path(path, sizeof(path), account_number)) {
        return 0;
    }
    return remove(path) == 0;
}

void player_store_set_assume_empty(int empty)
{
    g_assume_empty = empty ? 1 : 0;
}

void player_store_wipe_all(void)
{
    save_queue_drain();
    g_restored_floor_position_count = 0;
    g_last_house_items_hash = 0;
    g_house_items_saved_once = 0;
    g_house_items_load_incomplete = 0;
    g_last_world_floor_hash = 0;
    g_world_floor_saved_once = 0;
    memset(g_last_player_save_hash, 0, sizeof(g_last_player_save_hash));
    memset(g_player_saved_once, 0, sizeof(g_player_saved_once));
    if (!g_enabled || !g_players_dir[0]) {
        return;
    }
#ifdef _WIN32
    char pattern[PATH_CAPACITY + 16];
    snprintf(pattern, sizeof(pattern), "%s/*", g_players_dir);
    struct _finddata_t fd;
    intptr_t handle = _findfirst(pattern, &fd);
    if (handle != -1) {
        do {
            if (strcmp(fd.name, ".") == 0 || strcmp(fd.name, "..") == 0) {
                continue;
            }
            const char* dot = strrchr(fd.name, '.');
            if (dot && (strcmp(dot, ".dat") == 0 || strcmp(dot, ".tmp") == 0)) {
                char full[PATH_CAPACITY + 64];
                snprintf(full, sizeof(full), "%s/%s", g_players_dir, fd.name);
                remove(full);
            }
        } while (_findnext(handle, &fd) == 0);
        _findclose(handle);
    }
#else
    DIR* dir = opendir(g_players_dir);
    if (dir) {
        struct dirent* ent;
        while ((ent = readdir(dir)) != 0) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
                continue;
            }
            const char* dot = strrchr(ent->d_name, '.');
            if (dot && (strcmp(dot, ".dat") == 0 || strcmp(dot, ".tmp") == 0)) {
                char full[PATH_CAPACITY + 64];
                snprintf(full, sizeof(full), "%s/%s", g_players_dir, ent->d_name);
                remove(full);
            }
        }
        closedir(dir);
    }
#endif
}

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

/* A full high-level hunting kit can contain roughly 6,000 runes/vials in
 * several hundred backpacks. Its recursive save exceeds the former 16 KiB
 * limit; keep this bounded buffer in PSRAM on the ESP32, off its task stack. */
#define PLAYER_IO_BUF_SIZE 65536

static uint8_t* get_io_buf(void)
{
#if defined(ESP_PLATFORM)
    static uint8_t* s_io_buf = 0;
    if (!s_io_buf) {
        s_io_buf = (uint8_t*)heap_caps_malloc(PLAYER_IO_BUF_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_io_buf) s_io_buf = (uint8_t*)malloc(PLAYER_IO_BUF_SIZE);
    }
    return s_io_buf;
#else
    static uint8_t s_io_buf[PLAYER_IO_BUF_SIZE];
    return s_io_buf;
#endif
}

struct MemWriter {
    uint8_t* buf;
    size_t   pos;
    size_t   cap;
};

struct MemReader {
    const uint8_t* buf;
    size_t         pos;
    size_t         len;
};

static inline int mw_write(MemWriter* mw, const void* src, size_t len)
{
    if (mw->pos + len > mw->cap) {
        return 0;
    }
    memcpy(mw->buf + mw->pos, src, len);
    mw->pos += len;
    return 1;
}

static inline int mr_read(MemReader* mr, void* dst, size_t len)
{
    if (mr->pos + len > mr->len) {
        return 0;
    }
    memcpy(dst, mr->buf + mr->pos, len);
    mr->pos += len;
    return 1;
}

/* Unified recursive in-memory item serializer */
static int serialize_item_mem(MemWriter* mw, const InventoryStore* store, const InventoryItem* item)
{
    if (!item || item->type == 0) {
        uint16_t zero_type = 0;
        return mw_write(mw, &zero_type, sizeof(uint16_t));
    }

    if (!mw_write(mw, &item->type, sizeof(uint16_t))) return 0;
    if (!mw_write(mw, &item->subtype, sizeof(uint8_t))) return 0;
    if (!mw_write(mw, &item->action_id, sizeof(uint16_t))) return 0;

    uint8_t is_container = (item->container < INVENTORY_CONTAINER_COUNT &&
                            store && store->containers[item->container].used) ? 1 : 0;
    if (!mw_write(mw, &is_container, sizeof(uint8_t))) return 0;

    if (is_container) {
        const InventoryContainer* c = &store->containers[item->container];
        uint8_t count = c->size;
        if (!mw_write(mw, &count, sizeof(uint8_t))) return 0;
        for (uint8_t i = 0; i < count; ++i) {
            if (!serialize_item_mem(mw, store, &c->items[i])) {
                return 0;
            }
        }
    }
    return 1;
}

/* Unified recursive in-memory item deserializer */
static int deserialize_item_mem(MemReader* mr, InventoryStore* store, InventoryItem* out_item)
{
    if (!out_item) {
        return 0;
    }
    memset(out_item, 0, sizeof(*out_item));
    out_item->container = INVENTORY_NO_CONTAINER;

    uint16_t type = 0;
    if (!mr_read(mr, &type, sizeof(uint16_t))) return 0;
    if (type == 0) {
        return 1;
    }

    uint8_t subtype = 0;
    uint16_t action_id = 0;
    uint8_t is_container = 0;
    if (!mr_read(mr, &subtype, sizeof(uint8_t))) return 0;
    if (!mr_read(mr, &action_id, sizeof(uint16_t))) return 0;
    if (!mr_read(mr, &is_container, sizeof(uint8_t))) return 0;

    out_item->type = type;
    out_item->subtype = subtype;
    out_item->action_id = action_id;

    if (is_container) {
        uint8_t count = 0;
        if (!mr_read(mr, &count, sizeof(uint8_t))) return 0;
        if (count > INVENTORY_CONTAINER_MAX) return 0;
        InventoryItem contents[INVENTORY_CONTAINER_MAX];
        memset(contents, 0, sizeof(contents));
        for (uint8_t i = 0; i < count; ++i) {
            if (!deserialize_item_mem(mr, store, &contents[i])) {
                return 0;
            }
        }
        if (!inventory_make_container(store, type, contents, count, out_item)) {
            return 0;
        }
        out_item->subtype = subtype;
        out_item->action_id = action_id;
    } else {
        if (!inventory_make_item(type, subtype, out_item)) return 0;
        /* Rune charges are server-side subtype data on plain client items.
         * inventory_make_item intentionally clears plain item subtypes. */
        if (type >= 3148 && type <= 3203) out_item->subtype = subtype;
        out_item->action_id = action_id;
    }
    /* Old save versions record the item's active type but no remaining
     * lifetime. Resume active lights/other Expire stages with a fresh
     * catalogue duration instead of leaving them permanently un-timed. */
    inventory_start_decay(out_item, net_now_ms());
    return 1;
}

static inline uint64_t fnv1a_init(void)
{
    return (static_cast<uint64_t>(0xCBF29CE4u) << 32) | 0x84222325u;
}

static inline uint64_t fnv1a_step(uint64_t h, uint32_t v)
{
    const uint64_t prime = (static_cast<uint64_t>(0x00000100u) << 32) | 0x000001B3u;
    return (h ^ v) * prime;
}

static inline uint64_t fnv1a_bytes(const uint8_t* data, size_t len)
{
    uint64_t h = fnv1a_init();
    const uint64_t prime = (static_cast<uint64_t>(0x00000100u) << 32) | 0x000001B3u;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= prime;
    }
    return h;
}

int player_store_save(GameWorld* world, uint16_t player_index)
{
    if (!world || player_index >= ACCOUNT_COUNT) {
        return 0;
    }
    CharacterRuntimeState* ch = &world->characters[player_index];
    if (!ch->initialized) {
        return 0;
    }
    const AccountRecord* acc = account_by_index(player_index);
    if (!acc) {
        return 0;
    }

    char final_path[PATH_CAPACITY];
    if (!make_character_path(final_path, sizeof(final_path), acc, "dat")) {
        return 0;
    }

    uint8_t* io_buf = get_io_buf();
    if (!io_buf) return 0;
    MemWriter mw;
    mw.buf = io_buf;
    mw.pos = 0;
    mw.cap = PLAYER_IO_BUF_SIZE;

    /* 1. Header (64 bytes) */
    uint32_t version = PLAYER_STORE_VERSION;
    uint32_t acc_num = acc->number;
    char char_name[32];
    memset(char_name, 0, sizeof(char_name));
    snprintf(char_name, sizeof(char_name), "%s", acc->character);

    if (!mw_write(&mw, PLAYER_STORE_MAGIC, 8)) return 0;
    if (!mw_write(&mw, &version, 4)) return 0;
    if (!mw_write(&mw, &acc_num, 4)) return 0;
    if (!mw_write(&mw, char_name, 32)) return 0;

    /* 2. Position & Core Attributes */
    if (!mw_write(&mw, &ch->x, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->y, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->z, sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, &ch->dir, sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, &ch->health, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->max_health, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->mana, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->max_mana, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->experience, sizeof(uint32_t))) return 0;
    if (!mw_write(&mw, &ch->level, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->level_percent, sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, &ch->vocation, sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, &ch->looktype, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->temple_x, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->temple_y, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->temple_z, sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, &ch->food_seconds, sizeof(uint16_t))) return 0;
    if (!mw_write(&mw, &ch->food_regen_progress, sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, &ch->respawn_pending, sizeof(uint8_t))) return 0;

    /* 3. Skills (7 skills) */
    if (!mw_write(&mw, ch->skills, 7 * sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, ch->skill_tries, 7 * sizeof(uint32_t))) return 0;
    if (!mw_write(&mw, ch->skill_percents, 7 * sizeof(uint8_t))) return 0;

    /* 4. Quests (32 bytes) */
    if (!mw_write(&mw, ch->quests_completed, 32 * sizeof(uint8_t))) return 0;

    /* 5. Inventory Slots 1..10 */
    for (int slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        const InventoryItem* it = &ch->inventory.slots[slot];
        if (!serialize_item_mem(&mw, &world->inventory_store, it)) {
            return 0;
        }
    }

    /* 6. Depot Chest */
    {
        uint8_t has_depot = 0;
        if (ch->depot_container_id < INVENTORY_CONTAINER_COUNT &&
            world->inventory_store.containers[ch->depot_container_id].used) {
            has_depot = 1;
        }
        if (!mw_write(&mw, &has_depot, sizeof(uint8_t))) return 0;
        if (has_depot) {
            const InventoryContainer* dc = &world->inventory_store.containers[ch->depot_container_id];
            uint8_t dsize = dc->size;
            if (!mw_write(&mw, &dsize, sizeof(uint8_t))) return 0;
            for (uint8_t i = 0; i < dsize; ++i) {
                if (!serialize_item_mem(&mw, &world->inventory_store, &dc->items[i])) {
                    return 0;
                }
            }
        }
    }

    /* 7. PvP & Skull State & Blessings */
    if (!mw_write(&mw, &ch->skull, sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, &ch->skull_deadline_ms, sizeof(uint32_t))) return 0;
    if (!mw_write(&mw, &ch->unjustified_kills, sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, &ch->blessings, sizeof(uint8_t))) return 0;

    /* 8. VIP List */
    if (!mw_write(&mw, &ch->vip_count, sizeof(uint8_t))) return 0;
    for (uint8_t i = 0; i < ch->vip_count && i < MAX_VIP_ENTRIES; ++i) {
        if (!mw_write(&mw, &ch->vip_entries[i].creature_id, sizeof(uint32_t))) return 0;
        if (!mw_write(&mw, ch->vip_entries[i].name, 32)) return 0;
    }

    /* 9. Bank Balance (v3+) */
    if (!mw_write(&mw, &ch->bank_balance, sizeof(uint32_t))) return 0;

    /* 10. Extended Quests, Spells Known, and Guild State (v4+) */
    if (!mw_write(&mw, ch->quests_completed + 32, 32 * sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, ch->spells_known, 16 * sizeof(uint8_t))) return 0;
    if (!mw_write(&mw, ch->guild_name, 32)) return 0;
    if (!mw_write(&mw, ch->guild_rank, 32)) return 0;
    if (!mw_write(&mw, ch->guild_nick, 32)) return 0;

    /* 11. Player Nationality (v5+: pl/br/esp/en/swe) */
    if (!mw_write(&mw, &ch->nationality, sizeof(uint8_t))) return 0;

    /* 12. Multi-stage Quest Progress (v6+; skull_deadline_ms is remaining ms) */
    if (!mw_write(&mw, ch->quest_stage_ids, sizeof(ch->quest_stage_ids))) return 0;
    if (!mw_write(&mw, ch->quest_stage_vals, sizeof(ch->quest_stage_vals))) return 0;

    const uint64_t cur_hash = fnv1a_bytes(mw.buf, mw.pos);
    if (g_player_saved_once[player_index] && g_last_player_save_hash[player_index] == cur_hash) {
        return 1;
    }
    if (!save_queue_write(final_path, mw.buf, mw.pos)) {
        return 0;
    }
    g_assume_empty = 0;
    g_last_player_save_hash[player_index] = cur_hash;
    g_player_saved_once[player_index] = 1;
    return 1;
}

/* Open a save for reading after pending background writes have landed; a
 * save interrupted between its rename steps is still found as ".tmp". */
static FILE* open_save_for_reading(const char* path)
{
    save_queue_drain();
    FILE* f = fopen(path, "rb");
    if (!f) {
        char tmp[PATH_CAPACITY + 8];
        snprintf(tmp, sizeof(tmp), "%s.tmp", path);
        f = fopen(tmp, "rb");
    }
    return f;
}

int player_store_load(GameWorld* world, uint16_t player_index)
{
    if (!world || player_index >= ACCOUNT_COUNT) {
        return 0;
    }
    g_last_player_save_hash[player_index] = 0;
    g_player_saved_once[player_index] = 0;
    if (g_assume_empty) {
        return 0;
    }
    const AccountRecord* acc = account_by_index(player_index);
    if (!acc) {
        return 0;
    }

    CharacterRuntimeState* ch = &world->characters[player_index];
    char path[PATH_CAPACITY];
    if (!make_character_path(path, sizeof(path), acc, "dat")) {
        return 0;
    }

    uint8_t* io_buf = get_io_buf();
    if (!io_buf) return 0;

    FILE* f = open_save_for_reading(path);
    if (!f) {
        return 0;
    }
    size_t nread = fread(io_buf, 1, PLAYER_IO_BUF_SIZE, f);
    fclose(f);
    if (nread < 48) {
        return 0;
    }

    MemReader mr;
    mr.buf = io_buf;
    mr.pos = 0;
    mr.len = nread;

    /* 1. Header Validation */
    char magic[8];
    uint32_t version = 0, acc_num = 0;
    char char_name[32];

    if (!mr_read(&mr, magic, 8) || memcmp(magic, PLAYER_STORE_MAGIC, 8) != 0) return 0;
    if (!mr_read(&mr, &version, 4) || (version < 1 || version > PLAYER_STORE_VERSION)) return 0;
    if (!mr_read(&mr, &acc_num, 4) || acc_num != acc->number) return 0;
    if (!mr_read(&mr, char_name, 32)) return 0;

    memset(ch, 0, sizeof(*ch));

    /* 2. Position & Core Attributes */
    if (!mr_read(&mr, &ch->x, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->y, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->z, sizeof(uint8_t))) return 0;
    if (!mr_read(&mr, &ch->dir, sizeof(uint8_t))) return 0;
    if (!mr_read(&mr, &ch->health, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->max_health, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->mana, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->max_mana, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->experience, sizeof(uint32_t))) return 0;
    if (!mr_read(&mr, &ch->level, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->level_percent, sizeof(uint8_t))) return 0;
    if (!mr_read(&mr, &ch->vocation, sizeof(uint8_t))) return 0;
    if (!mr_read(&mr, &ch->looktype, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->temple_x, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->temple_y, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->temple_z, sizeof(uint8_t))) return 0;
    if (!mr_read(&mr, &ch->food_seconds, sizeof(uint16_t))) return 0;
    if (!mr_read(&mr, &ch->food_regen_progress, sizeof(uint8_t))) return 0;
    if (!mr_read(&mr, &ch->respawn_pending, sizeof(uint8_t))) return 0;

    /* 3. Skills */
    if (!mr_read(&mr, ch->skills, 7 * sizeof(uint8_t))) return 0;
    if (!mr_read(&mr, ch->skill_tries, 7 * sizeof(uint32_t))) return 0;
    if (!mr_read(&mr, ch->skill_percents, 7 * sizeof(uint8_t))) return 0;

    /* 4. Quests */
    if (!mr_read(&mr, ch->quests_completed, 32 * sizeof(uint8_t))) return 0;

    /* 5. Inventory Initialization & Slots */
    /* Load into an empty inventory. Creating the starter kit here would
     * orphan its two containers when saved slots replace them below. */
    ch->inventory.store = &world->inventory_store;
    for (int slot = 0; slot <= INVENTORY_LAST_SLOT; ++slot)
        ch->inventory.slots[slot].container = INVENTORY_NO_CONTAINER;
    for (int window = 0; window < INVENTORY_WINDOW_COUNT; ++window) {
        ch->inventory.open[window] = INVENTORY_NO_CONTAINER;
        ch->inventory.open_anchor[window] = INVENTORY_NO_CONTAINER;
    }
    for (int slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        if (!deserialize_item_mem(&mr, &world->inventory_store, &ch->inventory.slots[slot])) {
            return 0;
        }
    }

    /* 6. Depot Chest & Locker */
    {
        uint8_t has_depot = 0;
        if (!mr_read(&mr, &has_depot, sizeof(uint8_t))) return 0;
        uint8_t dsize = 0;
        InventoryItem dcontents[INVENTORY_CONTAINER_MAX];
        memset(dcontents, 0, sizeof(dcontents));
        if (has_depot) {
            if (!mr_read(&mr, &dsize, sizeof(uint8_t))) return 0;
            if (dsize > INVENTORY_CONTAINER_MAX) dsize = INVENTORY_CONTAINER_MAX;
            for (uint8_t i = 0; i < dsize; ++i) {
                if (!deserialize_item_mem(&mr, &world->inventory_store, &dcontents[i])) {
                    return 0;
                }
            }
        }
        InventoryItem depot_chest;
        if (inventory_make_container(&world->inventory_store, 3502, has_depot ? dcontents : 0, dsize, &depot_chest)) {
            ch->depot_container_id = depot_chest.container;
            InventoryItem locker;
            if (inventory_make_container(&world->inventory_store, 3497, &depot_chest, 1, &locker)) {
                ch->locker_container_id = locker.container;
            }
        }
    }

    /* 7. PvP & Skull State (backward-compatible) */
    ch->skull = SKULL_NONE;
    ch->skull_deadline_ms = 0;
    ch->unjustified_kills = 0;
    ch->blessings = 0;
    ch->vip_count = 0;
    ch->bank_balance = 0;
    ch->nationality = default_player_nationality(player_index);
    memset(ch->vip_entries, 0, sizeof(ch->vip_entries));

    if (mr_read(&mr, &ch->skull, sizeof(uint8_t))) {
        if (mr_read(&mr, &ch->skull_deadline_ms, sizeof(uint32_t)) &&
            mr_read(&mr, &ch->unjustified_kills, sizeof(uint8_t))) {
            if (version >= 2) {
                uint8_t bl = 0;
                if (mr_read(&mr, &bl, sizeof(uint8_t))) {
                    ch->blessings = bl;
                }
            }
            uint8_t vcount = 0;
            if (mr_read(&mr, &vcount, sizeof(uint8_t))) {
                if (vcount > MAX_VIP_ENTRIES) vcount = MAX_VIP_ENTRIES;
                ch->vip_count = vcount;
                for (uint8_t i = 0; i < vcount; ++i) {
                    if (!mr_read(&mr, &ch->vip_entries[i].creature_id, sizeof(uint32_t)) ||
                        !mr_read(&mr, ch->vip_entries[i].name, 32)) {
                        ch->vip_count = i;
                        break;
                    }
                }
            }
            if (version >= 3) {
                uint32_t bal = 0;
                if (mr_read(&mr, &bal, sizeof(uint32_t))) {
                    ch->bank_balance = bal;
                }
            }
            if (version >= 4) {
                mr_read(&mr, ch->quests_completed + 32, 32 * sizeof(uint8_t));
                mr_read(&mr, ch->spells_known, 16 * sizeof(uint8_t));
                mr_read(&mr, ch->guild_name, 32);
                mr_read(&mr, ch->guild_rank, 32);
                mr_read(&mr, ch->guild_nick, 32);
                ch->guild_name[31] = '\0';
                ch->guild_rank[31] = '\0';
                ch->guild_nick[31] = '\0';
            }
            if (version >= 5) {
                uint8_t nat = 0;
                if (mr_read(&mr, &nat, sizeof(uint8_t)) && nat < AI_NAT_COUNT) {
                    ch->nationality = nat;
                }
            }
            if (version >= 6) {
                mr_read(&mr, ch->quest_stage_ids, sizeof(ch->quest_stage_ids));
                mr_read(&mr, ch->quest_stage_vals, sizeof(ch->quest_stage_vals));
            } else if (ch->skull == SKULL_WHITE && ch->skull_deadline_ms > 15u * 60u * 1000u) {
                ch->skull_deadline_ms = 15u * 60u * 1000u;
            }
        }
    }

    ch->initialized = 1;
    ch->inventory_ready = 1;
    if (version == PLAYER_STORE_VERSION) {
        g_last_player_save_hash[player_index] = fnv1a_bytes(io_buf, mr.pos);
        g_player_saved_once[player_index] = 1;
    }
    return 1;
}

static uint64_t hash_house_item(uint64_t h, const InventoryStore* store, const InventoryItem* item)
{
    if (!item || item->type == 0) {
        return fnv1a_step(h, 0u);
    }
    h = fnv1a_step(h, item->type);
    h = fnv1a_step(h, item->subtype);
    h = fnv1a_step(h, item->action_id);
    if (item->container < INVENTORY_CONTAINER_COUNT && store && store->containers[item->container].used) {
        const InventoryContainer* c = &store->containers[item->container];
        h = fnv1a_step(h, c->size);
        for (uint8_t i = 0; i < c->size; ++i) {
            h = hash_house_item(h, store, &c->items[i]);
        }
    }
    return h;
}

int player_store_save_house_items(GameWorld* world)
{
    if (!world || !g_enabled || !g_players_dir[0]) {
        return 0;
    }
    /* Preserve the source file if any saved item could not be recovered.
     * A later successful load clears this guard. */
    if (g_house_items_load_incomplete) return 0;
    static uint16_t match_indices[FLOOR_ITEM_CAPACITY];
    uint16_t house_item_count = 0;
    uint64_t cur_hash = fnv1a_init();
    for (uint16_t i = 0; i < world->floor_count; ++i) {
        const FloorItem* fi = &world->floor_items[i];
        if (fi->item.type != 0 &&
            (!synthetic_house_door(fi->item.type) ||
             house_find_by_door(fi->x, fi->y, fi->z, 0) != 0) &&
            (house_find_by_tile(fi->x, fi->y, fi->z) != 0 ||
             restored_floor_position(fi->x, fi->y, fi->z))) {
            match_indices[house_item_count++] = i;
            cur_hash = fnv1a_step(cur_hash, fi->x);
            cur_hash = fnv1a_step(cur_hash, fi->y);
            cur_hash = fnv1a_step(cur_hash, fi->z);
            cur_hash = hash_house_item(cur_hash, &world->inventory_store, &fi->item);
        }
    }
    if (g_house_items_saved_once && cur_hash == g_last_house_items_hash) {
        return 1;
    }

    char final_path[PATH_CAPACITY];
    int n = snprintf(final_path, sizeof(final_path), "%s/house_items.dat", g_players_dir);
    if (n <= 0 || (size_t)n >= sizeof(final_path)) {
        return 0;
    }

    uint8_t* io_buf = get_io_buf();
    if (!io_buf) return 0;
    MemWriter mw;
    mw.buf = io_buf;
    mw.pos = 0;
    mw.cap = PLAYER_IO_BUF_SIZE;

    if (!mw_write(&mw, HOUSE_ITEMS_MAGIC, 8)) return 0;
    if (!mw_write(&mw, &house_item_count, sizeof(uint16_t))) return 0;

    for (uint16_t m = 0; m < house_item_count; ++m) {
        const FloorItem* fi = &world->floor_items[match_indices[m]];
        if (!mw_write(&mw, &fi->x, sizeof(uint16_t))) return 0;
        if (!mw_write(&mw, &fi->y, sizeof(uint16_t))) return 0;
        if (!mw_write(&mw, &fi->z, sizeof(uint8_t))) return 0;
        if (!serialize_item_mem(&mw, &world->inventory_store, &fi->item)) return 0;
    }

    if (!save_queue_write(final_path, mw.buf, mw.pos)) {
        return 0;
    }
    g_last_house_items_hash = cur_hash;
    g_house_items_saved_once = 1;
    return 1;
}

int player_store_load_house_items(GameWorld* world)
{
    if (!world || !g_enabled || !g_players_dir[0]) {
        return 0;
    }
    g_restored_floor_position_count = 0;
    g_house_items_saved_once = 0;
    g_house_items_load_incomplete = 0;
    char path[PATH_CAPACITY];
    int n = snprintf(path, sizeof(path), "%s/house_items.dat", g_players_dir);
    if (n <= 0 || (size_t)n >= sizeof(path)) {
        return 0;
    }

    uint8_t* io_buf = get_io_buf();
    if (!io_buf) return 0;

    FILE* f = open_save_for_reading(path);
    if (!f) {
        return 0;
    }
    g_house_items_load_incomplete = 1;
    size_t nread = fread(io_buf, 1, PLAYER_IO_BUF_SIZE, f);
    fclose(f);
    if (nread < 10) {
        return 0;
    }

    MemReader mr;
    mr.buf = io_buf;
    mr.pos = 0;
    mr.len = nread;

    char magic[8];
    uint16_t count = 0;
    if (!mr_read(&mr, magic, 8) || memcmp(magic, HOUSE_ITEMS_MAGIC, 8) != 0 ||
        !mr_read(&mr, &count, sizeof(uint16_t))) {
        return 0;
    }

    uint64_t cur_hash = fnv1a_init();
    int loaded = 0;
    int complete = 1;
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t x = 0, y = 0;
        uint8_t z = 0;
        InventoryItem item;
        if (!mr_read(&mr, &x, sizeof(uint16_t)) ||
            !mr_read(&mr, &y, sizeof(uint16_t)) ||
            !mr_read(&mr, &z, sizeof(uint8_t)) ||
            !deserialize_item_mem(&mr, &world->inventory_store, &item)) {
            complete = 0;
            break;
        }
        const int house_door = synthetic_house_door(item.type);
        if (house_door && !house_find_by_door(x, y, z, 0)) {
            inventory_release_item(&world->inventory_store, &item);
            continue;
        }
        FloorItem* fi = 0;
        if (house_door) {
            /* Startup already creates fixture doors. Saved open/closed
             * states replace that overlay, and repeated old records merge. */
            for (uint16_t existing = 0; existing < world->floor_count; ++existing) {
                FloorItem* candidate = &world->floor_items[existing];
                if (candidate->x == x && candidate->y == y && candidate->z == z &&
                    synthetic_house_door(candidate->item.type)) {
                    fi = candidate;
                    inventory_release_item(&world->inventory_store, &fi->item);
                    break;
                }
            }
        }
        if (item.type != 0 && (fi || world->floor_count < FLOOR_ITEM_CAPACITY)) {
            if (!fi) fi = &world->floor_items[world->floor_count++];
            fi->x = x;
            fi->y = y;
            fi->z = z;
            fi->item = item;
            cur_hash = fnv1a_step(cur_hash, x);
            cur_hash = fnv1a_step(cur_hash, y);
            cur_hash = fnv1a_step(cur_hash, z);
            cur_hash = hash_house_item(cur_hash, &world->inventory_store, &item);
            if (!house_door && !house_find_by_tile(x, y, z))
                remember_restored_floor_position(x, y, z);
            ++loaded;
        } else {
            if (item.type != 0) complete = 0;
            inventory_release_item(&world->inventory_store, &item);
        }
    }

    g_last_house_items_hash = cur_hash;
    g_house_items_load_incomplete = !complete;
    /* Rewrite the first autosave after loading, even when filtering leaves
     * an empty world, so stale doors and duplicate records leave the save. */
    g_house_items_saved_once = 0;
    return loaded;
}

static int is_persistable_loose_floor_item(const FloorItem* fi)
{
    if (!fi || fi->item.type == 0) return 0;
    if (synthetic_house_door(fi->item.type)) return 0;
    if (fi->item.type >= 2118u && fi->item.type <= 2130u) return 0; /* temporary magic fields */
    if (world_map_catalog_ready() && world_map_item_is_corpse(fi->item.type)) return 0;
    if (house_find_by_tile(fi->x, fi->y, fi->z) != 0) return 0;
    if (restored_floor_position(fi->x, fi->y, fi->z)) return 0;
    return 1;
}

int player_store_save_world_floor(GameWorld* world)
{
    if (!world || !g_enabled || !g_players_dir[0]) {
        return 0;
    }
    static uint16_t match_indices[FLOOR_ITEM_CAPACITY];
    uint16_t loose_count = 0;
    uint64_t cur_hash = fnv1a_init();
    for (uint16_t i = 0; i < world->floor_count; ++i) {
        const FloorItem* fi = &world->floor_items[i];
        if (is_persistable_loose_floor_item(fi)) {
            match_indices[loose_count++] = i;
            cur_hash = fnv1a_step(cur_hash, fi->x);
            cur_hash = fnv1a_step(cur_hash, fi->y);
            cur_hash = fnv1a_step(cur_hash, fi->z);
            cur_hash = hash_house_item(cur_hash, &world->inventory_store, &fi->item);
        }
    }
    if (g_world_floor_saved_once && cur_hash == g_last_world_floor_hash) {
        return 1;
    }

    char final_path[PATH_CAPACITY];
    int n = snprintf(final_path, sizeof(final_path), "%s/world_floor.dat", g_players_dir);
    if (n <= 0 || (size_t)n >= sizeof(final_path)) {
        return 0;
    }

    uint8_t* io_buf = get_io_buf();
    if (!io_buf) return 0;
    MemWriter mw;
    mw.buf = io_buf;
    mw.pos = 0;
    mw.cap = PLAYER_IO_BUF_SIZE;

    if (!mw_write(&mw, WORLD_FLOOR_MAGIC, 8)) return 0;
    if (!mw_write(&mw, &loose_count, sizeof(uint16_t))) return 0;

    for (uint16_t m = 0; m < loose_count; ++m) {
        const FloorItem* fi = &world->floor_items[match_indices[m]];
        if (!mw_write(&mw, &fi->x, sizeof(uint16_t))) return 0;
        if (!mw_write(&mw, &fi->y, sizeof(uint16_t))) return 0;
        if (!mw_write(&mw, &fi->z, sizeof(uint8_t))) return 0;
        if (!serialize_item_mem(&mw, &world->inventory_store, &fi->item)) return 0;
    }

    if (!save_queue_write(final_path, mw.buf, mw.pos)) {
        return 0;
    }
    g_last_world_floor_hash = cur_hash;
    g_world_floor_saved_once = 1;
    return 1;
}

int player_store_load_world_floor(GameWorld* world)
{
    if (!world || !g_enabled || !g_players_dir[0]) {
        return 0;
    }
    g_world_floor_saved_once = 0;
    char path[PATH_CAPACITY];
    int n = snprintf(path, sizeof(path), "%s/world_floor.dat", g_players_dir);
    if (n <= 0 || (size_t)n >= sizeof(path)) {
        return 0;
    }

    uint8_t* io_buf = get_io_buf();
    if (!io_buf) return 0;

    FILE* f = open_save_for_reading(path);
    if (!f) {
        return 0;
    }
    size_t nread = fread(io_buf, 1, PLAYER_IO_BUF_SIZE, f);
    fclose(f);
    if (nread < 10) {
        return 0;
    }

    MemReader mr;
    mr.buf = io_buf;
    mr.pos = 0;
    mr.len = nread;

    char magic[8];
    uint16_t count = 0;
    if (!mr_read(&mr, magic, 8) || memcmp(magic, WORLD_FLOOR_MAGIC, 8) != 0 ||
        !mr_read(&mr, &count, sizeof(uint16_t))) {
        return 0;
    }

    uint64_t cur_hash = fnv1a_init();
    int loaded = 0;
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t x = 0, y = 0;
        uint8_t z = 0;
        InventoryItem item;
        if (!mr_read(&mr, &x, sizeof(uint16_t)) ||
            !mr_read(&mr, &y, sizeof(uint16_t)) ||
            !mr_read(&mr, &z, sizeof(uint8_t)) ||
            !deserialize_item_mem(&mr, &world->inventory_store, &item)) {
            break;
        }
        if (item.type != 0 && world->floor_count < FLOOR_ITEM_CAPACITY &&
            !synthetic_house_door(item.type) &&
            house_find_by_tile(x, y, z) == 0) {
            FloorItem* fi = &world->floor_items[world->floor_count++];
            fi->x = x;
            fi->y = y;
            fi->z = z;
            fi->item = item;
            cur_hash = fnv1a_step(cur_hash, x);
            cur_hash = fnv1a_step(cur_hash, y);
            cur_hash = fnv1a_step(cur_hash, z);
            cur_hash = hash_house_item(cur_hash, &world->inventory_store, &item);
            ++loaded;
        } else {
            inventory_release_item(&world->inventory_store, &item);
        }
    }
    g_last_world_floor_hash = cur_hash;
    g_world_floor_saved_once = 1;
    return loaded;
}

int player_store_save_all(GameWorld* world)
{
    if (!world) {
        return 0;
    }
    int saved_count = 0;
    for (uint16_t i = 0; i < ACCOUNT_COUNT; ++i) {
        if (world->characters[i].initialized) {
            if (player_store_save(world, i)) {
                ++saved_count;
            }
        }
    }
    player_store_save_house_items(world);
    return saved_count;
}

int player_store_deliver_depot_item(GameWorld* world, uint32_t account_number, const InventoryItem* item)
{
    if (!world || !item || !g_enabled) {
        return 0;
    }
    const AccountRecord* acc = account_by_number(account_number);
    if (!acc || acc->player_index >= ACCOUNT_COUNT) {
        return 0;
    }
    uint16_t pidx = acc->player_index;
    CharacterRuntimeState* ch = &world->characters[pidx];
    if (!ch->initialized) {
        if (!initialize_character(world, pidx)) {
            return 0;
        }
    }
    if (ch->depot_container_id >= INVENTORY_CONTAINER_COUNT ||
        !world->inventory_store.containers[ch->depot_container_id].used) {
        return 0;
    }
    InventoryContainer* dc = &world->inventory_store.containers[ch->depot_container_id];
    if (dc->size >= INVENTORY_CONTAINER_MAX) {
        return 0; /* Depot is full */
    }
    dc->items[dc->size++] = *item;
    return player_store_save(world, pidx);
}
