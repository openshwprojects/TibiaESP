/*
 * inventory.cpp - see inventory.h
 */
#include "inventory.h"
#include "combat_model.h"
#include "fluids.h"
#include "world_map.h"
#include "net.h"

#include <stdio.h>
#include <string.h>

#define SERVER_OPEN_CONTAINER    0x6E
#define SERVER_CLOSE_CONTAINER   0x6F
#define SERVER_INVENTORY_ITEM    0x78
#define SERVER_INVENTORY_EMPTY   0x79

enum StarterItemClientId {
    ITEM_NONE          = 0,
    ITEM_VIAL          = 2874,
    ITEM_BAG           = 2853,
    ITEM_BACKPACK      = 2854,
    ITEM_TORCH         = 2920,
    ITEM_ROPE          = 3003,
    ITEM_CRYSTAL_RING  = 3007,
    ITEM_GOLD_COIN     = 3031,
    ITEM_PLATINUM_COIN = 3035,
    ITEM_CRYSTAL_COIN  = 3043,
    ITEM_MAGIC_LIGHT_WAND = 3046,
    ITEM_SWORD         = 3264,
    ITEM_STEEL_HELMET  = 3351,
    ITEM_CHAIN_ARMOR   = 3358,
    ITEM_STUDDED_LEGS  = 3362,
    ITEM_WOODEN_SHIELD = 3412,
    ITEM_ARROW         = 3447,
    ITEM_LEATHER_BOOTS = 3552,
    ITEM_SCARF         = 3572,
    ITEM_MEAT          = 3577,
    ITEM_HAM           = 3582,
    ITEM_APPLE         = 3585,
    ITEM_BLUEBERRY     = 3588,
    ITEM_BREAD         = 3600,
    ITEM_CHEESE        = 3607
};

/* The small table contains only presentation/consumption overrides.  Slot,
 * combat, container-capacity and weight facts all come from objects.srv. */
struct InventoryItemType {
    uint16_t client_id;
    uint8_t kind;
    uint8_t food_units;
    const char* singular;
    const char* plural;
    const char* eat_sound;
};

/* client TypeID, wire subtype, food, names, eat sound */
static const InventoryItemType g_item_types[] = {
    {0,    INVENTORY_ITEM_PLAIN,     0,  "nothing",          "nothing",        0},
    {2853, INVENTORY_ITEM_PLAIN,     0,  "a bag",            "bags",           0},
    {2854, INVENTORY_ITEM_PLAIN,     0,  "a backpack",       "backpacks",      0},
    {3003, INVENTORY_ITEM_PLAIN,     0,  "a rope",           "ropes",          0},
    {3007, INVENTORY_ITEM_PLAIN,     0,  "a crystal ring",   "crystal rings",  0},
    {3031, INVENTORY_ITEM_STACKABLE, 0,  "a gold coin",      "gold coins",     0},
    {3035, INVENTORY_ITEM_STACKABLE, 0,  "a platinum coin",  "platinum coins", 0},
    {3043, INVENTORY_ITEM_STACKABLE, 0,  "a crystal coin",   "crystal coins",  0},
    {3264, INVENTORY_ITEM_PLAIN,     0,  "a sword",          "swords",         0},
    {3351, INVENTORY_ITEM_PLAIN,     0,  "a steel helmet",   "steel helmets",  0},
    {3358, INVENTORY_ITEM_PLAIN,     0,  "a chain armor",    "chain armors",   0},
    {3362, INVENTORY_ITEM_PLAIN,     0,  "studded legs",     "studded legs",   0},
    {3412, INVENTORY_ITEM_PLAIN,     0,  "a wooden shield",  "wooden shields", 0},
    {3447, INVENTORY_ITEM_STACKABLE, 0,  "an arrow",         "arrows",         0},
    {3552, INVENTORY_ITEM_PLAIN,     0,  "leather boots",    "leather boots",  0},
    {3572, INVENTORY_ITEM_PLAIN,     0,  "a scarf",          "scarves",        0},
    {3577, INVENTORY_ITEM_STACKABLE, 15, "meat",             "pieces of meat", "Munch."},
    {3578, INVENTORY_ITEM_STACKABLE, 12, "a fish",           "fish",           "Munch."},
    {3579, INVENTORY_ITEM_STACKABLE, 10, "salmon",           "salmon",         "Munch."},
    {3582, INVENTORY_ITEM_STACKABLE, 30, "ham",              "pieces of ham",  "Munch."},
    {3585, INVENTORY_ITEM_STACKABLE, 6,  "an apple",         "apples",         "Yum."},
    {3590, INVENTORY_ITEM_STACKABLE, 1,  "a cherry",         "cherries",       "Munch."},
    {3595, INVENTORY_ITEM_STACKABLE, 8,  "a carrot",         "carrots",        "Crunch."},
    {3600, INVENTORY_ITEM_STACKABLE, 10, "bread",            "loaves of bread","Crunch."},
    {3606, INVENTORY_ITEM_STACKABLE, 6,  "an egg",           "eggs",           "Munch."},
    {3607, INVENTORY_ITEM_PLAIN,     9,  "cheese",           "pieces of cheese","Munch."},
    {3588, INVENTORY_ITEM_STACKABLE, 1,  "a blueberry",      "blueberries",    "Munch."},
    {2874, INVENTORY_ITEM_FLUID,      0,  "a vial",           "vials",          0}
};

struct ContainerNameOverride {
    uint16_t item_type;
    const char* name;
};

static const ContainerNameOverride g_container_names[] = {
    {ITEM_BACKPACK, "Backpack"},
    {ITEM_BAG, "Bag"},
    {3497, "Locker"},
    {3498, "Locker"},
    {3499, "Locker"},
    {3500, "Locker"},
    {3502, "Chest"}
};

static const InventoryItem g_initial_backpack[] = {
    {ITEM_ROPE,      INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_GOLD_COIN, INVENTORY_NO_CONTAINER, 0, 0, 75},
    {ITEM_BAG,       INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_MEAT,      INVENTORY_NO_CONTAINER, 0, 0,  1},
    {ITEM_VIAL,      INVENTORY_NO_CONTAINER, 0, 0, 10}   /* logical mana fluid */
};

static const InventoryItem g_initial_bag[] = {
    {ITEM_GOLD_COIN, INVENTORY_NO_CONTAINER, 0, 0, 37},
    {ITEM_APPLE,     INVENTORY_NO_CONTAINER, 0, 0,  1},
    {ITEM_BREAD,     INVENTORY_NO_CONTAINER, 0, 0,  1},
    {ITEM_TORCH,     INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_MAGIC_LIGHT_WAND, INVENTORY_NO_CONTAINER, 0, 0, 0}
};

static const InventoryItem g_initial_slots[INVENTORY_LAST_SLOT + 1] = {
    {ITEM_NONE,          INVENTORY_NO_CONTAINER, 0, 0,  0}, /* unused slot zero */
    {ITEM_STEEL_HELMET,  INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_SCARF,         INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_BACKPACK,      INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_CHAIN_ARMOR,   INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_SWORD,         INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_WOODEN_SHIELD, INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_STUDDED_LEGS,  INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_LEATHER_BOOTS, INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_CRYSTAL_RING,  INVENTORY_NO_CONTAINER, 0, 0,  0},
    {ITEM_ARROW,         INVENTORY_NO_CONTAINER, 0, 0, 20}
};

/* Set exactly once from mon/human.mon during world initialization. */
static uint8_t g_race_attack;
static uint8_t g_race_defense;
static uint8_t g_race_armor;

enum ItemLocationKind {
    LOCATION_INVALID,
    LOCATION_SLOT,
    LOCATION_CONTAINER
};

struct ItemLocation {
    uint8_t kind;
    uint16_t owner;
    uint8_t index;
};

/* Traversals used to reserve a 4096-entry uint16_t stack plus a 4096-byte
 * visited array in every caller (12 KiB of ESP task stack). A pair of
 * bitsets represents the visited and pending sets in 1024 bytes total.
 * next_hint makes normal allocation-order walks linear; corrupt graphs are
 * still bounded by the fixed pool and every handle is processed at most once.
 * The server runs inventory operations on one game thread, so one reusable
 * workspace is sufficient and keeps even this compact state off that stack. */
#define INVENTORY_TRAVERSAL_BYTES \
    ((INVENTORY_CONTAINER_COUNT + 7u) / 8u)

#define INVENTORY_FAST_LIST_CAP 32u

struct InventoryTraversal {
    uint8_t visited[INVENTORY_TRAVERSAL_BYTES];
    uint8_t pending[INVENTORY_TRAVERSAL_BYTES];
    uint16_t visited_list[INVENTORY_FAST_LIST_CAP];
    uint16_t pending_list[INVENTORY_FAST_LIST_CAP];
    uint16_t next_hint;
    uint16_t min_visited_byte;
    uint16_t max_visited_byte;
    uint16_t max_pending_byte;
    uint8_t visited_count;
    uint8_t pending_head;
    uint8_t pending_tail;
    uint8_t used_bitset;
    uint8_t initialized;
};

static InventoryTraversal g_inventory_traversal;
/* inventory_delete_item walks ownership with the primary workspace while it
 * accumulates removed container roots here. Keeping both reusable contexts in
 * BSS avoids putting either 1 KiB bitset pair on the ESP game-task stack. */
static InventoryTraversal g_inventory_deferred_releases;

static void traversal_reset(InventoryTraversal* traversal)
{
    if (!traversal->initialized) {
        memset(traversal, 0, sizeof(*traversal));
        traversal->initialized = 1;
        traversal->next_hint = INVENTORY_CONTAINER_COUNT;
        traversal->min_visited_byte = INVENTORY_TRAVERSAL_BYTES;
        return;
    }
    if (!traversal->used_bitset) {
        for (uint8_t i = 0; i < traversal->visited_count; ++i) {
            traversal->visited[traversal->visited_list[i] >> 3] = 0;
        }
        traversal->visited_count = 0;
        traversal->pending_head = 0;
        traversal->pending_tail = 0;
        return;
    }
    if (traversal->min_visited_byte <= traversal->max_visited_byte &&
        traversal->max_visited_byte < INVENTORY_TRAVERSAL_BYTES) {
        uint16_t lo = traversal->min_visited_byte;
        uint16_t hi = traversal->max_visited_byte;
        if (lo == hi) {
            traversal->visited[lo] = 0;
            traversal->pending[lo] = 0;
        } else {
            size_t span = (size_t)(hi - lo + 1u);
            memset(&traversal->visited[lo], 0, span);
            memset(&traversal->pending[lo], 0, span);
        }
    }
    traversal->next_hint = INVENTORY_CONTAINER_COUNT;
    traversal->min_visited_byte = INVENTORY_TRAVERSAL_BYTES;
    traversal->max_visited_byte = 0;
    traversal->max_pending_byte = 0;
    traversal->visited_count = 0;
    traversal->pending_head = 0;
    traversal->pending_tail = 0;
    traversal->used_bitset = 0;
}

static int traversal_queue(InventoryTraversal* traversal, uint16_t handle)
{
    if (!traversal || handle >= INVENTORY_CONTAINER_COUNT) {
        return 0;
    }
    const uint16_t byte = (uint16_t)(handle >> 3);
    const uint8_t mask = (uint8_t)(1u << (handle & 7u));
    if (traversal->visited[byte] & mask) {
        return 0;
    }
    traversal->visited[byte] |= mask;
    if (!traversal->used_bitset) {
        if (traversal->visited_count < INVENTORY_FAST_LIST_CAP) {
            traversal->visited_list[traversal->visited_count++] = handle;
            traversal->pending_list[traversal->pending_tail++] = handle;
            return 1;
        }
        /* Spill from fast list to full bitset when an inventory owns > 32 containers. */
        traversal->next_hint = INVENTORY_CONTAINER_COUNT;
        traversal->min_visited_byte = INVENTORY_TRAVERSAL_BYTES;
        traversal->max_visited_byte = 0;
        traversal->max_pending_byte = 0;
        for (uint8_t i = 0; i < traversal->visited_count; ++i) {
            uint16_t vb = (uint16_t)(traversal->visited_list[i] >> 3);
            if (vb < traversal->min_visited_byte) traversal->min_visited_byte = vb;
            if (vb > traversal->max_visited_byte) traversal->max_visited_byte = vb;
        }
        for (uint8_t i = traversal->pending_head; i < traversal->pending_tail; ++i) {
            uint16_t ph = traversal->pending_list[i];
            uint16_t pb = (uint16_t)(ph >> 3);
            traversal->pending[pb] |= (uint8_t)(1u << (ph & 7u));
            if (pb > traversal->max_pending_byte) traversal->max_pending_byte = pb;
            if (ph < traversal->next_hint) traversal->next_hint = ph;
        }
        traversal->used_bitset = 1;
    }
    traversal->pending[byte] |= mask;
    if (byte < traversal->min_visited_byte) {
        traversal->min_visited_byte = byte;
    }
    if (byte > traversal->max_visited_byte) {
        traversal->max_visited_byte = byte;
    }
    if (byte > traversal->max_pending_byte) {
        traversal->max_pending_byte = byte;
    }
    if (handle < traversal->next_hint) {
        traversal->next_hint = handle;
    }
    return 1;
}

static uint16_t traversal_pop(InventoryTraversal* traversal)
{
    if (!traversal) {
        return INVENTORY_NO_CONTAINER;
    }
    if (!traversal->used_bitset) {
        if (traversal->pending_head < traversal->pending_tail) {
            return traversal->pending_list[traversal->pending_head++];
        }
        return INVENTORY_NO_CONTAINER;
    }
    if (traversal->next_hint >= INVENTORY_CONTAINER_COUNT) {
        return INVENTORY_NO_CONTAINER;
    }
    uint16_t byte = (uint16_t)(traversal->next_hint >> 3);
    const uint8_t first_bit = (uint8_t)(traversal->next_hint & 7u);
    const uint16_t max_byte = traversal->max_pending_byte;
    for (; byte <= max_byte; ++byte) {
        uint8_t bits = traversal->pending[byte];
        if (first_bit && byte == (uint16_t)(traversal->next_hint >> 3)) {
            bits &= (uint8_t)(0xFFu << first_bit);
        }
        if (!bits) {
            continue;
        }
        const uint8_t bit = (uint8_t)__builtin_ctz((unsigned)bits);
        const uint16_t handle = (uint16_t)(byte * 8u + bit);
        traversal->pending[byte] &= (uint8_t)~(1u << bit);
        if (byte == max_byte && traversal->pending[byte] == 0) {
            traversal->next_hint = INVENTORY_CONTAINER_COUNT;
            traversal->max_pending_byte = 0;
        } else {
            traversal->next_hint = (uint16_t)(handle + 1u);
        }
        return handle;
    }
    traversal->next_hint = INVENTORY_CONTAINER_COUNT;
    traversal->max_pending_byte = 0;
    return INVENTORY_NO_CONTAINER;
}

static uint8_t g_known_item_idx[4096];
static uint8_t g_known_item_idx_ready = 0;
static const InventoryStore* g_free_container_store = 0;
static uint16_t g_next_free_container_hint = 0;

static const InventoryItemType* known_item_type(uint16_t client_id)
{
    if (!g_known_item_idx_ready) {
        memset(g_known_item_idx, 0, sizeof(g_known_item_idx));
        for (unsigned i = 1; i < sizeof(g_item_types) / sizeof(g_item_types[0]); ++i) {
            uint16_t cid = g_item_types[i].client_id;
            if (cid < 4096u) {
                g_known_item_idx[cid] = (uint8_t)i;
            }
        }
        g_known_item_idx_ready = 1;
    }
    if (client_id < 4096u) {
        uint8_t idx = g_known_item_idx[client_id];
        return idx ? &g_item_types[idx] : 0;
    }
    for (unsigned i = 1; i < sizeof(g_item_types) / sizeof(g_item_types[0]); ++i) {
        if (g_item_types[i].client_id == client_id) {
            return &g_item_types[i];
        }
    }
    return 0;
}

static int is_fallback_stackable_id(uint16_t type)
{
    return type == 3277u || type == 3287u || type == 3298u ||
           type == 1781u || type == 3446u || type == 3448u ||
           type == 3449u || type == 3450u || type == 3587u;
}

static uint8_t item_kind(const InventoryItem* item)
{
    if (!item || item->type == ITEM_NONE) {
        return INVENTORY_ITEM_PLAIN;
    }
    const InventoryItemType* known = known_item_type(item->type);
    if (known) {
        return known->kind;
    }
    if (world_map_item_is_stackable(item->type)) {
        return INVENTORY_ITEM_STACKABLE;
    }
    if (world_map_item_type_flags(item->type) & WORLD_MAP_ITEM_FLUID) {
        return INVENTORY_ITEM_FLUID;
    }
    if (is_fallback_stackable_id(item->type) && !world_map_enabled()) {
        return INVENTORY_ITEM_STACKABLE;
    }
    return INVENTORY_ITEM_PLAIN;
}

static const ContainerNameOverride* container_name_override(
    uint16_t item_type_id)
{
    for (unsigned i = 0;
         i < sizeof(g_container_names) / sizeof(g_container_names[0]); ++i) {
        if (g_container_names[i].item_type == item_type_id) {
            return &g_container_names[i];
        }
    }
    return 0;
}

static uint8_t container_capacity(uint16_t item_type_id)
{
    uint8_t catalog_capacity =
        world_map_container_capacity(item_type_id);
    if (catalog_capacity == 0 && !world_map_enabled()) {
        if (item_type_id == ITEM_BACKPACK || item_type_id == 3502u ||
            (item_type_id >= 3497u && item_type_id <= 3500u)) {
            catalog_capacity = 20u;
        } else if (item_type_id == ITEM_BAG) {
            catalog_capacity = 8u;
        } else if (item_type_id == 4240u || item_type_id == 4247u || item_type_id == 4097u) {
            catalog_capacity = 10u;
        }
    }
    return catalog_capacity < INVENTORY_CONTAINER_MAX
        ? catalog_capacity : INVENTORY_CONTAINER_MAX;
}

static void container_name(uint16_t item_type_id, char* out, int outcap)
{
    const ContainerNameOverride* known = container_name_override(item_type_id);
    if (known) {
        snprintf(out, (size_t)outcap, "%s", known->name);
    } else if (!world_map_item_name(item_type_id, out, outcap)) {
        snprintf(out, (size_t)outcap, "Container");
    }
    out[outcap - 1] = 0;
}

static InventoryContainer* container_mut(InventoryState* state, uint16_t id)
{
    if (!state || !state->store || id >= INVENTORY_CONTAINER_COUNT ||
        !state->store->containers[id].used) {
        return 0;
    }
    return &state->store->containers[id];
}

static const InventoryContainer* container_at(const InventoryState* state,
                                               uint16_t id)
{
    if (!state || !state->store || id >= INVENTORY_CONTAINER_COUNT ||
        !state->store->containers[id].used) {
        return 0;
    }
    return &state->store->containers[id];
}

static int item_has_valid_container(const InventoryState* state,
                                    const InventoryItem* item)
{
    const InventoryContainer* container = item
        ? container_at(state, item->container) : 0;
    return container && container->item_type == item->type;
}

static uint16_t allocate_container(InventoryStore* store, uint16_t item_type_id,
                                   const InventoryItem* items, uint8_t size)
{
    uint8_t capacity = container_capacity(item_type_id);
    if (!store || capacity == 0 || size > capacity ||
        size > INVENTORY_CONTAINER_MAX) {
        return INVENTORY_NO_CONTAINER;
    }
    if (g_free_container_store != store) {
        g_free_container_store = store;
        g_next_free_container_hint = 0;
    }
    uint16_t start_id = g_next_free_container_hint < INVENTORY_CONTAINER_COUNT
        ? g_next_free_container_hint : 0u;
    for (uint16_t pass = 0; pass < 2; ++pass) {
        uint16_t lo = (pass == 0) ? start_id : 0u;
        uint16_t hi = (pass == 0) ? (uint16_t)INVENTORY_CONTAINER_COUNT : start_id;
        for (uint16_t id = lo; id < hi; ++id) {
            InventoryContainer* container = &store->containers[id];
            if (container->used) {
                continue;
            }
            memset(container, 0, sizeof(*container));
            container->used = 1;
            container->item_type = item_type_id;
            container->size = size;
            if (size > 0) {
                memcpy(container->items, items, size * sizeof(items[0]));
            }
            g_next_free_container_hint = (uint16_t)(id + 1u);
            return id;
        }
    }
    return INVENTORY_NO_CONTAINER;
}

static int queue_release_container(InventoryStore* store,
                                   InventoryTraversal* traversal,
                                   uint16_t id, uint16_t item_type)
{
    if (!store || id >= INVENTORY_CONTAINER_COUNT || item_type == ITEM_NONE) {
        return 0;
    }
    const InventoryContainer* container = &store->containers[id];
    if (!container->used || container->item_type != item_type) {
        return 0;
    }
    return traversal_queue(traversal, id);
}

static void release_queued_containers(InventoryStore* store,
                                      InventoryTraversal* traversal)
{
    if (!store || !traversal) {
        return;
    }
    /* Iterative traversal keeps worst-case cleanup off the ESP task's call
     * stack. Each fixed-pool handle is queued at most once, even if corrupt
     * input ever creates a cycle or duplicate reference. Type validation on
     * every edge prevents a stale handle from releasing unrelated backing
     * that has since reused the same fixed-pool slot. */
    uint16_t current;
    while ((current = traversal_pop(traversal)) != INVENTORY_NO_CONTAINER) {
        InventoryContainer* container = &store->containers[current];
        if (!container->used) {
            continue;
        }
        const uint8_t size = container->size < INVENTORY_CONTAINER_MAX
            ? container->size : INVENTORY_CONTAINER_MAX;
        for (uint8_t i = 0; i < size; ++i) {
            const InventoryItem* child = &container->items[i];
            queue_release_container(store, traversal, child->container,
                                    child->type);
        }
        memset(container, 0, sizeof(*container));
        if (g_free_container_store == store && current < g_next_free_container_hint) {
            g_next_free_container_hint = current;
        }
    }
}

static void release_container_tree(InventoryStore* store, uint16_t id,
                                   uint16_t item_type,
                                   InventoryTraversal* traversal)
{
    if (!queue_release_container(store, traversal, id, item_type)) {
        return;
    }
    release_queued_containers(store, traversal);
}

static void clear_item(InventoryItem* item)
{
    item->type = ITEM_NONE;
    item->subtype = 0;
    item->container = INVENTORY_NO_CONTAINER;
    item->action_id = 0;
    item->expires_at_ms = 0;
}

int inventory_make_item(uint16_t client_id, uint8_t subtype,
                        InventoryItem* item)
{
    if (!item) {
        return 0;
    }
    clear_item(item);

    const InventoryItemType* known = known_item_type(client_id);
    if (!known && !world_map_item_exists(client_id) &&
        !(!world_map_enabled() && client_id >= 100u && client_id < 5000u)) {
        return 0;
    }
    InventoryItem probe = {client_id, INVENTORY_NO_CONTAINER, 0, 0, subtype};
    uint8_t kind = known ? known->kind : item_kind(&probe);
    if (kind == INVENTORY_ITEM_STACKABLE &&
        (subtype == 0 || subtype > 100)) {
        return 0;
    }
    if (kind == INVENTORY_ITEM_FLUID && subtype > 12) {
        return 0;
    }
    item->type = client_id;
    item->subtype = kind == INVENTORY_ITEM_PLAIN ? 0 : subtype;
    return 1;
}

int inventory_make_container(InventoryStore* store, uint16_t client_id,
                             const InventoryItem* contents, uint8_t count,
                             InventoryItem* item)
{
    if (!item || (count > 0 && !contents)) {
        return 0;
    }
    clear_item(item);
    uint16_t handle = allocate_container(store, client_id, contents, count);
    if (handle == INVENTORY_NO_CONTAINER) {
        return 0;
    }
    item->type = client_id;
    item->container = handle;
    return 1;
}

void inventory_release_item(InventoryStore* store, InventoryItem* item)
{
    if (!item) {
        return;
    }
    if (store && item->container < INVENTORY_CONTAINER_COUNT) {
        traversal_reset(&g_inventory_traversal);
        release_container_tree(store, item->container, item->type,
                               &g_inventory_traversal);
    }
    clear_item(item);
}

static int decay_due(uint32_t now_ms, uint32_t deadline_ms)
{
    return deadline_ms != 0 &&
           (int32_t)(now_ms - deadline_ms) >= 0;
}

static uint32_t decay_deadline(uint32_t now_ms, uint32_t seconds)
{
    /* Signed subtraction is used for wrap-safe timer comparisons. Keep every
     * scheduled interval inside that comparison's half-range. */
    const uint32_t max_seconds = 0x7FFFFFFFu / 1000u;
    if (seconds == 0) {
        return 0;
    }
    if (seconds > max_seconds) {
        seconds = max_seconds;
    }
    uint32_t deadline = now_ms + seconds * 1000u;
    return deadline != 0 ? deadline : 1u;
}

static uint32_t decay_deadline_from_remaining(uint32_t now_ms,
                                              uint32_t remaining_ms)
{
    if (remaining_ms == 0) {
        return 0;
    }
    if (remaining_ms > 0x7FFFFFFFu) {
        remaining_ms = 0x7FFFFFFFu;
    }
    uint32_t deadline = now_ms + remaining_ms;
    return deadline != 0 ? deadline : 1u;
}

static uint32_t decay_remaining(uint32_t now_ms, uint32_t deadline_ms)
{
    if (deadline_ms == 0) {
        return 0;
    }
    int32_t remaining = (int32_t)(deadline_ms - now_ms);
    /* A use packet can race the world tick at the exact deadline. Preserve a
     * minimal non-zero charge so relighting expires immediately rather than
     * incorrectly granting a fresh full stage. */
    return remaining > 0 ? (uint32_t)remaining : 1u;
}

void inventory_start_decay(InventoryItem* item, uint32_t now_ms)
{
    if (!item) {
        return;
    }
    if (!item->type || !world_map_item_can_expire(item->type)) {
        item->expires_at_ms = 0;
        return;
    }
    item->expires_at_ms = decay_deadline(
        now_ms, world_map_total_expire_time(item->type));
}

static InventoryContainer* decay_container(InventoryStore* store,
                                            const InventoryItem* item)
{
    if (!store || !item || item->container >= INVENTORY_CONTAINER_COUNT) {
        return 0;
    }
    InventoryContainer* container = &store->containers[item->container];
    return container->used && container->item_type == item->type
        ? container : 0;
}

int inventory_decay_item(InventoryStore* store, InventoryItem* item,
                         uint32_t now_ms)
{
    if (!store || !item || !item->type ||
        !decay_due(now_ms, inventory_item_decay_deadline(item))) {
        return INVENTORY_DECAY_NONE;
    }

    const uint16_t target = world_map_expire_target(item->type);
    if (!target || !world_map_item_exists(target)) {
        inventory_release_item(store, item);
        return INVENTORY_DECAY_REMOVED;
    }

    InventoryContainer* source = decay_container(store, item);
    const int target_is_container = world_map_item_is_container(target);
    if (source && target_is_container) {
        uint8_t capacity = container_capacity(target);
        while (source->size > capacity) {
            --source->size;
            inventory_release_item(store, &source->items[source->size]);
        }
        source->item_type = target;
        item->type = target;
        item->subtype = 0;
    } else if (source) {
        inventory_release_item(store, item);
        if (!inventory_make_item(target, 0, item)) {
            return INVENTORY_DECAY_REMOVED;
        }
    } else if (target_is_container) {
        inventory_release_item(store, item);
        if (!inventory_make_container(store, target, 0, 0, item)) {
            return INVENTORY_DECAY_REMOVED;
        }
    } else {
        inventory_release_item(store, item);
        if (!inventory_make_item(target, 0, item)) {
            return INVENTORY_DECAY_REMOVED;
        }
    }

    inventory_start_decay(item, now_ms);
    return INVENTORY_DECAY_TRANSFORMED;
}

unsigned inventory_decay_store(InventoryStore* store, uint32_t now_ms)
{
    if (!store) {
        return 0;
    }
    unsigned changed = 0;
    for (uint16_t id = 0; id < INVENTORY_CONTAINER_COUNT; ++id) {
        InventoryContainer* container = &store->containers[id];
        if (!container->used) {
            continue;
        }
        uint8_t index = 0;
        while (container->used && index < container->size) {
            int result = inventory_decay_item(store,
                                              &container->items[index],
                                              now_ms);
            if (result == INVENTORY_DECAY_REMOVED) {
                for (uint8_t i = index; i + 1 < container->size; ++i) {
                    container->items[i] = container->items[i + 1];
                }
                --container->size;
                clear_item(&container->items[container->size]);
                ++changed;
                continue;
            }
            if (result == INVENTORY_DECAY_TRANSFORMED) {
                ++changed;
            }
            ++index;
        }
    }
    return changed;
}

static void consider_decay_deadline(uint32_t candidate, uint32_t* earliest)
{
    if (candidate != 0 &&
        (*earliest == 0 || (int32_t)(candidate - *earliest) < 0)) {
        *earliest = candidate;
    }
}

uint32_t inventory_item_decay_deadline(const InventoryItem* item)
{
    return item && item->type && world_map_item_can_expire(item->type)
        ? item->expires_at_ms : 0;
}

uint32_t inventory_store_next_decay(const InventoryStore* store)
{
    uint32_t earliest = 0;
    if (!store) {
        return earliest;
    }
    for (uint16_t id = 0; id < INVENTORY_CONTAINER_COUNT; ++id) {
        const InventoryContainer* container = &store->containers[id];
        if (!container->used) {
            continue;
        }
        for (uint8_t index = 0; index < container->size; ++index) {
            consider_decay_deadline(
                inventory_item_decay_deadline(&container->items[index]),
                &earliest);
        }
    }
    return earliest;
}

InventoryCombatStats inventory_combat_stats(const InventoryState* state)
{
    InventoryCombatStats stats;
    stats.attack_skill = 0;                  /* fist */
    stats.defense_skill = 0;
    stats.attack = g_race_attack;
    stats.defense = g_race_defense;
    stats.armor = g_race_armor;
    stats.has_shield = 0;
    stats.range = 1;

    if (!state) {
        return stats;
    }

    uint8_t shield_def = 0;
    uint8_t close_wtype = 0, close_atk = 0, close_def = 0;
    uint8_t bow_range = 0, bow_ammo = 0;
    uint8_t throw_atk = 0, throw_def = 0, throw_range = 0;
    uint8_t wand_range = 0;
    int has_close = 0;
    int has_bow = 0;
    int has_throw = 0;
    int has_wand = 0;

    unsigned armor = g_race_armor;

    /* The original scans right then left and keeps the last object of each
     * class. Slot validation guarantees at most one attack weapon. */
    for (uint8_t slot = 5; slot <= 6; ++slot) {
        uint16_t stype = state->slots[slot].type;
        if (!stype) {
            continue;
        }
        WorldMapEquipmentInfo info;
        if (!world_map_item_equipment_info(stype, &info)) {
            continue;
        }
        if ((info.flags & (WORLD_MAP_EQUIPMENT_CLOTHES | WORLD_MAP_EQUIPMENT_ARMOR)) ==
                (WORLD_MAP_EQUIPMENT_CLOTHES | WORLD_MAP_EQUIPMENT_ARMOR) &&
            info.body_position == slot) {
            armor += info.armor;
        }
        if (info.flags & WORLD_MAP_EQUIPMENT_SHIELD) {
            shield_def = info.defense;
            stats.has_shield = 1;
        }
        if (info.flags & WORLD_MAP_EQUIPMENT_WEAPON) {
            close_wtype = info.weapon_type;
            close_atk = info.attack;
            close_def = info.defense;
            has_close = 1;
        }
        if (info.flags & WORLD_MAP_EQUIPMENT_BOW) {
            bow_range = info.range;
            bow_ammo = info.ammo_type;
            has_bow = 1;
        }
        if (info.flags & WORLD_MAP_EQUIPMENT_THROW) {
            throw_atk = info.attack;
            throw_def = info.defense;
            throw_range = info.range;
            has_throw = 1;
        }
        if (info.flags & WORLD_MAP_EQUIPMENT_WAND) {
            wand_range = info.range;
            has_wand = 1;
        }
    }

    if (has_close) {
        switch (close_wtype) {
        case 1: stats.attack_skill = 2; break; /* sword */
        case 2: stats.attack_skill = 1; break; /* club */
        case 3: stats.attack_skill = 3; break; /* axe */
        default: stats.attack_skill = 0; break;
        }
        stats.defense_skill = stats.attack_skill;
        stats.attack = close_atk;
        stats.defense = close_def;
    } else if (has_bow) {
        WorldMapEquipmentInfo ammo;
        stats.attack_skill = 4;               /* distance */
        stats.defense_skill = 4;
        stats.attack = 0;
        stats.defense = 0;
        stats.range = bow_range;
        if (state->slots[10].type &&
            world_map_item_equipment_info(state->slots[10].type, &ammo) &&
            (ammo.flags & WORLD_MAP_EQUIPMENT_AMMO) &&
            ammo.ammo_type == bow_ammo) {
            stats.attack = ammo.attack;
        }
    } else if (has_throw) {
        stats.attack_skill = 4;               /* distance */
        stats.defense_skill = 4;
        stats.attack = throw_atk;
        stats.defense = throw_def;
        stats.range = throw_range;
    } else if (has_wand) {
        /* Wands have a separate mana/magic damage path in the original. */
        stats.attack = 0;
        stats.range = wand_range;
    }

    if (stats.has_shield) {
        stats.defense_skill = 5;              /* shielding */
        stats.defense = shield_def;
    }
    if (stats.range == 0) {
        stats.range = 1;
    }

    for (uint8_t slot = INVENTORY_FIRST_SLOT;
         slot <= INVENTORY_LAST_SLOT; ++slot) {
        if (slot == 3 || slot == 5 || slot == 6) {
            continue;
        }
        uint16_t stype = state->slots[slot].type;
        if (!stype) {
            continue;
        }
        WorldMapEquipmentInfo info;
        if (world_map_item_equipment_info(stype, &info) &&
            (info.flags & (WORLD_MAP_EQUIPMENT_CLOTHES | WORLD_MAP_EQUIPMENT_ARMOR)) ==
                (WORLD_MAP_EQUIPMENT_CLOTHES | WORLD_MAP_EQUIPMENT_ARMOR) &&
            info.body_position == slot) {
            armor += info.armor;
        }
    }
    stats.armor = (uint8_t)(armor > 255u ? 255u : armor);
    return stats;
}

static void add_item(NetMsgWriter* w, const InventoryItem* item)
{
    uint8_t kind = item_kind(item);
    nmw_u16(w, item ? item->type : 0);
    if (kind == INVENTORY_ITEM_STACKABLE) {
        nmw_u8(w, item->subtype);
    } else if (kind == INVENTORY_ITEM_FLUID) {
        /* Tibia 7.7 sends one of eight display colors, not the logical fluid
         * enum stored by the game. Mana fluid (10) shares wine's color (7). */
        nmw_u8(w, fluid_wire_color(item->subtype));
    }
}

void inventory_write_item(NetMsgWriter* w, const InventoryItem* item)
{
    add_item(w, item);
}

uint16_t inventory_client_id(const InventoryItem* item)
{
    return item ? item->type : 0;
}

int inventory_item_is_stackable(const InventoryItem* item)
{
    if (!item || item->type == ITEM_NONE) {
        return 0;
    }
    const InventoryItemType* known = known_item_type(item->type);
    if (known) {
        return known->kind == INVENTORY_ITEM_STACKABLE;
    }
    if (world_map_item_is_stackable(item->type)) {
        return 1;
    }
    if (is_fallback_stackable_id(item->type) && !world_map_enabled()) {
        return 1;
    }
    return 0;
}

int inventory_item_is_container(const InventoryItem* item)
{
    return item && item->container < INVENTORY_CONTAINER_COUNT;
}

static void add_catalog_weight(uint64_t* total, const InventoryItem* item,
                               uint8_t root_count)
{
    if (!total || !item || !item->type || *total >= 0xFFFFFFFFu) {
        return;
    }
    uint32_t units = 1;
    if (inventory_item_is_stackable(item)) {
        units = root_count ? root_count : item->subtype;
        if (units > item->subtype) {
            units = item->subtype;
        }
    }
    *total += (uint64_t)world_map_item_weight(item->type) * units;
    if (*total > 0xFFFFFFFFu) {
        *total = 0xFFFFFFFFu;
    }
}

static int queue_item_container(const InventoryStore* store,
                                const InventoryItem* item,
                                InventoryTraversal* traversal)
{
    if (!store || !item || item->container >= INVENTORY_CONTAINER_COUNT) {
        return 0;
    }
    const InventoryContainer* container = &store->containers[item->container];
    if (!container->used || container->item_type != item->type) {
        return 0;
    }
    return traversal_queue(traversal, item->container);
}

static void add_nested_container_weight(
    const InventoryStore* store,
    InventoryTraversal* traversal, uint64_t* total)
{
    uint16_t handle;
    while (*total < 0xFFFFFFFFu &&
           (handle = traversal_pop(traversal)) != INVENTORY_NO_CONTAINER) {
        const InventoryContainer* container = &store->containers[handle];
        const uint8_t size = container->size < INVENTORY_CONTAINER_MAX
            ? container->size : INVENTORY_CONTAINER_MAX;
        for (uint8_t i = 0; i < size; ++i) {
            const InventoryItem* child = &container->items[i];
            if (child->type) {
                add_catalog_weight(total, child, 0);
                if (child->container < INVENTORY_CONTAINER_COUNT) {
                    queue_item_container(store, child, traversal);
                }
            }
        }
    }
}

uint32_t inventory_item_complete_weight(const InventoryStore* store,
                                        const InventoryItem* item,
                                        uint8_t count)
{
    if (!item || !item->type) {
        return 0;
    }
    uint64_t total = 0;
    add_catalog_weight(&total, item, count);
    if (!store || item->container >= INVENTORY_CONTAINER_COUNT) {
        return (uint32_t)total;
    }
    InventoryTraversal* traversal = &g_inventory_traversal;
    traversal_reset(traversal);
    queue_item_container(store, item, traversal);
    add_nested_container_weight(store, traversal, &total);
    return (uint32_t)total;
}

uint32_t inventory_total_weight(const InventoryState* state)
{
    if (!state) {
        return 0;
    }
    uint64_t total = 0;
    InventoryTraversal* traversal = &g_inventory_traversal;
    int queued_any = 0;
    const InventoryItem* single_root = 0;

    for (uint8_t slot = INVENTORY_FIRST_SLOT;
         slot <= INVENTORY_LAST_SLOT; ++slot) {
        const InventoryItem* item = &state->slots[slot];
        if (!item->type) {
            continue;
        }
        add_catalog_weight(&total, item, 0);
        if (item->container < INVENTORY_CONTAINER_COUNT) {
            if (!queued_any && !single_root) {
                single_root = item;
            } else {
                if (!queued_any) {
                    traversal_reset(traversal);
                    queue_item_container(state->store, single_root, traversal);
                    queued_any = 1;
                }
                queue_item_container(state->store, item, traversal);
            }
        }
    }
    if (!queued_any && single_root && state->store) {
        const InventoryContainer* container =
            &state->store->containers[single_root->container];
        if (container->used && container->item_type == single_root->type) {
            const uint8_t size = container->size < INVENTORY_CONTAINER_MAX
                ? container->size : INVENTORY_CONTAINER_MAX;
            for (uint8_t i = 0; i < size && total < 0xFFFFFFFFu; ++i) {
                const InventoryItem* child = &container->items[i];
                if (child->type) {
                    add_catalog_weight(&total, child, 0);
                    if (child->container < INVENTORY_CONTAINER_COUNT) {
                        if (!queued_any) {
                            traversal_reset(traversal);
                            traversal_queue(traversal, single_root->container);
                            (void)traversal_pop(traversal);
                            queued_any = 1;
                        }
                        queue_item_container(state->store, child, traversal);
                    }
                }
            }
        }
    }
    if (queued_any) {
        add_nested_container_weight(state->store, traversal, &total);
    }
    return (uint32_t)total;
}

static uint16_t container_parent(const InventoryState* state, uint16_t child)
{
    for (uint16_t parent = 0; parent < INVENTORY_CONTAINER_COUNT; ++parent) {
        const InventoryContainer* container = container_at(state, parent);
        if (!container) {
            continue;
        }
        for (uint8_t i = 0; i < container->size; ++i) {
            if (container->items[i].container == child) {
                return parent;
            }
        }
    }
    return INVENTORY_NO_CONTAINER;
}

static void write_slot(const InventoryState* state, NetMsgWriter* w, uint8_t slot)
{
    const InventoryItem* item = &state->slots[slot];
    if (item->type == ITEM_NONE) {
        nmw_u8(w, SERVER_INVENTORY_EMPTY);
        nmw_u8(w, slot);
    } else {
        nmw_u8(w, SERVER_INVENTORY_ITEM);
        nmw_u8(w, slot);
        add_item(w, item);
    }
}

static void write_container(const InventoryState* state, NetMsgWriter* w,
                            uint8_t window_id, uint16_t container_id)
{
    const InventoryContainer* contents = container_at(state, container_id);
    uint8_t capacity = contents ? container_capacity(contents->item_type) : 0;
    if (!contents || capacity == 0) {
        return;
    }
    char name[128];
    container_name(contents->item_type, name, sizeof(name));
    nmw_u8(w, SERVER_OPEN_CONTAINER);
    nmw_u8(w, window_id);
    nmw_u16(w, contents->item_type);
    nmw_string(w, name);
    nmw_u8(w, capacity);
    nmw_u8(w, container_parent(state, container_id) != INVENTORY_NO_CONTAINER ? 1 : 0);
    nmw_u8(w, contents->size);
    for (uint8_t i = 0; i < contents->size; ++i) {
        add_item(w, &contents->items[i]);
    }
}

static void write_open_containers(const InventoryState* state, NetMsgWriter* w)
{
    for (uint8_t window_id = 0; window_id < INVENTORY_WINDOW_COUNT; ++window_id) {
        uint16_t container_id = state->open[window_id];
        if (container_at(state, container_id)) {
            write_container(state, w, window_id, container_id);
        }
    }
}

void inventory_store_init(InventoryStore* store)
{
    if (store) {
        memset(store, 0, sizeof(*store));
        g_free_container_store = store;
        g_next_free_container_hint = 0;
    }
}

void inventory_set_race_combat(uint8_t attack, uint8_t defense,
                               uint8_t armor)
{
    g_race_attack = attack;
    g_race_defense = defense;
    g_race_armor = armor;
}

void inventory_state_clear(InventoryState* state)
{
    if (!state) {
        return;
    }
    InventoryStore* store = state->store;
    traversal_reset(&g_inventory_traversal);
    if (store) {
        for (uint8_t slot = INVENTORY_FIRST_SLOT;
             slot <= INVENTORY_LAST_SLOT; ++slot) {
            uint16_t container = state->slots[slot].container;
            if (container < INVENTORY_CONTAINER_COUNT) {
                release_container_tree(store, container,
                                       state->slots[slot].type,
                                       &g_inventory_traversal);
            }
        }
    }
    memset(state, 0, sizeof(*state));
    state->store = store;
    for (uint8_t slot = 0; slot <= INVENTORY_LAST_SLOT; ++slot) {
        clear_item(&state->slots[slot]);
    }
    for (uint8_t w = 0; w < INVENTORY_WINDOW_COUNT; ++w) {
        state->open[w] = INVENTORY_NO_CONTAINER;
        state->open_anchor[w] = INVENTORY_NO_CONTAINER;
    }
}

int inventory_state_init(InventoryState* state, InventoryStore* store)
{
    if (!state || !store) {
        return 0;
    }
    memset(state, 0, sizeof(*state));
    state->store = store;
    memcpy(state->slots, g_initial_slots, sizeof(g_initial_slots));
    for (uint8_t w = 0; w < INVENTORY_WINDOW_COUNT; ++w) {
        state->open[w] = INVENTORY_NO_CONTAINER;
        state->open_anchor[w] = INVENTORY_NO_CONTAINER;
    }

    uint16_t bag = allocate_container(
        store, ITEM_BAG, g_initial_bag,
        (uint8_t)(sizeof(g_initial_bag) / sizeof(g_initial_bag[0])));
    if (bag == INVENTORY_NO_CONTAINER) {
        inventory_state_clear(state);
        return 0;
    }

    InventoryItem backpack_items[
        sizeof(g_initial_backpack) / sizeof(g_initial_backpack[0])];
    memcpy(backpack_items, g_initial_backpack, sizeof(backpack_items));
    backpack_items[2].container = bag;
    uint16_t backpack = allocate_container(
        store, ITEM_BACKPACK, backpack_items,
        (uint8_t)(sizeof(backpack_items) / sizeof(backpack_items[0])));
    if (backpack == INVENTORY_NO_CONTAINER) {
        traversal_reset(&g_inventory_traversal);
        release_container_tree(store, bag, ITEM_BAG,
                               &g_inventory_traversal);
        inventory_state_clear(state);
        return 0;
    }
    state->slots[3].container = backpack;
    return 1;
}

int inventory_state_init_rookgaard_newbie(InventoryState* state, InventoryStore* store)
{
    if (!state || !store) {
        return 0;
    }
    memset(state, 0, sizeof(*state));
    state->store = store;
    for (uint8_t slot = 0; slot <= INVENTORY_LAST_SLOT; ++slot) {
        clear_item(&state->slots[slot]);
    }
    for (uint8_t w = 0; w < INVENTORY_WINDOW_COUNT; ++w) {
        state->open[w] = INVENTORY_NO_CONTAINER;
        state->open_anchor[w] = INVENTORY_NO_CONTAINER;
    }

    static const InventoryItem newbie_bag_items[2] = {
        {ITEM_TORCH, INVENTORY_NO_CONTAINER, 0, 0, 0},
        {ITEM_APPLE, INVENTORY_NO_CONTAINER, 0, 0, 1}
    };
    uint16_t bag = allocate_container(store, ITEM_BAG, newbie_bag_items, 2);
    if (bag == INVENTORY_NO_CONTAINER) {
        inventory_state_clear(state);
        return 0;
    }

    /* Classic Tibia 7.7 Rookgaard arrival kit: Coat (3562), Club (3270),
     * and Bag (2853) containing a Torch (2920) and Red Apple (3585). */
    state->slots[3].type = ITEM_BAG;
    state->slots[3].container = bag;
    state->slots[4].type = 3562; /* coat */
    state->slots[4].container = INVENTORY_NO_CONTAINER;
    state->slots[5].type = 3270; /* club */
    state->slots[5].container = INVENTORY_NO_CONTAINER;
    return 1;
}

static uint32_t play_kit_random(uint32_t* seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed >> 16;
}

struct PlayGearTier {
    uint16_t helmet[2];
    uint16_t armor[2];
    uint16_t legs[2];
    uint16_t weapon[2];
    uint16_t shield[2];
};

/* All IDs and combat/weight facts are from the 7.70 objects.srv catalogue.
 * Adjacent choices vary the kit without handing beginners endgame gear. */
static const PlayGearTier g_play_fighter_gear[] = {
    {{3353,3354}, {3359,3378}, {3362,3558}, {3285,3286}, {3412,3412}},
    {{3351,3373}, {3357,3380}, {3372,3557}, {3271,3297}, {3425,3413}},
    {{3385,3391}, {3370,3381}, {3371,3382}, {3280,3295}, {3415,3416}},
    {{3391,3392}, {3360,3386}, {3382,3364}, {3295,3288}, {3419,3434}},
    {{3392,3387}, {3366,3388}, {3364,3389}, {3288,3319}, {3420,3414}}
};

static const PlayGearTier g_play_caster_gear[] = {
    {{3573,3574}, {3379,3564}, {3559,3362}, {3267,3272}, {3412,3412}},
    {{3574,3210}, {3567,3567}, {3362,3372}, {3271,3297}, {3418,3425}},
    {{3210,3385}, {3567,3567}, {3372,3557}, {3280,3295}, {3415,3434}},
    {{3210,3385}, {3567,3567}, {3382,3364}, {3280,3295}, {3434,3420}},
    {{3385,3387}, {3567,3567}, {3364,3389}, {3280,3295}, {3420,3414}}
};

static uint16_t play_kit_lighter(uint16_t first, uint16_t second)
{
    return world_map_item_weight(first) <= world_map_item_weight(second)
        ? first : second;
}

enum PlaySupplyGroup { PLAY_TOOLS, PLAY_HEALING, PLAY_MANA, PLAY_ATTACK,
                       PLAY_AMMO, PLAY_GROUP_COUNT };

struct PlayKitPacking {
    InventoryState* state;
    uint32_t weight, limit;
    uint16_t page, packs[PLAY_GROUP_COUNT];
    unsigned containers;
    int failed, compact;
};

static int play_kit_child(PlayKitPacking* packing, uint16_t parent,
                           uint16_t* handle)
{
    InventoryContainer* container = container_mut(packing->state, parent);
    if (!container || container->size >= container_capacity(container->item_type) ||
        packing->containers >= 320) {
        packing->failed = 1;
        return 0;
    }
    InventoryItem item;
    if (!inventory_make_container(packing->state->store, ITEM_BACKPACK, 0, 0, &item)) {
        packing->failed = 1;
        return 0;
    }
    container->items[container->size++] = item;
    *handle = item.container;
    packing->weight += world_map_item_weight(ITEM_BACKPACK);
    ++packing->containers;
    return 1;
}

/* Cache weight while packing thousands of physical runes/vials. Backpacks
 * are grouped by supply kind, at most root -> page -> supply backpack deep. */
static int play_kit_append(PlayKitPacking* packing, unsigned group,
                            uint16_t type, uint8_t subtype)
{
    /* Explicit low-capacity custom kits share a supply backpack, leaving
     * separate space for tools without spending the budget on empty bags. */
    if (packing->compact && group != PLAY_TOOLS) group = PLAY_HEALING;
    InventoryItem item;
    if (!inventory_make_item(type, subtype, &item)) return 0;
    if (type >= 3148 && type <= 3203) item.subtype = subtype;
    uint64_t item_weight = 0;
    add_catalog_weight(&item_weight, &item, 0);
    uint32_t weight = (uint32_t)item_weight;
    InventoryContainer* pack = container_mut(packing->state, packing->packs[group]);
    InventoryItem* last = pack && pack->size ? &pack->items[pack->size - 1] : 0;
    const int merge = last && item_kind(&item) == INVENTORY_ITEM_STACKABLE &&
        last->type == item.type && (unsigned)last->subtype + item.subtype <= 100;
    const int need_pack = !pack || (!merge && pack->size >= container_capacity(pack->item_type));
    InventoryContainer* page = container_mut(packing->state, packing->page);
    const int need_page = need_pack && !packing->compact && group != PLAY_TOOLS &&
        (!page || page->size >= container_capacity(page->item_type));
    const uint32_t overhead = (need_pack + need_page) * world_map_item_weight(ITEM_BACKPACK);
    if (packing->weight > packing->limit ||
        (uint64_t)weight + overhead > packing->limit - packing->weight) return 0;
    const uint16_t root = packing->state->slots[3].container;
    if (need_page && !play_kit_child(packing, root, &packing->page)) return 0;
    if (need_pack) {
        if (!play_kit_child(packing, group == PLAY_TOOLS || packing->compact ? root : packing->page,
                            &packing->packs[group])) return 0;
        pack = container_mut(packing->state, packing->packs[group]);
    }
    if (merge) last->subtype = (uint8_t)(last->subtype + item.subtype);
    else pack->items[pack->size++] = item;
    packing->weight += weight;
    return 1;
}

static int play_kit_attack(PlayKitPacking* packing, unsigned level, uint32_t* seed)
{
    unsigned choice = play_kit_random(seed) % 10u;
    if (level >= 45 && choice < 3) return play_kit_append(packing, PLAY_ATTACK, 3155, 1);
    if (level >= 31 && choice < 5) return play_kit_append(packing, PLAY_ATTACK, 3200, 3);
    if (level >= 23 && choice < 7) return play_kit_append(packing, PLAY_ATTACK, 3191, 2);
    return play_kit_append(packing, PLAY_ATTACK, level < 15 ? 3174 : 3198, 5);
}

int inventory_build_play_loadout(InventoryState* out, InventoryStore* store,
                                 uint16_t level, uint8_t vocation,
                                 uint32_t random_seed,
                                 uint32_t capacity_hundredths)
{
    if (!out || !store || level < 8 || level > 500 ||
        vocation < 1 || vocation > 8) {
        return 0;
    }
    const unsigned base_vocation = ((unsigned)vocation - 1u) % 4u + 1u;
    const int caster = base_vocation >= 3;
    const unsigned tier = level >= 120 ? 4 : level >= 80 ? 3 :
                          level >= 40 ? 2 : level >= 20 ? 1 : 0;
    const PlayGearTier* gear = caster ? &g_play_caster_gear[tier]
                                     : &g_play_fighter_gear[tier];
    /* Fill carrying capacity while retaining five percent for initial loot. */
    const uint32_t original_capacity = combat_capacity_hundredths(level, vocation, 400, 10);
    const uint32_t capacity = capacity_hundredths
        ? capacity_hundredths : original_capacity;
    const uint32_t max_weight = (uint32_t)((uint64_t)capacity * 95u / 100u);
    /* Custom worlds can keep carrying strength at 400 oz at every level.
     * Their compact kits retain tier weapons and protective light equipment
     * while reserving weight for supplies instead of assuming level growth. */
    const int compact = capacity < original_capacity;
    InventoryState state;
    memset(&state, 0, sizeof(state));
    state.store = store;
    for (uint8_t slot = 0; slot <= INVENTORY_LAST_SLOT; ++slot) {
        clear_item(&state.slots[slot]);
    }
    for (uint8_t window = 0; window < INVENTORY_WINDOW_COUNT; ++window) {
        state.open[window] = INVENTORY_NO_CONTAINER;
        state.open_anchor[window] = INVENTORY_NO_CONTAINER;
    }

    uint16_t equipment[INVENTORY_LAST_SLOT + 1];
    memset(equipment, 0, sizeof(equipment));
    equipment[1] = gear->helmet[play_kit_random(&random_seed) % 2u];
    equipment[2] = ITEM_SCARF;
    equipment[4] = gear->armor[play_kit_random(&random_seed) % 2u];
    equipment[5] = gear->weapon[play_kit_random(&random_seed) % 2u];
    equipment[6] = gear->shield[play_kit_random(&random_seed) % 2u];
    equipment[7] = gear->legs[play_kit_random(&random_seed) % 2u];
    equipment[8] = !caster && tier >= 2 ? 3554 : ITEM_LEATHER_BOOTS;
    equipment[9] = level < 40 ? ITEM_LIFE_RING : ITEM_RING_OF_HEALING;
    equipment[10] = ITEM_MAGIC_LIGHT_WAND;
    if (compact) {
        equipment[1] = play_kit_lighter(gear->helmet[0], gear->helmet[1]);
        equipment[4] = play_kit_lighter(gear->armor[0], gear->armor[1]);
        equipment[5] = play_kit_lighter(gear->weapon[0], gear->weapon[1]);
        equipment[6] = play_kit_lighter(gear->shield[0], gear->shield[1]);
        equipment[7] = play_kit_lighter(gear->legs[0], gear->legs[1]);
        equipment[8] = ITEM_LEATHER_BOOTS;
        if (!caster && tier > 0) {
            equipment[4] = 3567; /* Blue robe: eleven armor at 22 oz. */
            if (tier == 1) equipment[6] = 3418;
            if (tier == 2) equipment[6] = 3434;
            if (tier >= 3) {
                equipment[1] = tier == 3 ? 3385 : 3387;
                equipment[6] = 3420;
            }
        }
    }
    uint8_t ammunition = 0;
    if (base_vocation == 2) {
        equipment[5] = level < 20 || (level < 80 &&
            play_kit_random(&random_seed) % 2u) ? 3350 : 3349;
        equipment[6] = 0; /* Both bows are two-handed. */
        equipment[10] = equipment[5] == 3350 ? 3447 : level >= 80 ? 3450 : 3446;
        ammunition = level < 20 ? (uint8_t)(45u +
            play_kit_random(&random_seed) % 11u) : 100;
        if (tier == 0) equipment[4] = 3361; /* Leave room for arrows. */
        if (tier == 1) equipment[4] = 3359;
        if (compact) {
            ammunition = level >= 80 ? 40 : 50;
            if (tier > 0) equipment[4] = 3567;
            if (tier == 2) equipment[7] = 3557;
        }
    }
    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        if (equipment[slot] && !inventory_make_item(equipment[slot],
                slot == 10 ? ammunition : 0, &state.slots[slot])) {
            inventory_state_clear(&state);
            return 0;
        }
    }
    if (base_vocation != 2) inventory_toggle_light_item(&state.slots[10], net_now_ms());
    if (!inventory_make_container(store, ITEM_BACKPACK, 0, 0, &state.slots[3])) {
        inventory_state_clear(&state);
        return 0;
    }
    PlayKitPacking packing;
    packing.state = &state;
    packing.weight = inventory_total_weight(&state);
    packing.limit = max_weight;
    packing.page = INVENTORY_NO_CONTAINER;
    packing.containers = 1;
    packing.failed = 0;
    packing.compact = compact;
    for (unsigned group = 0; group < PLAY_GROUP_COUNT; ++group)
        packing.packs[group] = INVENTORY_NO_CONTAINER;
    const uint16_t healing = level < 25 ? ITEM_INTENSE_HEALING_RUNE : 3160;
    /* Real 7.7 rune charges, separate backpacks, and usable minimums before
     * filling the rest. Failed construction never replaces the old kit. */
    int complete =
        play_kit_append(&packing, PLAY_TOOLS, ITEM_ROPE, 0) &&
        play_kit_append(&packing, PLAY_TOOLS, 3457, 0) &&
        play_kit_append(&packing, PLAY_TOOLS, 3725, compact ? 10 : (uint8_t)(10u + tier * 10u)) &&
        play_kit_append(&packing, PLAY_TOOLS, ITEM_PLATINUM_COIN,
            (uint8_t)(3u + tier * 3u + play_kit_random(&random_seed) % 4u)) &&
        play_kit_append(&packing, PLAY_TOOLS, ITEM_LIFE_RING, 0) &&
        play_kit_append(&packing, PLAY_TOOLS, ITEM_ANTIDOTE_RUNE, 1) &&
        play_kit_append(&packing, PLAY_TOOLS, 3148, 3);
    if (complete && base_vocation == 2)
        complete = play_kit_append(&packing, PLAY_TOOLS, ITEM_MAGIC_LIGHT_WAND, 0);
    const unsigned minimum = compact || level < 25 ? 3u : level < 120 ? 10u : 40u;
    for (unsigned i = 0; complete && i < minimum; ++i)
        complete = play_kit_append(&packing, PLAY_HEALING, healing, 1) &&
                   play_kit_append(&packing, PLAY_MANA, ITEM_VIAL, LIQUID_MANA);
    const unsigned attacks = !compact && caster && level >= 25 ? (level < 120 ? 12u : 80u) : 1u;
    for (unsigned i = 0; complete && i < attacks; ++i)
        complete = play_kit_attack(&packing, level, &random_seed);
    if (complete && base_vocation == 2) {
        const unsigned arrows = compact || level < 20 ? 30 : level < 25 ? 50 : level < 120 ? 150 : 800;
        for (unsigned i = 0; complete && i < arrows; i += 10)
            complete = play_kit_append(&packing, PLAY_AMMO, equipment[10], 10);
    }
    if (complete && caster && level >= 25) {
        complete = play_kit_append(&packing, PLAY_ATTACK, 3191, 2);
    }
    if (!complete) {
        inventory_state_clear(&state);
        return 0;
    }

    const unsigned rings = 2u + tier * 2u + level / 40u;
    for (unsigned i = 0; i < rings; ++i) {
        uint16_t ring = i % 3u == 0 ? ITEM_LIFE_RING :
            i % 3u == 1 ? ITEM_TIME_RING : level >= 40 ? ITEM_RING_OF_HEALING : ITEM_STEALTH_RING;
        if (caster && i % 4u == 3) ring = ITEM_ENERGY_RING;
        play_kit_append(&packing, PLAY_TOOLS, ring, 0);
    }
    if (level >= 32) play_kit_append(&packing, PLAY_TOOLS, 3180, 3);
    /* Interleave refills so one supply never consumes the entire budget.
     * Knights favour healing backpacks; mages offensive runes and mana;
     * paladins ammunition with healing and mana support. */
    const unsigned heals = caster ? 2u : base_vocation == 1 ? 12u : 6u;
    const unsigned mana = caster ? 6u : base_vocation == 1 ? 4u : 8u;
    const unsigned offense = caster ? 10u : 2u;
    for (unsigned pass = 0; pass < 1024; ++pass) {
        const uint32_t before = packing.weight;
        for (unsigned i = 0; i < heals; ++i)
            play_kit_append(&packing, PLAY_HEALING, healing, 1);
        for (unsigned i = 0; i < mana; ++i)
            play_kit_append(&packing, PLAY_MANA, ITEM_VIAL, LIQUID_MANA);
        for (unsigned i = 0; i < offense; ++i)
            play_kit_attack(&packing, level, &random_seed);
        if (base_vocation == 2)
            play_kit_append(&packing, PLAY_AMMO, equipment[10], 20);
        if (packing.weight == before) break;
    }
    if (packing.failed || (!compact && packing.weight < (uint64_t)capacity * 90u / 100u)) {
        inventory_state_clear(&state);
        return 0;
    }
    *out = state;
    return 1;
}

void inventory_write_initial(const InventoryState* state, NetMsgWriter* w)
{
    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        write_slot(state, w, slot);
    }
}

const InventoryItem* inventory_find(const InventoryState* state,
                                    uint16_t x, uint16_t y, uint8_t z)
{
    if (x != 0xFFFF) {
        return 0;
    }
    if (y >= INVENTORY_FIRST_SLOT && y <= INVENTORY_LAST_SLOT) {
        return state->slots[y].type != ITEM_NONE ? &state->slots[y] : 0;
    }
    if (y >= 0x40 && y < 0x40 + INVENTORY_WINDOW_COUNT) {
        uint8_t window_id = (uint8_t)(y - 0x40);
        uint16_t container_id = state->open[window_id];
        const InventoryContainer* container = container_at(state, container_id);
        if (container && z < container->size) {
            return &container->items[z];
        }
    }
    return 0;
}

InventoryItem* inventory_find_mut(InventoryState* state,
                                  uint16_t x, uint16_t y, uint8_t z)
{
    if (!state || x != 0xFFFF) {
        return 0;
    }
    if (y >= INVENTORY_FIRST_SLOT && y <= INVENTORY_LAST_SLOT) {
        return state->slots[y].type != ITEM_NONE ? &state->slots[y] : 0;
    }
    if (y >= 0x40 && y < 0x40 + INVENTORY_WINDOW_COUNT) {
        uint8_t window_id = (uint8_t)(y - 0x40);
        uint16_t container_id = state->open[window_id];
        InventoryContainer* container = container_mut(state, container_id);
        if (container && z < container->size) {
            return &container->items[z];
        }
    }
    return 0;
}

int inventory_position_is_owned(const InventoryState* state,
                                uint16_t x, uint16_t y)
{
    if (!state || x != 0xFFFF) {
        return -1;
    }
    if (y >= INVENTORY_FIRST_SLOT && y <= INVENTORY_LAST_SLOT) {
        return 1;
    }
    if (y >= 0x40 && y < 0x40 + INVENTORY_WINDOW_COUNT) {
        uint8_t window = (uint8_t)(y - 0x40);
        if (!container_at(state, state->open[window]) ||
            state->open_anchor[window] == INVENTORY_NO_CONTAINER) {
            return -1;
        }
        return state->open_anchor[window] == INVENTORY_OWNED_ROOT ? 1 : 0;
    }
    return -1;
}

int inventory_open(InventoryState* state, NetMsgWriter* w,
                   uint16_t x, uint16_t y, uint8_t z,
                   uint16_t sprite_id, uint8_t window_id)
{
    if (window_id >= INVENTORY_WINDOW_COUNT) {
        return 0;
    }
    const InventoryItem* item = inventory_find(state, x, y, z);
    if (!item || inventory_client_id(item) != sprite_id ||
        !item_has_valid_container(state, item)) {
        return 0;
    }
    uint16_t anchor = INVENTORY_OWNED_ROOT;
    if (y >= 0x40 && y < 0x40 + INVENTORY_WINDOW_COUNT) {
        anchor = state->open_anchor[y - 0x40];
        if (anchor == INVENTORY_NO_CONTAINER) {
            return 0;
        }
    }
    state->open[window_id] = item->container;
    state->open_anchor[window_id] = anchor;
    write_container(state, w, window_id, item->container);
    return 1;
}

int inventory_open_world(InventoryState* state, NetMsgWriter* w,
                         const InventoryItem* item, uint16_t sprite_id,
                         uint8_t window_id)
{
    if (window_id >= INVENTORY_WINDOW_COUNT || !item ||
        inventory_client_id(item) != sprite_id ||
        !item_has_valid_container(state, item)) {
        return 0;
    }
    state->open[window_id] = item->container;
    state->open_anchor[window_id] = item->container;
    write_container(state, w, window_id, item->container);
    return 1;
}

void inventory_close(InventoryState* state, uint8_t window_id)
{
    if (window_id < INVENTORY_WINDOW_COUNT) {
        state->open[window_id] = INVENTORY_NO_CONTAINER;
        state->open_anchor[window_id] = INVENTORY_NO_CONTAINER;
    }
}

int inventory_up(InventoryState* state, NetMsgWriter* w, uint8_t window_id)
{
    if (window_id >= INVENTORY_WINDOW_COUNT) {
        return 0;
    }
    uint16_t container_id = state->open[window_id];
    if (!container_at(state, container_id)) {
        return 0;
    }
    uint16_t parent = container_parent(state, container_id);
    if (!container_at(state, parent)) {
        return 0;
    }
    state->open[window_id] = parent;
    write_container(state, w, window_id, parent);
    return 1;
}

int inventory_refresh(const InventoryState* state, NetMsgWriter* w, uint8_t window_id)
{
    if (window_id >= INVENTORY_WINDOW_COUNT) {
        return 0;
    }
    uint16_t container_id = state->open[window_id];
    if (!container_at(state, container_id)) {
        return 0;
    }
    write_container(state, w, window_id, container_id);
    return 1;
}

static int resolve_location(const InventoryState* state,
                            uint16_t x, uint16_t y, uint8_t z,
                            int require_item, ItemLocation* location)
{
    location->kind = LOCATION_INVALID;
    location->owner = 0;
    location->index = 0;
    if (x != 0xFFFF) {
        return 0;
    }
    if (y >= INVENTORY_FIRST_SLOT && y <= INVENTORY_LAST_SLOT) {
        if (require_item && state->slots[y].type == ITEM_NONE) {
            return 0;
        }
        location->kind = LOCATION_SLOT;
        location->index = (uint8_t)y;
        return 1;
    }
    if (y >= 0x40 && y < 0x40 + INVENTORY_WINDOW_COUNT) {
        uint8_t window_id = (uint8_t)(y - 0x40);
        uint16_t container_id = state->open[window_id];
        const InventoryContainer* container = container_at(state, container_id);
        if (!container) {
            return 0;
        }
        if (require_item && z >= container->size) {
            return 0;
        }
        location->kind = LOCATION_CONTAINER;
        location->owner = container_id;
        location->index = z;
        return 1;
    }
    return 0;
}

static InventoryItem* location_item(InventoryState* state, const ItemLocation* location)
{
    if (location->kind == LOCATION_SLOT) {
        return &state->slots[location->index];
    }
    InventoryContainer* container = container_mut(state, location->owner);
    if (location->kind == LOCATION_CONTAINER && container &&
        location->index < container->size) {
        return &container->items[location->index];
    }
    return 0;
}

static const InventoryItem* location_item_const(
    const InventoryState* state, const ItemLocation* location)
{
    if (location->kind == LOCATION_SLOT) {
        return &state->slots[location->index];
    }
    const InventoryContainer* container = container_at(state, location->owner);
    if (location->kind == LOCATION_CONTAINER && container &&
        location->index < container->size) {
        return &container->items[location->index];
    }
    return 0;
}

static void remove_location(InventoryState* state, const ItemLocation* location)
{
    if (location->kind == LOCATION_SLOT) {
        clear_item(&state->slots[location->index]);
        return;
    }
    InventoryContainer* container = container_mut(state, location->owner);
    if (!container || location->index >= container->size) {
        return;
    }
    uint8_t size = container->size;
    for (uint8_t i = location->index; i + 1 < size; ++i) {
        container->items[i] = container->items[i + 1];
    }
    --container->size;
    clear_item(&container->items[size - 1]);
}

static int insert_container_item(InventoryState* state, uint16_t container_id,
                                 uint8_t index, const InventoryItem* item)
{
    InventoryContainer* container = container_mut(state, container_id);
    uint8_t capacity = container ? container_capacity(container->item_type) : 0;
    if (!container || capacity == 0 || container->size >= capacity) {
        return 0;
    }
    uint8_t size = container->size;
    if (index == 0xFF || index > size) {
        index = size;
    }
    for (int i = size; i > index; --i) {
        container->items[i] = container->items[i - 1];
    }
    container->items[index] = *item;
    ++container->size;
    return 1;
}

static int creates_container_cycle(const InventoryState* state,
                                   uint16_t moving_container,
                                   uint16_t destination_container)
{
    if (!container_at(state, moving_container)) {
        return 0;
    }
    uint16_t current = destination_container;
    for (uint16_t depth = 0; depth < INVENTORY_CONTAINER_COUNT; ++depth) {
        if (current == moving_container) {
            return 1;
        }
        current = container_parent(state, current);
        if (!container_at(state, current)) {
            return 0;
        }
    }
    return 1;
}

static int container_is_within(const InventoryState* state, uint16_t candidate,
                               uint16_t root)
{
    if (!container_at(state, candidate) || !container_at(state, root)) {
        return 0;
    }
    uint16_t current = candidate;
    for (uint16_t depth = 0; depth < INVENTORY_CONTAINER_COUNT; ++depth) {
        if (current == root) {
            return 1;
        }
        current = container_parent(state, current);
        if (!container_at(state, current)) {
            return 0;
        }
    }
    return 0;
}

static void close_container_tree_windows(InventoryState* state,
                                         NetMsgWriter* w, uint16_t root)
{
    if (!container_at(state, root)) {
        return;
    }
    for (uint8_t window_id = 0; window_id < INVENTORY_WINDOW_COUNT; ++window_id) {
        if (!container_is_within(state, state->open[window_id], root)) {
            continue;
        }
        state->open[window_id] = INVENTORY_NO_CONTAINER;
        state->open_anchor[window_id] = INVENTORY_NO_CONTAINER;
        nmw_u8(w, SERVER_CLOSE_CONTAINER);
        nmw_u8(w, window_id);
    }
}

static int container_is_owned(const InventoryState* state, uint16_t candidate)
{
    for (uint8_t slot = INVENTORY_FIRST_SLOT;
         slot <= INVENTORY_LAST_SLOT; ++slot) {
        uint16_t root = state->slots[slot].container;
        if (container_is_within(state, candidate, root)) {
            return 1;
        }
    }
    return 0;
}

static int floor_root_is_accessible(uint16_t root, const uint16_t* floor_roots,
                                    uint8_t floor_root_count)
{
    for (uint8_t i = 0; i < floor_root_count; ++i) {
        if (floor_roots[i] == root) {
            return 1;
        }
    }
    return 0;
}

int inventory_revalidate_windows(InventoryState* state, NetMsgWriter* w,
                                 const uint16_t* floor_roots,
                                 uint8_t floor_root_count, int refresh)
{
    int writes = 0;
    for (uint8_t window_id = 0; window_id < INVENTORY_WINDOW_COUNT; ++window_id) {
        uint16_t container = state->open[window_id];
        uint16_t anchor = state->open_anchor[window_id];
        if (container == INVENTORY_NO_CONTAINER) {
            continue;
        }

        int valid = 0;
        if (anchor == INVENTORY_OWNED_ROOT) {
            valid = container_is_owned(state, container);
        } else if (container_at(state, anchor) &&
                   floor_root_is_accessible(anchor, floor_roots,
                                            floor_root_count)) {
            valid = container_is_within(state, container, anchor);
        }

        if (!valid) {
            state->open[window_id] = INVENTORY_NO_CONTAINER;
            state->open_anchor[window_id] = INVENTORY_NO_CONTAINER;
            nmw_u8(w, SERVER_CLOSE_CONTAINER);
            nmw_u8(w, window_id);
            ++writes;
        } else if (refresh) {
            write_container(state, w, window_id, container);
            ++writes;
        }
    }
    return writes;
}

static void write_move_state(const InventoryState* state, NetMsgWriter* w)
{
    inventory_write_initial(state, w);
    write_open_containers(state, w);
}

void inventory_write_state(const InventoryState* state, NetMsgWriter* w)
{
    write_move_state(state, w);
}

int inventory_toggle_light_item(InventoryItem* item, uint32_t now_ms)
{
    if (!item || !item->type ||
        !(world_map_item_type_flags(item->type) &
          WORLD_MAP_ITEM_CHANGE_USE) ||
        !world_map_item_is_light(item->type) ||
        item->container < INVENTORY_CONTAINER_COUNT) {
        return 0;
    }
    uint16_t target = world_map_change_target(item->type);
    InventoryItem replacement;
    if (!target || !world_map_item_is_light(target) ||
        !inventory_make_item(target, 0, &replacement)) {
        return 0;
    }

    const int source_expires = world_map_item_can_expire(item->type);
    const int target_expires = world_map_item_can_expire(target);
    const uint32_t source_timer = item->expires_at_ms;
    *item = replacement;
    if (target_expires) {
        if (source_expires && source_timer != 0) {
            /* Changing between active stages does not refill either stage. */
            item->expires_at_ms = source_timer;
        } else if (!source_expires && source_timer != 0) {
            /* ExpireStop stores a duration, not an absolute clock value. */
            item->expires_at_ms = decay_deadline_from_remaining(
                now_ms, source_timer);
        } else {
            inventory_start_decay(item, now_ms);
        }
    } else if (source_expires) {
        item->expires_at_ms = decay_remaining(now_ms, source_timer);
    } else {
        /* Preserve an already-paused timer across any stable ChangeUse stage. */
        item->expires_at_ms = source_timer;
    }
    return 1;
}

int inventory_toggle_light(InventoryState* state, NetMsgWriter* w,
                           uint16_t x, uint16_t y, uint8_t z,
                           uint16_t sprite_id, uint32_t now_ms)
{
    ItemLocation location;
    if (!state || !w ||
        !resolve_location(state, x, y, z, 1, &location)) {
        return 0;
    }
    InventoryItem* item = location_item(state, &location);
    if (!item || inventory_client_id(item) != sprite_id ||
        !inventory_toggle_light_item(item, now_ms)) {
        return 0;
    }
    write_move_state(state, w);
    return 1;
}

uint8_t inventory_equipped_light(const InventoryState* state, uint8_t* color)
{
    uint8_t best_level = 0;
    uint8_t best_color = 0;
    if (state) {
        for (uint8_t slot = INVENTORY_FIRST_SLOT;
             slot <= INVENTORY_LAST_SLOT; ++slot) {
            const InventoryItem* item = &state->slots[slot];
            if (!world_map_item_is_light(item->type)) {
                continue;
            }
            uint8_t level = world_map_item_brightness(item->type);
            if (level > best_level) {
                best_level = level;
                best_color = world_map_item_light_color(item->type);
            }
        }
    }
    if (color) {
        *color = best_color;
    }
    return best_level;
}

static int item_fits_slot(const InventoryItem* item, uint8_t slot)
{
    WorldMapEquipmentInfo info;
    if (!item || !item->type ||
        !world_map_item_equipment_info(item->type, &info) ||
        !(info.flags & WORLD_MAP_EQUIPMENT_TAKE)) {
        return 0;
    }
    /* Tibia 7.7 accepts every carried object in either hand and in the ammo
     * position. Other body positions require Clothes and an exact match. */
    if (slot == 5 || slot == 6 || slot == 10) {
        return 1;
    }
    return (info.flags & WORLD_MAP_EQUIPMENT_CLOTHES) &&
           info.body_position != 0 && info.body_position == slot;
}

static int item_is_two_handed(const InventoryItem* item)
{
    WorldMapEquipmentInfo info;
    return item && item->type &&
           world_map_item_equipment_info(item->type, &info) &&
           (info.flags & WORLD_MAP_EQUIPMENT_CLOTHES) &&
           info.body_position == 0;
}

static int item_is_weapon_class(const InventoryItem* item)
{
    WorldMapEquipmentInfo info;
    const uint16_t weapon_flags = WORLD_MAP_EQUIPMENT_WEAPON |
                                  WORLD_MAP_EQUIPMENT_BOW |
                                  WORLD_MAP_EQUIPMENT_THROW |
                                  WORLD_MAP_EQUIPMENT_WAND;
    return item && item->type &&
           world_map_item_equipment_info(item->type, &info) &&
           (info.flags & weapon_flags) != 0;
}

static int hand_pair_is_valid(const InventoryItem* right,
                              const InventoryItem* left)
{
    if ((!right || !right->type) && (!left || !left->type)) {
        return 1;
    }
    if (right && right->type && left && left->type &&
        (item_is_two_handed(right) || item_is_two_handed(left))) {
        return 0;
    }
    return !(item_is_weapon_class(right) && item_is_weapon_class(left));
}

static int slot_move_is_valid(const InventoryState* state,
                              const ItemLocation* from,
                              const InventoryItem* moving,
                              const ItemLocation* to,
                              const InventoryItem* target,
                              int moving_whole_item)
{
    if (!state || !from || !moving || !to || to->kind != LOCATION_SLOT ||
        !item_fits_slot(moving, to->index)) {
        return 0;
    }
    if (target && target->type && from->kind == LOCATION_SLOT &&
        !item_fits_slot(target, from->index)) {
        return 0;
    }

    InventoryItem right = state->slots[5];
    InventoryItem left = state->slots[6];
    InventoryItem empty;
    clear_item(&empty);
    if (from->kind == LOCATION_SLOT && moving_whole_item) {
        if (from->index == 5) {
            right = target && target->type ? *target : empty;
        } else if (from->index == 6) {
            left = target && target->type ? *target : empty;
        }
    }
    if (to->index == 5) {
        right = *moving;
    } else if (to->index == 6) {
        left = *moving;
    }
    return hand_pair_is_valid(&right, &left);
}

static int external_slot_put_is_valid(const InventoryState* state,
                                      const InventoryItem* moving,
                                      uint8_t slot)
{
    if (!state || !item_fits_slot(moving, slot)) {
        return 0;
    }
    InventoryItem right = state->slots[5];
    InventoryItem left = state->slots[6];
    if (slot == 5) {
        right = *moving;
    } else if (slot == 6) {
        left = *moving;
    }
    return hand_pair_is_valid(&right, &left);
}

static int reject_move(const InventoryState* state, NetMsgWriter* w)
{
    write_move_state(state, w);
    return -1;
}

int inventory_move_weight_change(const InventoryState* state,
                                 uint16_t from_x, uint16_t from_y,
                                 uint8_t from_z, uint16_t sprite_id,
                                 uint8_t from_stackpos, uint16_t to_x,
                                 uint16_t to_y, uint8_t to_z, uint8_t count,
                                 uint32_t* added, uint32_t* removed)
{
    ItemLocation from;
    ItemLocation to;
    (void)from_stackpos;
    if (!state || !added || !removed) {
        return 0;
    }
    *added = 0;
    *removed = 0;

    int from_owned = inventory_position_is_owned(state, from_x, from_y);
    int to_owned = inventory_position_is_owned(state, to_x, to_y);
    if (from_owned < 0 || to_owned < 0 ||
        !resolve_location(state, from_x, from_y, from_z, 1, &from) ||
        !resolve_location(state, to_x, to_y, to_z, 0, &to)) {
        return 0;
    }

    const InventoryItem* source = location_item_const(state, &from);
    if (!source || inventory_client_id(source) != sprite_id) {
        return 0;
    }
    if (from_owned == to_owned) {
        return 1;
    }

    InventoryItem moving = *source;
    uint8_t move_count = 1;
    if (inventory_item_is_stackable(&moving)) {
        if (count == 0) {
            return 0;
        }
        move_count = count < moving.subtype ? count : moving.subtype;
    }

    const InventoryItem* target = location_item_const(state, &to);
    if (target && target->type != ITEM_NONE &&
        container_at(state, target->container)) {
        to.kind = LOCATION_CONTAINER;
        to.owner = target->container;
        to.index = 0xFF;
        target = 0;
    }

    uint8_t transferred = move_count;
    int merges_stack = target && target->type == moving.type &&
                       inventory_item_is_stackable(&moving);
    if (merges_stack) {
        uint8_t free_count = (uint8_t)(100 - target->subtype);
        transferred = move_count < free_count ? move_count : free_count;
    }
    if (transferred == 0) {
        return 1;
    }

    InventoryItem transferred_item = moving;
    if (inventory_item_is_stackable(&transferred_item)) {
        transferred_item.subtype = transferred;
    }
    uint32_t moving_weight = inventory_item_complete_weight(
        state->store, &transferred_item, 0);
    if (from_owned) {
        *removed = moving_weight;
    } else {
        *added = moving_weight;
    }

    int moving_whole_item = !inventory_item_is_stackable(&moving) ||
                            move_count == moving.subtype;
    if (!merges_stack && to.kind == LOCATION_SLOT && target &&
        target->type != ITEM_NONE && moving_whole_item) {
        uint32_t exchange_weight = inventory_item_complete_weight(
            state->store, target, 0);
        if (to_owned) {
            *removed = exchange_weight;
        } else {
            *added = exchange_weight;
        }
    }
    return 1;
}

int inventory_move(InventoryState* state, NetMsgWriter* w,
                   uint16_t from_x, uint16_t from_y, uint8_t from_z,
                   uint16_t sprite_id, uint8_t from_stackpos,
                   uint16_t to_x, uint16_t to_y, uint8_t to_z,
                   uint8_t count)
{
    ItemLocation from;
    ItemLocation to;
    (void)from_stackpos;
    if (!resolve_location(state, from_x, from_y, from_z, 1, &from) ||
        !resolve_location(state, to_x, to_y, to_z, 0, &to)) {
        return 0;
    }
    if (from.kind == to.kind && from.owner == to.owner && from.index == to.index) {
        return 0;
    }

    InventoryItem* source = location_item(state, &from);
    if (!source || inventory_client_id(source) != sprite_id) {
        return 0;
    }
    InventoryItem moving = *source;
    if (inventory_item_is_container(&moving) &&
        !item_has_valid_container(state, &moving)) {
        return 0;
    }
    uint8_t moving_kind = item_kind(&moving);
    uint8_t move_count = 1;
    if (moving_kind == INVENTORY_ITEM_STACKABLE) {
        if (count == 0) {
            return reject_move(state, w);
        }
        move_count = count < moving.subtype ? count : moving.subtype;
    }

    /* Dropping onto a container icon means dropping into that container. */
    InventoryItem* target = location_item(state, &to);
    if (target && target->type != ITEM_NONE &&
        container_at(state, target->container)) {
        to.kind = LOCATION_CONTAINER;
        to.owner = target->container;
        to.index = 0xFF;
        target = 0;
    }

    if (to.kind == LOCATION_CONTAINER &&
        creates_container_cycle(state, moving.container, to.owner)) {
        return reject_move(state, w);
    }

    if (moving.type == 3502) {
        return reject_move(state, w);
    }

    if (to.kind == LOCATION_CONTAINER) {
        const InventoryContainer* dest = container_at(state, to.owner);
        if (dest && (dest->item_type >= 3497 && dest->item_type <= 3500)) {
            return reject_move(state, w);
        }
    }

    if (to.kind == LOCATION_SLOT && !item_fits_slot(&moving, to.index)) {
        return reject_move(state, w);
    }

    target = location_item(state, &to);
    if (target && target->type == moving.type &&
        moving_kind == INVENTORY_ITEM_STACKABLE) {
        uint8_t free_count = (uint8_t)(100 - target->subtype);
        uint8_t merged = move_count < free_count ? move_count : free_count;
        if (merged == 0) {
            return reject_move(state, w);
        }
        target->subtype = (uint8_t)(target->subtype + merged);
        source->subtype = (uint8_t)(source->subtype - merged);
        if (source->subtype == 0) {
            remove_location(state, &from);
        }
        write_move_state(state, w);
        return 1;
    }

    int moving_whole_item = moving_kind != INVENTORY_ITEM_STACKABLE ||
                            move_count == moving.subtype;

    if (to.kind == LOCATION_SLOT) {
        target = &state->slots[to.index];
        if (!slot_move_is_valid(state, &from, &moving, &to, target,
                                moving_whole_item)) {
            return reject_move(state, w);
        }
        if (target->type != ITEM_NONE) {
            if (!moving_whole_item) {
                return reject_move(state, w);
            }
            if (from.kind == LOCATION_CONTAINER &&
                creates_container_cycle(state, target->container, from.owner)) {
                return reject_move(state, w);
            }
            InventoryItem exchanged = *target;
            *target = moving;
            *location_item(state, &from) = exchanged;
        } else {
            InventoryItem placed = moving;
            placed.subtype = moving_kind == INVENTORY_ITEM_STACKABLE ? move_count : moving.subtype;
            *target = placed;
            if (moving_whole_item) {
                remove_location(state, &from);
            } else {
                source->subtype = (uint8_t)(source->subtype - move_count);
            }
        }
        write_move_state(state, w);
        return 1;
    }

    const InventoryContainer* destination = container_at(state, to.owner);
    uint8_t destination_capacity = destination
        ? container_capacity(destination->item_type) : 0;
    if (!destination || destination_capacity == 0) {
        return 0;
    }
    uint8_t destination_size = destination->size;
    int source_leaves_destination = moving_whole_item &&
        from.kind == LOCATION_CONTAINER && from.owner == to.owner;
    if (destination_size >= destination_capacity &&
        !source_leaves_destination) {
        return reject_move(state, w);
    }

    InventoryItem placed = moving;
    placed.subtype = moving_kind == INVENTORY_ITEM_STACKABLE ? move_count : moving.subtype;
    uint8_t insert_index = to.index;
    if (moving_whole_item) {
        if (from.kind == LOCATION_CONTAINER && from.owner == to.owner &&
            insert_index != 0xFF && from.index < insert_index) {
            --insert_index;
        }
        remove_location(state, &from);
    } else {
        source->subtype = (uint8_t)(source->subtype - move_count);
    }
    if (!insert_container_item(state, to.owner, insert_index, &placed)) {
        return reject_move(state, w); /* retained as a defensive guard */
    }
    write_move_state(state, w);
    return 1;
}

int inventory_take(InventoryState* state, NetMsgWriter* w,
                   uint16_t from_x, uint16_t from_y, uint8_t from_z,
                   uint16_t sprite_id, uint8_t count, InventoryItem* taken)
{
    ItemLocation from;
    if (!taken ||
        !resolve_location(state, from_x, from_y, from_z, 1, &from)) {
        return 0;
    }

    InventoryItem* source = location_item(state, &from);
    if (!source || inventory_client_id(source) != sprite_id || source->type == 3502) {
        return 0;
    }

    *taken = *source;
    if (item_kind(source) == INVENTORY_ITEM_STACKABLE) {
        if (count == 0) {
            return 0;
        }
        uint8_t move_count = count < source->subtype ? count : source->subtype;
        taken->subtype = move_count;
        source->subtype = (uint8_t)(source->subtype - move_count);
        if (source->subtype == 0) {
            remove_location(state, &from);
        }
    } else {
        close_container_tree_windows(state, w, taken->container);
        remove_location(state, &from);
    }

    write_move_state(state, w);
    return 1;
}

int inventory_put(InventoryState* state,
                  uint16_t to_x, uint16_t to_y, uint8_t to_z,
                  const InventoryItem* item)
{
    ItemLocation to;
    if (!item || item->type == ITEM_NONE ||
        !resolve_location(state, to_x, to_y, to_z, 0, &to)) {
        return 0;
    }

    InventoryItem moving = *item;
    if (inventory_item_is_container(&moving) &&
        !item_has_valid_container(state, &moving)) {
        return 0;
    }
    InventoryItem* target = location_item(state, &to);
    if (target && container_at(state, target->container)) {
        to.kind = LOCATION_CONTAINER;
        to.owner = target->container;
        to.index = 0xFF;
        target = 0;
    }

    if (to.kind == LOCATION_CONTAINER &&
        creates_container_cycle(state, moving.container, to.owner)) {
        return 0;
    }
    if (to.kind == LOCATION_SLOT &&
        !external_slot_put_is_valid(state, &moving, to.index)) {
        return 0;
    }

    target = location_item(state, &to);
    if (target && target->type == moving.type &&
        inventory_item_is_stackable(&moving)) {
        if ((unsigned)target->subtype + moving.subtype > 100u) {
            return 0;
        }
        target->subtype = (uint8_t)(target->subtype + moving.subtype);
        return 1;
    }
    if (target && target->type != ITEM_NONE) {
        return 0;                            /* no floor/equipment exchange yet */
    }

    if (to.kind == LOCATION_SLOT) {
        state->slots[to.index] = moving;
    } else if (!insert_container_item(state, to.owner, to.index, &moving)) {
        return 0;
    }
    return 1;
}

int inventory_consume_food_item(InventoryItem* item,
                                uint16_t available_seconds,
                                uint16_t* food_seconds, const char** sound,
                                int* remove_item)
{
    if (!item || !food_seconds || !sound || !remove_item) {
        return 0;
    }
    const InventoryItemType* type = known_item_type(item->type);
    if (!type || type->food_units == 0) {
        return 0;
    }

    uint16_t duration = (uint16_t)(type->food_units * 12u);
    if (duration > available_seconds) {
        return -1;
    }

    *remove_item = 0;
    if (item_kind(item) == INVENTORY_ITEM_STACKABLE && item->subtype > 1) {
        --item->subtype;
    } else {
        *remove_item = 1;
    }
    *food_seconds = duration;
    *sound = type->eat_sound;
    return 1;
}

int inventory_eat(InventoryState* state, NetMsgWriter* w,
                  uint16_t x, uint16_t y, uint8_t z, uint16_t sprite_id,
                  uint16_t available_seconds, uint16_t* food_seconds,
                  const char** sound)
{
    ItemLocation location;
    if (!resolve_location(state, x, y, z, 1, &location)) {
        return 0;
    }

    InventoryItem* item = location_item(state, &location);
    if (!item || inventory_client_id(item) != sprite_id) {
        return 0;
    }
    int remove_item = 0;
    int result = inventory_consume_food_item(
        item, available_seconds, food_seconds, sound, &remove_item);
    if (result <= 0) {
        return result;
    }
    if (remove_item) {
        remove_location(state, &location);
    }
    write_move_state(state, w);
    return 1;
}

int inventory_drink(InventoryState* state, NetMsgWriter* w,
                    uint16_t x, uint16_t y, uint8_t z, uint16_t sprite_id,
                    uint16_t* mana_gain, uint16_t* hp_gain, const char** sound,
                    uint8_t* fluid_type)
{
    ItemLocation location;
    if (!mana_gain || !hp_gain || !sound ||
        !resolve_location(state, x, y, z, 1, &location)) {
        return 0;
    }
    InventoryItem* item = location_item(state, &location);
    if (!item || inventory_client_id(item) != sprite_id ||
        item_kind(item) != INVENTORY_ITEM_FLUID || item->subtype == 0) {
        return 0;
    }

    *mana_gain = 0;
    *hp_gain = 0;
    *sound = "Aaaah...";
    if (fluid_type) {
        *fluid_type = item->subtype;
    }
    if (item->subtype == 10) {       /* mana fluid */
        *mana_gain = 50;
    } else if (item->subtype == 11) { /* life fluid */
        *hp_gain = 60;
    } else if (item->subtype >= 5 && item->subtype <= 8) {
        *sound = "Gulp.";
    }

    item->subtype = 0;               /* keep the empty container */
    write_move_state(state, w);
    return 1;
}

static const RingDefinition g_ring_definitions[] = {
    {ITEM_STEALTH_RING,           ITEM_STEALTH_RING_ACTIVE,     600u,  RING_EFFECT_INVIS,       0},
    {ITEM_POWER_RING,             ITEM_POWER_RING_ACTIVE,       1800u, RING_EFFECT_SKILL_FIST,  6},
    {ITEM_ENERGY_RING,            ITEM_ENERGY_RING_ACTIVE,      600u,  RING_EFFECT_ENERGY,      0},
    {ITEM_LIFE_RING,              ITEM_LIFE_RING_ACTIVE,        1200u, RING_EFFECT_REGEN_LIFE,  0},
    {ITEM_TIME_RING,              ITEM_TIME_RING_ACTIVE,        600u,  RING_EFFECT_SPEED,       30},
    {ITEM_SWORD_RING,             ITEM_SWORD_RING_ACTIVE,       1800u, RING_EFFECT_SKILL_SWORD, 4},
    {ITEM_AXE_RING,               ITEM_AXE_RING_ACTIVE,         1800u, RING_EFFECT_SKILL_AXE,   4},
    {ITEM_CLUB_RING,              ITEM_CLUB_RING_ACTIVE,        1800u, RING_EFFECT_SKILL_CLUB,  4},
    {ITEM_DWARVEN_RING,           ITEM_DWARVEN_RING_ACTIVE,     3600u, RING_EFFECT_DWARVEN,    0},
    {ITEM_RING_OF_HEALING,        ITEM_RING_OF_HEALING_ACTIVE,  450u,  RING_EFFECT_REGEN_ROH,   0}
};
static const size_t g_ring_count = sizeof(g_ring_definitions) / sizeof(g_ring_definitions[0]);

const RingDefinition* ring_definition_by_inactive(uint16_t id)
{
    if (id < 3049u || id > 3098u) {
        return 0;
    }
    for (size_t i = 0; i < g_ring_count; ++i) {
        if (g_ring_definitions[i].inactive_id == id) return &g_ring_definitions[i];
    }
    return 0;
}

const RingDefinition* ring_definition_by_active(uint16_t id)
{
    if (id < 3086u || id > 3100u) {
        return 0;
    }
    for (size_t i = 0; i < g_ring_count; ++i) {
        if (g_ring_definitions[i].active_id == id) return &g_ring_definitions[i];
    }
    return 0;
}

const RingDefinition* ring_definition_find(uint16_t id)
{
    if (id < 3049u || id > 3100u) {
        return 0;
    }
    for (size_t i = 0; i < g_ring_count; ++i) {
        if (g_ring_definitions[i].inactive_id == id || g_ring_definitions[i].active_id == id) {
            return &g_ring_definitions[i];
        }
    }
    return 0;
}

void inventory_look_text(const InventoryItem* item, char* out, int outcap)
{
    if (!item || outcap <= 0) {
        return;
    }
    if (item->action_id > 0 && (item->type >= 2967 && item->type <= 2973)) {
        const InventoryItemType* ktype = known_item_type(item->type);
        char base[64];
        if (ktype && ktype->singular) {
            strncpy(base, ktype->singular, sizeof(base) - 1);
            base[sizeof(base) - 1] = 0;
        } else if (!world_map_item_name(item->type, base, sizeof(base))) {
            strcpy(base, "a key");
        }
        snprintf(out, (size_t)outcap, "You see %s (Key: %04u).", base, (unsigned)item->action_id);
        out[outcap - 1] = 0;
        return;
    }
    const RingDefinition* rdef = ring_definition_find(item->type);
    if (rdef) {
        char base[64];
        if (!world_map_item_name(item->type, base, sizeof(base))) {
            strcpy(base, "a ring");
        }
        if (rdef->active_id == item->type) {
            uint32_t rem_sec = 0;
            if (item->expires_at_ms != 0) {
                uint32_t now = net_now_ms();
                int32_t diff = (int32_t)(item->expires_at_ms - now);
                rem_sec = diff > 0 ? (uint32_t)(diff / 1000u) : 0u;
            }
            uint32_t minutes = (rem_sec + 59u) / 60u;
            if (minutes > 0) {
                snprintf(out, (size_t)outcap, "You see %s that has energy for %u minute%s left.",
                         base, (unsigned)minutes, minutes == 1 ? "" : "s");
            } else {
                snprintf(out, (size_t)outcap, "You see %s that is about to expire.", base);
            }
        } else if (item->expires_at_ms > 0) {
            uint32_t rem_sec = item->expires_at_ms / 1000u;
            uint32_t minutes = (rem_sec + 59u) / 60u;
            snprintf(out, (size_t)outcap, "You see %s that has energy for %u minute%s left.",
                     base, (unsigned)minutes, minutes == 1 ? "" : "s");
        } else {
            snprintf(out, (size_t)outcap, "You see %s.", base);
        }
        out[outcap - 1] = 0;
        return;
    }
    const InventoryItemType* type = known_item_type(item->type);
    uint8_t kind = item_kind(item);
    if (kind == INVENTORY_ITEM_FLUID) {
        static const char* fluid_names[] = {
            "empty", "water", "wine", "beer", "mud", "blood", "slime",
            "oil", "urine", "milk", "mana fluid", "life fluid", "lemonade"
        };
        const char* fname = item->subtype < sizeof(fluid_names)/sizeof(fluid_names[0])
            ? fluid_names[item->subtype] : "liquid";
        char base_name[64];
        if (type && type->singular) {
            strncpy(base_name, type->singular, sizeof(base_name) - 1);
            base_name[sizeof(base_name) - 1] = 0;
        } else if (!world_map_item_name(item->type, base_name, sizeof(base_name))) {
            strcpy(base_name, "a container");
        }
        if (item->subtype == 0) {
            snprintf(out, (size_t)outcap, "You see %s.", base_name);
        } else {
            snprintf(out, (size_t)outcap, "You see %s of %s.", base_name, fname);
        }
        out[outcap - 1] = 0;
        return;
    } else if (type && kind == INVENTORY_ITEM_STACKABLE && item->subtype > 1) {
        snprintf(out, (size_t)outcap, "You see %u %s.",
                 (unsigned)item->subtype, type->plural);
    } else if (type) {
        snprintf(out, (size_t)outcap, "You see %s.", type->singular);
    } else {
        world_map_look_text(item->type, out, outcap);
    }
    out[outcap - 1] = 0;
}

uint32_t inventory_count_item(const InventoryState* state, uint16_t item_type)
{
    if (!state || !item_type) {
        return 0;
    }
    uint32_t count = 0;
    int want_stack = -1;
    InventoryTraversal* traversal = &g_inventory_traversal;
    int queued_any = 0;
    const InventoryItem* single_root = 0;

    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        const InventoryItem* item = &state->slots[slot];
        if (item->type == item_type) {
            if (want_stack < 0) want_stack = inventory_item_is_stackable(item);
            count += want_stack
                ? (item->subtype > 0 ? (uint32_t)item->subtype : 1u) : 1u;
        }
        if (item->container < INVENTORY_CONTAINER_COUNT) {
            if (!queued_any && !single_root) {
                single_root = item;
            } else {
                if (!queued_any) {
                    traversal_reset(traversal);
                    queue_item_container(state->store, single_root, traversal);
                    queued_any = 1;
                }
                queue_item_container(state->store, item, traversal);
            }
        }
    }
    if (!queued_any && single_root && state->store) {
        const InventoryContainer* container =
            &state->store->containers[single_root->container];
        if (container->used && container->item_type == single_root->type) {
            uint8_t size = container->size > INVENTORY_CONTAINER_MAX
                ? (uint8_t)INVENTORY_CONTAINER_MAX : container->size;
            for (uint8_t i = 0; i < size; ++i) {
                const InventoryItem* child = &container->items[i];
                if (child->type == item_type) {
                    if (want_stack < 0) want_stack = inventory_item_is_stackable(child);
                    count += want_stack
                        ? (child->subtype > 0 ? (uint32_t)child->subtype : 1u) : 1u;
                }
                if (child->container < INVENTORY_CONTAINER_COUNT) {
                    if (!queued_any) {
                        traversal_reset(traversal);
                        traversal_queue(traversal, single_root->container);
                        (void)traversal_pop(traversal);
                        queued_any = 1;
                    }
                    queue_item_container(state->store, child, traversal);
                }
            }
        }
    }
    if (!queued_any) {
        return count;
    }
    uint16_t container_id;
    while ((container_id = traversal_pop(traversal)) != INVENTORY_NO_CONTAINER) {
        const InventoryContainer* container = container_at(state, container_id);
        if (!container) continue;
        uint8_t size = container->size > INVENTORY_CONTAINER_MAX
            ? (uint8_t)INVENTORY_CONTAINER_MAX : container->size;
        for (uint8_t i = 0; i < size; ++i) {
            const InventoryItem* child = &container->items[i];
            if (child->type == item_type) {
                if (want_stack < 0) want_stack = inventory_item_is_stackable(child);
                count += want_stack
                    ? (child->subtype > 0 ? (uint32_t)child->subtype : 1u) : 1u;
            }
            if (child->container < INVENTORY_CONTAINER_COUNT) {
                queue_item_container(state->store, child, traversal);
            }
        }
    }
    return count;
}

static uint32_t coin_value_for_item(const InventoryItem* item)
{
    uint16_t t = item->type;
    if (t >= ITEM_GOLD_COIN_ID && t <= ITEM_CRYSTAL_COIN_ID) {
        if (t == ITEM_GOLD_COIN_ID) {
            return (uint32_t)(item->subtype > 0 ? item->subtype : 1);
        }
        if (t == ITEM_PLATINUM_COIN_ID) {
            return (uint32_t)(item->subtype > 0 ? item->subtype : 1) * 100u;
        }
        if (t == ITEM_CRYSTAL_COIN_ID) {
            return (uint32_t)(item->subtype > 0 ? item->subtype : 1) * 10000u;
        }
    }
    return 0u;
}

uint32_t inventory_count_money(const InventoryState* state)
{
    if (!state) {
        return 0;
    }
    uint64_t total = 0;
    InventoryTraversal* traversal = &g_inventory_traversal;
    int queued_any = 0;
    const InventoryItem* single_root = 0;

    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        const InventoryItem* item = &state->slots[slot];
        total += coin_value_for_item(item);
        if (item->container < INVENTORY_CONTAINER_COUNT) {
            if (!queued_any && !single_root) {
                single_root = item;
            } else {
                if (!queued_any) {
                    traversal_reset(traversal);
                    queue_item_container(state->store, single_root, traversal);
                    queued_any = 1;
                }
                queue_item_container(state->store, item, traversal);
            }
        }
    }
    if (!queued_any && single_root && state->store) {
        const InventoryContainer* container =
            &state->store->containers[single_root->container];
        if (container->used && container->item_type == single_root->type) {
            uint8_t size = container->size > INVENTORY_CONTAINER_MAX
                ? (uint8_t)INVENTORY_CONTAINER_MAX : container->size;
            for (uint8_t i = 0; i < size; ++i) {
                const InventoryItem* child = &container->items[i];
                total += coin_value_for_item(child);
                if (child->container < INVENTORY_CONTAINER_COUNT) {
                    if (!queued_any) {
                        traversal_reset(traversal);
                        traversal_queue(traversal, single_root->container);
                        (void)traversal_pop(traversal);
                        queued_any = 1;
                    }
                    queue_item_container(state->store, child, traversal);
                }
            }
        }
    }
    if (!queued_any) {
        return total > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)total;
    }
    uint16_t container_id;
    while ((container_id = traversal_pop(traversal)) != INVENTORY_NO_CONTAINER) {
        const InventoryContainer* container = container_at(state, container_id);
        if (!container) continue;
        uint8_t size = container->size > INVENTORY_CONTAINER_MAX
            ? (uint8_t)INVENTORY_CONTAINER_MAX : container->size;
        for (uint8_t i = 0; i < size; ++i) {
            const InventoryItem* child = &container->items[i];
            total += coin_value_for_item(child);
            if (child->container < INVENTORY_CONTAINER_COUNT) {
                queue_item_container(state->store, child, traversal);
            }
        }
    }
    return total > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)total;
}

int inventory_delete_item(InventoryState* state, uint16_t item_type, uint32_t amount)
{
    if (!state || !item_type || amount == 0) {
        return 0;
    }
    if (inventory_count_item(state, item_type) < amount) {
        return 0;
    }
    uint32_t remaining = amount;

    /* First pass: containers */
    InventoryTraversal* traversal = &g_inventory_traversal;
    traversal_reset(traversal);
    /* A matching item may itself own a container tree. Releasing it inside
     * the outer walk would reset the shared traversal and skip or revisit
     * unrelated inventory. Queue those roots in a separate reusable bitset
     * and drain them only after both deletion passes finish. */
    InventoryTraversal* deferred_releases = &g_inventory_deferred_releases;
    traversal_reset(deferred_releases);

    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        queue_item_container(state->store, &state->slots[slot], traversal);
    }
    uint16_t container_id;
    while (remaining > 0 &&
           (container_id = traversal_pop(traversal)) != INVENTORY_NO_CONTAINER) {
        InventoryContainer* container = container_mut(state, container_id);
        if (!container || !container->used) continue;
        for (int i = (int)container->size - 1; i >= 0 && remaining > 0; --i) {
            InventoryItem* child = &container->items[i];
            if (child->type != item_type) {
                queue_item_container(state->store, child, traversal);
                continue;
            }
            if (inventory_item_is_stackable(child)) {
                uint8_t count = child->subtype > 0 ? child->subtype : 1;
                if (count <= remaining) {
                    remaining -= count;
                    queue_release_container(state->store, deferred_releases,
                                            child->container, child->type);
                    for (uint8_t j = (uint8_t)i; j + 1 < container->size; ++j) {
                        container->items[j] = container->items[j + 1];
                    }
                    --container->size;
                    clear_item(&container->items[container->size]);
                } else {
                    child->subtype = (uint8_t)(count - remaining);
                    remaining = 0;
                    break;
                }
            } else {
                remaining -= 1;
                queue_release_container(state->store, deferred_releases,
                                        child->container, child->type);
                for (uint8_t j = (uint8_t)i; j + 1 < container->size; ++j) {
                    container->items[j] = container->items[j + 1];
                }
                --container->size;
                clear_item(&container->items[container->size]);
            }
        }
    }

    /* Second pass: direct slots */
    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT && remaining > 0; ++slot) {
        InventoryItem* item = &state->slots[slot];
        if (item->type != item_type) continue;
        if (inventory_item_is_stackable(item)) {
            uint8_t count = item->subtype > 0 ? item->subtype : 1;
            if (count <= remaining) {
                remaining -= count;
                queue_release_container(state->store, deferred_releases,
                                        item->container, item->type);
                clear_item(item);
            } else {
                item->subtype = (uint8_t)(count - remaining);
                remaining = 0;
                break;
            }
        } else {
            remaining -= 1;
            queue_release_container(state->store, deferred_releases,
                                    item->container, item->type);
            clear_item(item);
        }
    }
    release_queued_containers(state->store, deferred_releases);
    return remaining == 0;
}

static uint8_t bow_ammo_type_info(uint16_t item_type)
{
    WorldMapEquipmentInfo weapon;
    if (world_map_item_equipment_info(item_type, &weapon) &&
        (weapon.flags & WORLD_MAP_EQUIPMENT_BOW) &&
        weapon.ammo_type != 0) {
        return weapon.ammo_type;
    }
    if (item_type == 3350u) return 2u; /* Bow -> Arrows */
    if (item_type == 3349u) return 1u; /* Crossbow -> Bolts */
    return 0u;
}

static int ammo_item_info(uint16_t item_type, uint8_t* out_ammo_type,
                          uint8_t* out_attack)
{
    WorldMapEquipmentInfo ammunition;
    if (world_map_item_equipment_info(item_type, &ammunition) &&
        (ammunition.flags & WORLD_MAP_EQUIPMENT_AMMO) &&
        ammunition.ammo_type != 0) {
        if (out_ammo_type) *out_ammo_type = ammunition.ammo_type;
        if (out_attack) *out_attack = ammunition.attack;
        return 1;
    }
    switch (item_type) {
    case 3450u: /* Power Bolt */
        if (out_ammo_type) *out_ammo_type = 1u;
        if (out_attack) *out_attack = 50u;
        return 1;
    case 3446u: /* Bolt */
        if (out_ammo_type) *out_ammo_type = 1u;
        if (out_attack) *out_attack = 30u;
        return 1;
    case 3449u: /* Burst Arrow */
        if (out_ammo_type) *out_ammo_type = 2u;
        if (out_attack) *out_attack = 28u;
        return 1;
    case 3447u: /* Arrow */
        if (out_ammo_type) *out_ammo_type = 2u;
        if (out_attack) *out_attack = 25u;
        return 1;
    case 3448u: /* Poison Arrow */
        if (out_ammo_type) *out_ammo_type = 2u;
        if (out_attack) *out_attack = 22u;
        return 1;
    default:
        return 0;
    }
}

int inventory_reload_ammunition(InventoryState* state)
{
    if (!state || !state->store || state->slots[10].type != ITEM_NONE) {
        return 0;
    }

    uint8_t ammo_type = 0;
    for (uint8_t slot = 5; slot <= 6; ++slot) {
        ammo_type = bow_ammo_type_info(state->slots[slot].type);
        if (ammo_type != 0) {
            break;
        }
    }
    if (ammo_type == 0) {
        return 0;
    }

    /* Follow only roots attached to carried slots. Open floor-container
     * windows are deliberately excluded, even if they happen to be valid.
     * Prefer highest-attack compatible ammunition (e.g. Power Bolt > Bolt). */
    InventoryTraversal* traversal = &g_inventory_traversal;
    traversal_reset(traversal);
    for (uint8_t slot = INVENTORY_FIRST_SLOT;
         slot <= INVENTORY_LAST_SLOT; ++slot) {
        queue_item_container(state->store, &state->slots[slot], traversal);
    }

    uint16_t best_cid = INVENTORY_NO_CONTAINER;
    uint8_t best_index = 0;
    uint8_t best_attack = 0;

    uint16_t container_id;
    while ((container_id = traversal_pop(traversal)) != INVENTORY_NO_CONTAINER) {
        InventoryContainer* container = container_mut(state, container_id);
        if (!container || container->size > INVENTORY_CONTAINER_MAX) {
            continue;
        }
        for (uint8_t index = 0; index < container->size; ++index) {
            InventoryItem* item = &container->items[index];
            uint8_t cand_ammo = 0;
            uint8_t cand_atk = 0;
            if (item->subtype > 0 && inventory_item_is_stackable(item) &&
                ammo_item_info(item->type, &cand_ammo, &cand_atk) &&
                cand_ammo == ammo_type) {
                if (best_cid == INVENTORY_NO_CONTAINER || cand_atk > best_attack) {
                    best_cid = container_id;
                    best_index = index;
                    best_attack = cand_atk;
                }
            }
            queue_item_container(state->store, item, traversal);
        }
    }
    if (best_cid != INVENTORY_NO_CONTAINER) {
        InventoryContainer* best_c = container_mut(state, best_cid);
        if (best_c && best_index < best_c->size) {
            const InventoryItem loaded = best_c->items[best_index];
            ItemLocation source;
            source.kind = LOCATION_CONTAINER;
            source.owner = best_cid;
            source.index = best_index;
            remove_location(state, &source);
            state->slots[10] = loaded;
            return 1;
        }
    }
    return 0;
}

int inventory_give_item(InventoryState* state, InventoryItem item)
{
    if (!state || item.type == ITEM_NONE) {
        return 0;
    }
    /* 1. Try to merge into an existing stackable stack in carried containers */
    int single_bp_only = 0;
    int bp_has_nested = 0;
    InventoryContainer* fast_bp = 0;
    if (state->store && state->slots[3].container < INVENTORY_CONTAINER_COUNT) {
        single_bp_only = 1;
        for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
            if (slot != 3u && state->slots[slot].container < INVENTORY_CONTAINER_COUNT) {
                single_bp_only = 0;
                break;
            }
        }
        if (single_bp_only) {
            InventoryContainer* bp = container_mut(state, state->slots[3].container);
            if (bp && bp->used && bp->item_type == state->slots[3].type) {
                fast_bp = bp;
            } else {
                single_bp_only = 0;
            }
        }
    }
    if (inventory_item_is_stackable(&item) && item.subtype > 0) {
        if (single_bp_only && fast_bp) {
            for (uint8_t i = 0; i < fast_bp->size && item.subtype > 0; ++i) {
                InventoryItem* child = &fast_bp->items[i];
                if (child->type == item.type && child->subtype < 100) {
                    uint8_t space = (uint8_t)(100 - child->subtype);
                    uint8_t add = item.subtype < space ? item.subtype : space;
                    child->subtype = (uint8_t)(child->subtype + add);
                    item.subtype = (uint8_t)(item.subtype - add);
                }
                if (child->container < INVENTORY_CONTAINER_COUNT) {
                    bp_has_nested = 1;
                }
            }
            if (item.subtype == 0) {
                return 1;
            }
        }
        if (!single_bp_only || bp_has_nested) {
            InventoryTraversal* traversal = &g_inventory_traversal;
            traversal_reset(traversal);
            for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
                queue_item_container(state->store, &state->slots[slot], traversal);
            }
            uint16_t container_id;
            while (item.subtype > 0 &&
                   (container_id = traversal_pop(traversal)) != INVENTORY_NO_CONTAINER) {
                InventoryContainer* container = container_mut(state, container_id);
                if (!container || !container->used) continue;
                for (uint8_t i = 0; i < container->size && item.subtype > 0; ++i) {
                    InventoryItem* child = &container->items[i];
                    if (child->type == item.type && child->subtype < 100) {
                        uint8_t space = (uint8_t)(100 - child->subtype);
                        uint8_t add = item.subtype < space ? item.subtype : space;
                        child->subtype = (uint8_t)(child->subtype + add);
                        item.subtype = (uint8_t)(item.subtype - add);
                    }
                    queue_item_container(state->store, child, traversal);
                }
            }
            if (item.subtype == 0) {
                return 1;
            }
        }
    }

    /* 1.5 If item is a container and backpack slot (slot 3) is empty, equip it */
    if (inventory_item_is_container(&item) && state->slots[3].type == ITEM_NONE) {
        state->slots[3] = item;
        return 1;
    }

    /* 2. Try to put into equipped backpack (slot 3) */
    if (state->slots[3].container < INVENTORY_CONTAINER_COUNT) {
        uint16_t bp_id = state->slots[3].container;
        InventoryContainer* bp = fast_bp ? fast_bp : container_mut(state, bp_id);
        if (bp && bp->used && insert_container_item(state, bp_id, 0, &item)) {
            return 1;
        }
    }

    /* 3. Try any other carried container */
    if (!single_bp_only || bp_has_nested || fast_bp) {
        int need_full_walk = !single_bp_only || bp_has_nested;
        if (!need_full_walk && fast_bp) {
            for (uint8_t i = 0; i < fast_bp->size; ++i) {
                if (fast_bp->items[i].container < INVENTORY_CONTAINER_COUNT) {
                    need_full_walk = 1;
                    break;
                }
            }
        }
        if (need_full_walk) {
            InventoryTraversal* traversal = &g_inventory_traversal;
            traversal_reset(traversal);
            for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
                queue_item_container(state->store, &state->slots[slot], traversal);
            }
            uint16_t container_id;
            while ((container_id = traversal_pop(traversal)) != INVENTORY_NO_CONTAINER) {
                InventoryContainer* container = container_mut(state, container_id);
                if (!container || !container->used) continue;
                if (insert_container_item(state, container_id, 0, &item)) {
                    return 1;
                }
                for (uint8_t i = 0; i < container->size; ++i) {
                    queue_item_container(state->store, &container->items[i], traversal);
                }
            }
        }
    }

    /* 4. Try hands (slot 5 right hand, slot 6 left hand) or arrow slot 10 */
    if (state->slots[5].type == ITEM_NONE) {
        state->slots[5] = item;
        return 1;
    }
    if (state->slots[6].type == ITEM_NONE) {
        state->slots[6] = item;
        return 1;
    }
    if (state->slots[10].type == ITEM_NONE && inventory_item_is_stackable(&item)) {
        state->slots[10] = item;
        return 1;
    }
    return 0;
}

int inventory_delete_money(InventoryState* state, uint32_t amount)
{
    if (!state || amount == 0) {
        return 0;
    }
    if (inventory_count_money(state) < amount) {
        return 0;
    }
    uint32_t gold_count = inventory_count_item(state, ITEM_GOLD_COIN_ID);
    if (gold_count >= amount) {
        return inventory_delete_item(state, ITEM_GOLD_COIN_ID, amount);
    }
    uint32_t needed = amount;
    if (gold_count > 0) {
        inventory_delete_item(state, ITEM_GOLD_COIN_ID, gold_count);
        needed -= gold_count;
    }
    /* Check platinum coins (1 plat = 100 gold) */
    uint32_t plat_needed = (needed + 99) / 100;
    uint32_t plat_count = inventory_count_item(state, ITEM_PLATINUM_COIN_ID);
    if (plat_count >= plat_needed) {
        inventory_delete_item(state, ITEM_PLATINUM_COIN_ID, plat_needed);
        uint32_t change = (plat_needed * 100) - needed;
        while (change > 0) {
            uint8_t chunk = (uint8_t)(change > 100 ? 100 : change);
            InventoryItem coins;
            inventory_make_item(ITEM_GOLD_COIN_ID, chunk, &coins);
            inventory_give_item(state, coins);
            change -= chunk;
        }
        return 1;
    }
    /* Check crystal coins (1 crystal = 10000 gold) */
    uint32_t cryst_needed = (needed + 9999) / 10000;
    if (inventory_delete_item(state, ITEM_CRYSTAL_COIN_ID, cryst_needed)) {
        uint32_t change = (cryst_needed * 10000) - needed;
        uint32_t plat_change = change / 100;
        uint32_t gold_change = change % 100;
        while (plat_change > 0) {
            uint8_t chunk = (uint8_t)(plat_change > 100 ? 100 : plat_change);
            InventoryItem coins;
            inventory_make_item(ITEM_PLATINUM_COIN_ID, chunk, &coins);
            inventory_give_item(state, coins);
            plat_change -= chunk;
        }
        if (gold_change > 0) {
            InventoryItem coins;
            inventory_make_item(ITEM_GOLD_COIN_ID, (uint8_t)gold_change, &coins);
            inventory_give_item(state, coins);
        }
        return 1;
    }
    return 0;
}
