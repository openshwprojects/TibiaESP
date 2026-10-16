/*
 * player_store.cpp - see player_store.h
 */
#include "player_store.h"
#include "accounts.h"
#include "inventory.h"
#include "houses.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir(p, 0777)
#endif

static const char PLAYER_STORE_MAGIC[8] = {'T', 'I', 'B', 'P', 'L', 'Y', '0', '1'};
static const char HOUSE_ITEMS_MAGIC[8]  = {'T', 'I', 'B', 'H', 'S', 'E', '0', '1'};
#define PLAYER_STORE_VERSION 4
#define PATH_CAPACITY        512

static char g_players_dir[PATH_CAPACITY] = {0};
static int g_enabled = 0;
static uint64_t g_last_house_items_hash = 0;
static int g_house_items_saved_once = 0;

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
    g_last_house_items_hash = 0;
    g_house_items_saved_once = 0;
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
    char path[PATH_CAPACITY];
    if (!make_path(path, sizeof(path), account_number)) {
        return 0;
    }
    return remove(path) == 0;
}

/* Recursive item serializer */
static int serialize_item(FILE* f, const InventoryStore* store, const InventoryItem* item)
{
    if (!item || item->type == 0) {
        uint16_t zero_type = 0;
        return fwrite(&zero_type, sizeof(uint16_t), 1, f) == 1;
    }

    if (fwrite(&item->type, sizeof(uint16_t), 1, f) != 1) return 0;
    if (fwrite(&item->subtype, sizeof(uint8_t), 1, f) != 1) return 0;
    if (fwrite(&item->action_id, sizeof(uint16_t), 1, f) != 1) return 0;

    uint8_t is_container = (item->container < INVENTORY_CONTAINER_COUNT &&
                           store && store->containers[item->container].used) ? 1 : 0;
    if (fwrite(&is_container, sizeof(uint8_t), 1, f) != 1) return 0;

    if (is_container) {
        const InventoryContainer* c = &store->containers[item->container];
        uint8_t count = c->size;
        if (fwrite(&count, sizeof(uint8_t), 1, f) != 1) return 0;
        for (uint8_t i = 0; i < count; ++i) {
            if (!serialize_item(f, store, &c->items[i])) {
                return 0;
            }
        }
    }
    return 1;
}

/* Recursive item deserializer */
static int deserialize_item(FILE* f, InventoryStore* store, InventoryItem* out_item)
{
    if (!out_item) {
        return 0;
    }
    memset(out_item, 0, sizeof(*out_item));
    out_item->container = INVENTORY_NO_CONTAINER;

    uint16_t type = 0;
    if (fread(&type, sizeof(uint16_t), 1, f) != 1) return 0;
    if (type == 0) {
        return 1;
    }

    uint8_t subtype = 0;
    uint16_t action_id = 0;
    uint8_t is_container = 0;
    if (fread(&subtype, sizeof(uint8_t), 1, f) != 1) return 0;
    if (fread(&action_id, sizeof(uint16_t), 1, f) != 1) return 0;
    if (fread(&is_container, sizeof(uint8_t), 1, f) != 1) return 0;

    out_item->type = type;
    out_item->subtype = subtype;
    out_item->action_id = action_id;

    if (is_container) {
        uint8_t count = 0;
        if (fread(&count, sizeof(uint8_t), 1, f) != 1) return 0;
        if (count > INVENTORY_CONTAINER_MAX) {
            count = INVENTORY_CONTAINER_MAX;
        }
        InventoryItem contents[INVENTORY_CONTAINER_MAX];
        memset(contents, 0, sizeof(contents));
        for (uint8_t i = 0; i < count; ++i) {
            if (!deserialize_item(f, store, &contents[i])) {
                return 0;
            }
        }
        if (!inventory_make_container(store, type, contents, count, out_item)) {
            return 0;
        }
        out_item->subtype = subtype;
        out_item->action_id = action_id;
    } else {
        inventory_make_item(type, subtype, out_item);
        out_item->action_id = action_id;
    }
    return 1;
}

struct MemWriter {
    uint8_t* buf;
    size_t   pos;
    size_t   cap;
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

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

int player_store_save(GameWorld* world, uint8_t player_index)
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

#if defined(ESP_PLATFORM)
    static uint8_t* s_save_buf = 0;
    if (!s_save_buf) {
        s_save_buf = (uint8_t*)heap_caps_malloc(16384, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_save_buf) s_save_buf = (uint8_t*)malloc(16384);
        if (!s_save_buf) return 0;
    }
#else
    static uint8_t s_save_buf[16384];
#endif
    MemWriter mw;
    mw.buf = s_save_buf;
    mw.pos = 0;
    mw.cap = 16384;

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

    FILE* f = fopen(final_path, "wb");
    if (!f) {
        return 0;
    }
    int ok = (fwrite(mw.buf, 1, mw.pos, f) == mw.pos);
    fclose(f);
    return ok;
}

int player_store_load(GameWorld* world, uint8_t player_index)
{
    if (!world || player_index >= ACCOUNT_COUNT) {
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

    FILE* f = fopen(path, "rb");
    if (!f) {
        return 0;
    }

    /* 1. Header Validation */
    char magic[8];
    uint32_t version = 0, acc_num = 0;
    char char_name[32];

    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, PLAYER_STORE_MAGIC, 8) != 0) goto fail;
    if (fread(&version, 4, 1, f) != 1 || (version < 1 || version > PLAYER_STORE_VERSION)) goto fail;
    if (fread(&acc_num, 4, 1, f) != 1 || acc_num != acc->number) goto fail;
    if (fread(char_name, 1, 32, f) != 32) goto fail;

    memset(ch, 0, sizeof(*ch));

    /* 2. Position & Core Attributes */
    if (fread(&ch->x, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->y, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->z, sizeof(uint8_t), 1, f) != 1) goto fail;
    if (fread(&ch->dir, sizeof(uint8_t), 1, f) != 1) goto fail;
    if (fread(&ch->health, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->max_health, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->mana, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->max_mana, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->experience, sizeof(uint32_t), 1, f) != 1) goto fail;
    if (fread(&ch->level, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->level_percent, sizeof(uint8_t), 1, f) != 1) goto fail;
    if (fread(&ch->vocation, sizeof(uint8_t), 1, f) != 1) goto fail;
    if (fread(&ch->looktype, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->temple_x, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->temple_y, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->temple_z, sizeof(uint8_t), 1, f) != 1) goto fail;
    if (fread(&ch->food_seconds, sizeof(uint16_t), 1, f) != 1) goto fail;
    if (fread(&ch->food_regen_progress, sizeof(uint8_t), 1, f) != 1) goto fail;
    if (fread(&ch->respawn_pending, sizeof(uint8_t), 1, f) != 1) goto fail;

    /* 3. Skills */
    if (fread(ch->skills, sizeof(uint8_t), 7, f) != 7) goto fail;
    if (fread(ch->skill_tries, sizeof(uint32_t), 7, f) != 7) goto fail;
    if (fread(ch->skill_percents, sizeof(uint8_t), 7, f) != 7) goto fail;

    /* 4. Quests */
    if (fread(ch->quests_completed, sizeof(uint8_t), 32, f) != 32) goto fail;

    /* 5. Inventory Initialization & Slots */
    inventory_state_init(&ch->inventory, &world->inventory_store);
    for (int slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        if (!deserialize_item(f, &world->inventory_store, &ch->inventory.slots[slot])) {
            goto fail;
        }
    }

    /* 6. Depot Chest & Locker */
    {
        uint8_t has_depot = 0;
        if (fread(&has_depot, sizeof(uint8_t), 1, f) != 1) goto fail;
        uint8_t dsize = 0;
        InventoryItem dcontents[INVENTORY_CONTAINER_MAX];
        memset(dcontents, 0, sizeof(dcontents));
        if (has_depot) {
            if (fread(&dsize, sizeof(uint8_t), 1, f) != 1) goto fail;
            if (dsize > INVENTORY_CONTAINER_MAX) dsize = INVENTORY_CONTAINER_MAX;
            for (uint8_t i = 0; i < dsize; ++i) {
                if (!deserialize_item(f, &world->inventory_store, &dcontents[i])) {
                    goto fail;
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
    memset(ch->vip_entries, 0, sizeof(ch->vip_entries));

    if (fread(&ch->skull, sizeof(uint8_t), 1, f) == 1) {
        if (fread(&ch->skull_deadline_ms, sizeof(uint32_t), 1, f) == 1 &&
            fread(&ch->unjustified_kills, sizeof(uint8_t), 1, f) == 1) {
            if (version >= 2) {
                uint8_t bl = 0;
                if (fread(&bl, sizeof(uint8_t), 1, f) == 1) {
                    ch->blessings = bl;
                }
            }
            uint8_t vcount = 0;
            if (fread(&vcount, sizeof(uint8_t), 1, f) == 1) {
                if (vcount > MAX_VIP_ENTRIES) vcount = MAX_VIP_ENTRIES;
                ch->vip_count = vcount;
                for (uint8_t i = 0; i < vcount; ++i) {
                    if (fread(&ch->vip_entries[i].creature_id, sizeof(uint32_t), 1, f) != 1 ||
                        fread(ch->vip_entries[i].name, 1, 32, f) != 32) {
                        ch->vip_count = i;
                        break;
                    }
                }
            }
            if (version >= 3) {
                uint32_t bal = 0;
                if (fread(&bal, sizeof(uint32_t), 1, f) == 1) {
                    ch->bank_balance = bal;
                }
            }
            if (version >= 4) {
                fread(ch->quests_completed + 32, sizeof(uint8_t), 32, f);
                fread(ch->spells_known, sizeof(uint8_t), 16, f);
                fread(ch->guild_name, 1, 32, f);
                fread(ch->guild_rank, 1, 32, f);
                fread(ch->guild_nick, 1, 32, f);
                ch->guild_name[31] = '\0';
                ch->guild_rank[31] = '\0';
                ch->guild_nick[31] = '\0';
            }
        }
    }

    ch->initialized = 1;
    ch->inventory_ready = 1;
    fclose(f);
    return 1;

fail:
    fclose(f);
    return 0;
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
    static uint16_t match_indices[FLOOR_ITEM_CAPACITY];
    uint16_t house_item_count = 0;
    uint64_t cur_hash = fnv1a_init();
    for (uint16_t i = 0; i < world->floor_count; ++i) {
        const FloorItem* fi = &world->floor_items[i];
        if (fi->item.type != 0 && house_find_by_tile(fi->x, fi->y, fi->z) != 0) {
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

    char tmp_path[PATH_CAPACITY];
    char final_path[PATH_CAPACITY];
    int n1 = snprintf(tmp_path, sizeof(tmp_path), "%s/house_items.tmp", g_players_dir);
    int n2 = snprintf(final_path, sizeof(final_path), "%s/house_items.dat", g_players_dir);
    if (n1 <= 0 || (size_t)n1 >= sizeof(tmp_path) || n2 <= 0 || (size_t)n2 >= sizeof(final_path)) {
        return 0;
    }

    FILE* f = fopen(tmp_path, "wb");
    if (!f) {
        return 0;
    }

    if (fwrite(HOUSE_ITEMS_MAGIC, 1, 8, f) != 8) goto fail;
    if (fwrite(&house_item_count, sizeof(uint16_t), 1, f) != 1) goto fail;

    for (uint16_t m = 0; m < house_item_count; ++m) {
        const FloorItem* fi = &world->floor_items[match_indices[m]];
        if (fwrite(&fi->x, sizeof(uint16_t), 1, f) != 1) goto fail;
        if (fwrite(&fi->y, sizeof(uint16_t), 1, f) != 1) goto fail;
        if (fwrite(&fi->z, sizeof(uint8_t), 1, f) != 1) goto fail;
        if (!serialize_item(f, &world->inventory_store, &fi->item)) goto fail;
    }

    fclose(f);
    remove(final_path);
    if (rename(tmp_path, final_path) != 0) {
        return 0;
    }
    g_last_house_items_hash = cur_hash;
    g_house_items_saved_once = 1;
    return 1;

fail:
    fclose(f);
    remove(tmp_path);
    return 0;
}

int player_store_load_house_items(GameWorld* world)
{
    if (!world || !g_enabled || !g_players_dir[0]) {
        return 0;
    }
    char path[PATH_CAPACITY];
    int n = snprintf(path, sizeof(path), "%s/house_items.dat", g_players_dir);
    if (n <= 0 || (size_t)n >= sizeof(path)) {
        return 0;
    }

    FILE* f = fopen(path, "rb");
    if (!f) {
        return 0;
    }

    char magic[8];
    uint16_t count = 0;
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, HOUSE_ITEMS_MAGIC, 8) != 0) {
        fclose(f);
        return 0;
    }
    if (fread(&count, sizeof(uint16_t), 1, f) != 1) {
        fclose(f);
        return 0;
    }

    int loaded = 0;
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t x = 0, y = 0;
        uint8_t z = 0;
        InventoryItem item;
        if (fread(&x, sizeof(uint16_t), 1, f) != 1 ||
            fread(&y, sizeof(uint16_t), 1, f) != 1 ||
            fread(&z, sizeof(uint8_t), 1, f) != 1 ||
            !deserialize_item(f, &world->inventory_store, &item)) {
            break;
        }
        if (item.type != 0 && world->floor_count < FLOOR_ITEM_CAPACITY) {
            FloorItem* fi = &world->floor_items[world->floor_count++];
            fi->x = x;
            fi->y = y;
            fi->z = z;
            fi->item = item;
            ++loaded;
        }
    }

    fclose(f);
    return loaded;
}

int player_store_save_all(GameWorld* world)
{
    if (!world) {
        return 0;
    }
    int saved_count = 0;
    for (uint8_t i = 0; i < ACCOUNT_COUNT; ++i) {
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
    uint8_t pidx = acc->player_index;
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
