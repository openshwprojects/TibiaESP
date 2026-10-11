/*
 * inventory.cpp - see inventory.h
 */
#include "inventory.h"

#include <stdio.h>
#include <string.h>

#define SERVER_OPEN_CONTAINER    0x6E
#define SERVER_INVENTORY_ITEM    0x78
#define SERVER_INVENTORY_EMPTY   0x79

enum SampleItemTypeId {
    ITEM_NONE,
    ITEM_BAG,
    ITEM_BACKPACK,
    ITEM_ROPE,
    ITEM_CRYSTAL_RING,
    ITEM_GOLD_COIN,
    ITEM_SWORD,
    ITEM_STEEL_HELMET,
    ITEM_CHAIN_ARMOR,
    ITEM_STUDDED_LEGS,
    ITEM_WOODEN_SHIELD,
    ITEM_ARROW,
    ITEM_LEATHER_BOOTS,
    ITEM_SCARF,
    ITEM_MEAT,
    ITEM_APPLE,
    ITEM_BREAD,
    ITEM_TYPE_COUNT
};

/*
 * OTB server ids identify game objects internally; client ids identify the
 * corresponding Tibia.dat sprites on the wire. Protocol metadata lives here
 * once and mutable items keep only a compact table index.
 */
struct InventoryItemType {
    uint16_t server_id;
    uint16_t client_id;
    uint16_t equipment_slots;
    uint8_t kind;
    uint8_t food_units;
    const char* singular;
    const char* plural;
    const char* eat_sound;
};

/*
 * Tibia 7.7 lets every carried item occupy either hand or the ammo slot.
 * Body-specific flags are added for items that may also be dressed there.
 */
#define EQUIP_SLOT(n)       ((uint16_t)(1u << ((n) - 1)))
#define EQUIP_CARRIED       (EQUIP_SLOT(5) | EQUIP_SLOT(6) | EQUIP_SLOT(10))

/* server/client ids, equipment mask, wire subtype, food, names, eat sound */
static const InventoryItemType g_item_types[ITEM_TYPE_COUNT] = {
    {0,    0,    0,                                  INVENTORY_ITEM_PLAIN,     0,  "nothing",          "nothing",        0},
    {1987, 2853, EQUIP_CARRIED | EQUIP_SLOT(3),       INVENTORY_ITEM_PLAIN,     0,  "a bag",            "bags",           0},
    {1988, 2854, EQUIP_CARRIED | EQUIP_SLOT(3),       INVENTORY_ITEM_PLAIN,     0,  "a backpack",       "backpacks",      0},
    {2120, 3003, EQUIP_CARRIED,                       INVENTORY_ITEM_PLAIN,     0,  "a rope",           "ropes",          0},
    {2124, 3007, EQUIP_CARRIED | EQUIP_SLOT(9),       INVENTORY_ITEM_PLAIN,     0,  "a crystal ring",   "crystal rings",  0},
    {2148, 3031, EQUIP_CARRIED,                       INVENTORY_ITEM_STACKABLE, 0,  "a gold coin",      "gold coins",     0},
    {2376, 3264, EQUIP_CARRIED,                       INVENTORY_ITEM_PLAIN,     0,  "a sword",          "swords",         0},
    {2457, 3351, EQUIP_CARRIED | EQUIP_SLOT(1),       INVENTORY_ITEM_PLAIN,     0,  "a steel helmet",   "steel helmets",  0},
    {2464, 3358, EQUIP_CARRIED | EQUIP_SLOT(4),       INVENTORY_ITEM_PLAIN,     0,  "a chain armor",    "chain armors",   0},
    {2468, 3362, EQUIP_CARRIED | EQUIP_SLOT(7),       INVENTORY_ITEM_PLAIN,     0,  "studded legs",     "studded legs",   0},
    {2512, 3412, EQUIP_CARRIED,                       INVENTORY_ITEM_PLAIN,     0,  "a wooden shield",  "wooden shields", 0},
    {2544, 3447, EQUIP_CARRIED,                       INVENTORY_ITEM_STACKABLE, 0,  "an arrow",         "arrows",         0},
    {2643, 3552, EQUIP_CARRIED | EQUIP_SLOT(8),       INVENTORY_ITEM_PLAIN,     0,  "leather boots",    "leather boots",  0},
    {2661, 3572, EQUIP_CARRIED | EQUIP_SLOT(2),       INVENTORY_ITEM_PLAIN,     0,  "a scarf",          "scarves",        0},
    {2666, 3577, EQUIP_CARRIED,                       INVENTORY_ITEM_STACKABLE, 15, "meat",             "pieces of meat", "Munch."},
    {2674, 3585, EQUIP_CARRIED,                       INVENTORY_ITEM_STACKABLE, 6,  "an apple",         "apples",         "Yum."},
    {2689, 3600, EQUIP_CARRIED,                       INVENTORY_ITEM_STACKABLE, 10, "bread",            "loaves of bread","Crunch."}
};

struct SampleContainerType {
    uint8_t item_type;
    const char* name;
    uint8_t capacity;
};

static const SampleContainerType g_container_types[INVENTORY_CONTAINER_COUNT] = {
    {ITEM_BACKPACK, "Backpack", 20},
    {ITEM_BAG, "Bag", 8}
};

static const InventoryItem g_initial_backpack[] = {
    {ITEM_ROPE,       0, INVENTORY_NO_CONTAINER},
    {ITEM_GOLD_COIN, 75, INVENTORY_NO_CONTAINER},
    {ITEM_BAG,        0, 1},
    {ITEM_MEAT,       1, INVENTORY_NO_CONTAINER}
};

static const InventoryItem g_initial_bag[] = {
    {ITEM_GOLD_COIN, 37, INVENTORY_NO_CONTAINER},
    {ITEM_APPLE,      1, INVENTORY_NO_CONTAINER},
    {ITEM_BREAD,      1, INVENTORY_NO_CONTAINER},
    {ITEM_ARROW,     20, INVENTORY_NO_CONTAINER}
};

static const InventoryItem g_initial_slots[INVENTORY_LAST_SLOT + 1] = {
    {ITEM_NONE,           0, INVENTORY_NO_CONTAINER}, /* unused slot zero */
    {ITEM_STEEL_HELMET,   0, INVENTORY_NO_CONTAINER},
    {ITEM_SCARF,          0, INVENTORY_NO_CONTAINER},
    {ITEM_BACKPACK,       0, 0},
    {ITEM_CHAIN_ARMOR,    0, INVENTORY_NO_CONTAINER},
    {ITEM_SWORD,          0, INVENTORY_NO_CONTAINER},
    {ITEM_WOODEN_SHIELD,  0, INVENTORY_NO_CONTAINER},
    {ITEM_STUDDED_LEGS,   0, INVENTORY_NO_CONTAINER},
    {ITEM_LEATHER_BOOTS,  0, INVENTORY_NO_CONTAINER},
    {ITEM_CRYSTAL_RING,   0, INVENTORY_NO_CONTAINER},
    {ITEM_ARROW,        100, INVENTORY_NO_CONTAINER}
};

enum ItemLocationKind {
    LOCATION_INVALID,
    LOCATION_SLOT,
    LOCATION_CONTAINER
};

struct ItemLocation {
    uint8_t kind;
    uint8_t owner;
    uint8_t index;
};

static const InventoryItemType* item_type(const InventoryItem* item)
{
    if (!item || item->type == ITEM_NONE || item->type >= ITEM_TYPE_COUNT) {
        return &g_item_types[ITEM_NONE];
    }
    return &g_item_types[item->type];
}

static void clear_item(InventoryItem* item)
{
    item->type = ITEM_NONE;
    item->subtype = 0;
    item->container = INVENTORY_NO_CONTAINER;
}

static void add_item(NetMsgWriter* w, const InventoryItem* item)
{
    const InventoryItemType* type = item_type(item);
    nmw_u16(w, type->client_id);
    if (type->kind != INVENTORY_ITEM_PLAIN) {
        nmw_u8(w, item->subtype);
    }
}

void inventory_write_item(NetMsgWriter* w, const InventoryItem* item)
{
    add_item(w, item);
}

uint16_t inventory_client_id(const InventoryItem* item)
{
    return item_type(item)->client_id;
}

int inventory_item_is_stackable(const InventoryItem* item)
{
    return item_type(item)->kind == INVENTORY_ITEM_STACKABLE;
}

static uint8_t container_parent(const InventoryState* state, uint8_t child)
{
    for (uint8_t parent = 0; parent < INVENTORY_CONTAINER_COUNT; ++parent) {
        for (uint8_t i = 0; i < state->container_sizes[parent]; ++i) {
            if (state->containers[parent][i].container == child) {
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
                            uint8_t window_id, uint8_t container_id)
{
    const SampleContainerType* container = &g_container_types[container_id];
    nmw_u8(w, SERVER_OPEN_CONTAINER);
    nmw_u8(w, window_id);
    nmw_u16(w, g_item_types[container->item_type].client_id);
    nmw_string(w, container->name);
    nmw_u8(w, container->capacity);
    nmw_u8(w, container_parent(state, container_id) != INVENTORY_NO_CONTAINER ? 1 : 0);
    nmw_u8(w, state->container_sizes[container_id]);
    for (uint8_t i = 0; i < state->container_sizes[container_id]; ++i) {
        add_item(w, &state->containers[container_id][i]);
    }
}

static void write_open_containers(const InventoryState* state, NetMsgWriter* w)
{
    for (uint8_t window_id = 0; window_id < INVENTORY_WINDOW_COUNT; ++window_id) {
        uint8_t container_id = state->open[window_id];
        if (container_id < INVENTORY_CONTAINER_COUNT) {
            write_container(state, w, window_id, container_id);
        }
    }
}

void inventory_state_init(InventoryState* state)
{
    memset(state, 0, sizeof(*state));
    memcpy(state->slots, g_initial_slots, sizeof(g_initial_slots));
    memcpy(state->containers[0], g_initial_backpack, sizeof(g_initial_backpack));
    memcpy(state->containers[1], g_initial_bag, sizeof(g_initial_bag));
    state->container_sizes[0] =
        (uint8_t)(sizeof(g_initial_backpack) / sizeof(g_initial_backpack[0]));
    state->container_sizes[1] =
        (uint8_t)(sizeof(g_initial_bag) / sizeof(g_initial_bag[0]));
    memset(state->open, INVENTORY_NO_CONTAINER, sizeof(state->open));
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
        uint8_t container_id = state->open[window_id];
        if (container_id < INVENTORY_CONTAINER_COUNT &&
            z < state->container_sizes[container_id]) {
            return &state->containers[container_id][z];
        }
    }
    return 0;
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
        item->container >= INVENTORY_CONTAINER_COUNT) {
        return 0;
    }
    state->open[window_id] = item->container;
    write_container(state, w, window_id, item->container);
    return 1;
}

void inventory_close(InventoryState* state, uint8_t window_id)
{
    if (window_id < INVENTORY_WINDOW_COUNT) {
        state->open[window_id] = INVENTORY_NO_CONTAINER;
    }
}

int inventory_up(InventoryState* state, NetMsgWriter* w, uint8_t window_id)
{
    if (window_id >= INVENTORY_WINDOW_COUNT) {
        return 0;
    }
    uint8_t container_id = state->open[window_id];
    if (container_id >= INVENTORY_CONTAINER_COUNT) {
        return 0;
    }
    uint8_t parent = container_parent(state, container_id);
    if (parent >= INVENTORY_CONTAINER_COUNT) {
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
    uint8_t container_id = state->open[window_id];
    if (container_id >= INVENTORY_CONTAINER_COUNT) {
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
        uint8_t container_id = state->open[window_id];
        if (container_id >= INVENTORY_CONTAINER_COUNT) {
            return 0;
        }
        if (require_item && z >= state->container_sizes[container_id]) {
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
    if (location->kind == LOCATION_CONTAINER &&
        location->index < state->container_sizes[location->owner]) {
        return &state->containers[location->owner][location->index];
    }
    return 0;
}

static void remove_location(InventoryState* state, const ItemLocation* location)
{
    if (location->kind == LOCATION_SLOT) {
        clear_item(&state->slots[location->index]);
        return;
    }
    uint8_t size = state->container_sizes[location->owner];
    for (uint8_t i = location->index; i + 1 < size; ++i) {
        state->containers[location->owner][i] =
            state->containers[location->owner][i + 1];
    }
    --state->container_sizes[location->owner];
    clear_item(&state->containers[location->owner][size - 1]);
}

static int insert_container_item(InventoryState* state, uint8_t container_id,
                                 uint8_t index, const InventoryItem* item)
{
    uint8_t size = state->container_sizes[container_id];
    if (size >= g_container_types[container_id].capacity) {
        return 0;
    }
    if (index == 0xFF || index > size) {
        index = size;
    }
    for (int i = size; i > index; --i) {
        state->containers[container_id][i] =
            state->containers[container_id][i - 1];
    }
    state->containers[container_id][index] = *item;
    ++state->container_sizes[container_id];
    return 1;
}

static int creates_container_cycle(const InventoryState* state,
                                   uint8_t moving_container,
                                   uint8_t destination_container)
{
    if (moving_container >= INVENTORY_CONTAINER_COUNT) {
        return 0;
    }
    uint8_t current = destination_container;
    for (uint8_t depth = 0; depth < INVENTORY_CONTAINER_COUNT; ++depth) {
        if (current == moving_container) {
            return 1;
        }
        current = container_parent(state, current);
        if (current >= INVENTORY_CONTAINER_COUNT) {
            return 0;
        }
    }
    return 1;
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

static int item_fits_slot(const InventoryItem* item, uint8_t slot)
{
    return (item_type(item)->equipment_slots & EQUIP_SLOT(slot)) != 0;
}

static int reject_move(const InventoryState* state, NetMsgWriter* w)
{
    write_move_state(state, w);
    return -1;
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
    const InventoryItemType* moving_type = item_type(&moving);
    uint8_t move_count = 1;
    if (moving_type->kind == INVENTORY_ITEM_STACKABLE) {
        if (count == 0) {
            return 0;
        }
        move_count = count < moving.subtype ? count : moving.subtype;
    }

    /* Dropping onto a container icon means dropping into that container. */
    InventoryItem* target = location_item(state, &to);
    if (target && target->container < INVENTORY_CONTAINER_COUNT) {
        to.kind = LOCATION_CONTAINER;
        to.owner = target->container;
        to.index = 0xFF;
        target = 0;
    }

    if (to.kind == LOCATION_CONTAINER &&
        creates_container_cycle(state, moving.container, to.owner)) {
        return 0;
    }

    if (to.kind == LOCATION_SLOT && !item_fits_slot(&moving, to.index)) {
        return reject_move(state, w);
    }

    target = location_item(state, &to);
    if (target && target->type == moving.type &&
        moving_type->kind == INVENTORY_ITEM_STACKABLE) {
        uint8_t free_count = (uint8_t)(100 - target->subtype);
        uint8_t merged = move_count < free_count ? move_count : free_count;
        if (merged == 0) {
            return 0;
        }
        target->subtype = (uint8_t)(target->subtype + merged);
        source->subtype = (uint8_t)(source->subtype - merged);
        if (source->subtype == 0) {
            remove_location(state, &from);
        }
        write_move_state(state, w);
        return 1;
    }

    int moving_whole_item = moving_type->kind != INVENTORY_ITEM_STACKABLE ||
                            move_count == moving.subtype;

    if (to.kind == LOCATION_SLOT) {
        target = &state->slots[to.index];
        if (target->type != ITEM_NONE) {
            if (!moving_whole_item) {
                return 0;
            }
            if (from.kind == LOCATION_SLOT &&
                !item_fits_slot(target, from.index)) {
                return reject_move(state, w);
            }
            if (from.kind == LOCATION_CONTAINER &&
                creates_container_cycle(state, target->container, from.owner)) {
                return 0;
            }
            InventoryItem exchanged = *target;
            *target = moving;
            *location_item(state, &from) = exchanged;
        } else {
            InventoryItem placed = moving;
            placed.subtype = moving_type->kind == INVENTORY_ITEM_STACKABLE ? move_count : moving.subtype;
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

    uint8_t destination_size = state->container_sizes[to.owner];
    int source_leaves_destination = moving_whole_item &&
        from.kind == LOCATION_CONTAINER && from.owner == to.owner;
    if (destination_size >= g_container_types[to.owner].capacity &&
        !source_leaves_destination) {
        return 0;
    }

    InventoryItem placed = moving;
    placed.subtype = moving_type->kind == INVENTORY_ITEM_STACKABLE ? move_count : moving.subtype;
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
        return 0; /* capacity was validated; retained as a defensive guard */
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
    if (!source || inventory_client_id(source) != sprite_id) {
        return 0;
    }

    *taken = *source;
    const InventoryItemType* type = item_type(source);
    if (type->kind == INVENTORY_ITEM_STACKABLE) {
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
        remove_location(state, &from);
    }

    write_move_state(state, w);
    return 1;
}

int inventory_put(InventoryState* state, NetMsgWriter* w,
                  uint16_t to_x, uint16_t to_y, uint8_t to_z,
                  const InventoryItem* item)
{
    ItemLocation to;
    if (!item || item->type == ITEM_NONE ||
        !resolve_location(state, to_x, to_y, to_z, 0, &to)) {
        return 0;
    }

    InventoryItem moving = *item;
    InventoryItem* target = location_item(state, &to);
    if (target && target->container < INVENTORY_CONTAINER_COUNT) {
        to.kind = LOCATION_CONTAINER;
        to.owner = target->container;
        to.index = 0xFF;
        target = 0;
    }

    if (to.kind == LOCATION_CONTAINER &&
        creates_container_cycle(state, moving.container, to.owner)) {
        return 0;
    }
    if (to.kind == LOCATION_SLOT && !item_fits_slot(&moving, to.index)) {
        return 0;
    }

    target = location_item(state, &to);
    if (target && target->type == moving.type &&
        inventory_item_is_stackable(&moving)) {
        if ((unsigned)target->subtype + moving.subtype > 100u) {
            return 0;
        }
        target->subtype = (uint8_t)(target->subtype + moving.subtype);
        write_move_state(state, w);
        return 1;
    }
    if (target) {
        return 0;                            /* no floor/equipment exchange yet */
    }

    if (to.kind == LOCATION_SLOT) {
        state->slots[to.index] = moving;
    } else if (!insert_container_item(state, to.owner, to.index, &moving)) {
        return 0;
    }
    write_move_state(state, w);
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
    const InventoryItemType* type = item_type(item);
    if (type->food_units == 0) {
        return 0;
    }

    uint16_t duration = (uint16_t)(type->food_units * 12u);
    if (duration > available_seconds) {
        return -1;
    }

    if (type->kind == INVENTORY_ITEM_STACKABLE && item->subtype > 1) {
        --item->subtype;
    } else {
        remove_location(state, &location);
    }
    *food_seconds = duration;
    *sound = type->eat_sound;
    write_move_state(state, w);
    return 1;
}

void inventory_look_text(const InventoryItem* item, char* out, int outcap)
{
    if (!item || outcap <= 0) {
        return;
    }
    const InventoryItemType* type = item_type(item);
    if (type->kind == INVENTORY_ITEM_STACKABLE && item->subtype > 1) {
        snprintf(out, (size_t)outcap, "You see %u %s.",
                 (unsigned)item->subtype, type->plural);
    } else {
        snprintf(out, (size_t)outcap, "You see %s.", type->singular);
    }
    out[outcap - 1] = 0;
}
