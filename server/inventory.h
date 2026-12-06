/*
 * inventory.h - compact equipment and container model.
 *
 * Container contents live in a fixed world-owned pool. Items carry stable
 * handles into that pool, so a bag and its complete nested tree can move
 * between players and the floor without copying or heap allocation.
 */
#ifndef TIBIAESP_INVENTORY_H
#define TIBIAESP_INVENTORY_H

#include <stdint.h>

#include "netmsg.h"

#define INVENTORY_FIRST_SLOT       1
#define INVENTORY_LAST_SLOT       10
#define INVENTORY_WINDOW_COUNT    16
/* World storage lives in PSRAM on ESP32. Allow several fully supplied
 * high-level characters, plus a staged replacement kit during /play. */
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define INVENTORY_CONTAINER_COUNT 4096
#else
#define INVENTORY_CONTAINER_COUNT 16384
#endif
/* Fixed per-container storage budget. Catalogues may describe larger static
 * map containers; inventory.cpp consistently exposes this bounded effective
 * capacity so the wire view can never promise slots the store cannot hold. */
#define INVENTORY_CONTAINER_MAX   20
#define INVENTORY_NO_CONTAINER  0xFFFFu
#define INVENTORY_OWNED_ROOT    0xFFFEu

enum InventoryItemKind {
    INVENTORY_ITEM_PLAIN,
    INVENTORY_ITEM_STACKABLE,
    INVENTORY_ITEM_FLUID
};

/* Ring & Amulet Item IDs (inactive and active counterparts) */
#define ITEM_STEALTH_RING            3049
#define ITEM_STEALTH_RING_ACTIVE     3086
#define ITEM_POWER_RING              3050
#define ITEM_POWER_RING_ACTIVE       3087
#define ITEM_ENERGY_RING             3051
#define ITEM_ENERGY_RING_ACTIVE      3088
#define ITEM_LIFE_RING               3052
#define ITEM_LIFE_RING_ACTIVE        3089
#define ITEM_TIME_RING               3053
#define ITEM_TIME_RING_ACTIVE        3090
#define ITEM_SWORD_RING              3091
#define ITEM_SWORD_RING_ACTIVE       3094
#define ITEM_AXE_RING                3092
#define ITEM_AXE_RING_ACTIVE         3095
#define ITEM_CLUB_RING               3093
#define ITEM_CLUB_RING_ACTIVE        3096
#define ITEM_DWARVEN_RING            3097
#define ITEM_DWARVEN_RING_ACTIVE     3099
#define ITEM_RING_OF_HEALING         3098
#define ITEM_RING_OF_HEALING_ACTIVE  3100
#define ITEM_AMULET_OF_LOSS          3057
#define ITEM_PARALYZE_RUNE           3165
#define ITEM_INTENSE_HEALING_RUNE    3152
#define ITEM_ANTIDOTE_RUNE           3153
#define ITEM_MUG                     2880

#define LIQUID_EMPTY                 0
#define LIQUID_WATER                 1
#define LIQUID_WINE                  2
#define LIQUID_BEER                  3
#define LIQUID_MANA                  10
#define LIQUID_LIFE                  11

enum RingEffectKind {
    RING_EFFECT_NONE = 0,
    RING_EFFECT_SKILL_FIST,
    RING_EFFECT_SKILL_CLUB,
    RING_EFFECT_SKILL_SWORD,
    RING_EFFECT_SKILL_AXE,
    RING_EFFECT_SPEED,
    RING_EFFECT_INVIS,
    RING_EFFECT_REGEN_LIFE,
    RING_EFFECT_REGEN_ROH,
    RING_EFFECT_ENERGY,
    RING_EFFECT_DWARVEN
};

struct RingDefinition {
    uint16_t inactive_id;
    uint16_t active_id;
    uint32_t duration_sec;
    uint8_t  effect_kind;
    int8_t   skill_bonus;
};

const RingDefinition* ring_definition_by_inactive(uint16_t id);
const RingDefinition* ring_definition_by_active(uint16_t id);
const RingDefinition* ring_definition_find(uint16_t id);

struct InventoryItem {
    uint16_t type;           /* Tibia 7.70 client TypeID */
    uint16_t container;      /* stable world-pool handle or NO_CONTAINER */
    /* Absolute wrap-safe deadline while the current type has Expire. A
     * manually paused ExpireStop stage keeps its remaining milliseconds in
     * the same field; zero means that no decay has ever been started. */
    uint32_t expires_at_ms;
    uint16_t action_id;      /* key number or quest action ID */
    uint8_t subtype;         /* stack count or fluid type, when required */
};

struct InventoryContainer {
    uint16_t item_type;
    uint8_t size;
    uint8_t used;
    InventoryItem items[INVENTORY_CONTAINER_MAX];
};

/* These fixed-pool values dominate GameWorld's PSRAM footprint. Keep the
 * field order compact on every supported 32-bit target; persistence writes
 * item fields individually and therefore does not depend on this layout. */
typedef char InventoryItemLayoutMustBeCompact[
    sizeof(InventoryItem) == 12 ? 1 : -1];
typedef char InventoryContainerLayoutMustBeCompact[
    sizeof(InventoryContainer) == 244 ? 1 : -1];

struct InventoryStore {
    InventoryContainer containers[INVENTORY_CONTAINER_COUNT];
};

struct InventoryState {
    InventoryStore* store;
    InventoryItem slots[INVENTORY_LAST_SLOT + 1];
    uint16_t open[INVENTORY_WINDOW_COUNT];
    uint16_t open_anchor[INVENTORY_WINDOW_COUNT];
};

struct InventoryCombatStats {
    uint8_t attack_skill;
    uint8_t defense_skill;
    uint8_t attack;
    uint8_t defense;
    uint8_t armor;
    uint8_t has_shield;
    uint8_t range;              /* maximum catalogue range; fist/melee = 1 */
};

enum InventoryDecayResult {
    INVENTORY_DECAY_NONE,
    INVENTORY_DECAY_TRANSFORMED,
    INVENTORY_DECAY_REMOVED
};

void inventory_store_init(InventoryStore* store);
int inventory_state_init(InventoryState* state, InventoryStore* store);
int inventory_state_init_rookgaard_newbie(InventoryState* state, InventoryStore* store);
void inventory_state_clear(InventoryState* state);

/* Build an independent, combat-ready /play kit for levels 8..500 and
 * vocations 1..8 (knight, paladin, sorcerer, druid, then promotions).
 * out may be uninitialized and is written only on success. The caller owns
 * replacement of any previous state; failure releases only new backing.
 * capacity_hundredths overrides the carrying limit; zero uses classic
 * vocation growth. Supply backpacks fill 90-95% of that carrying capacity. */
int inventory_build_play_loadout(InventoryState* out, InventoryStore* store,
                                 uint16_t level, uint8_t vocation,
                                 uint32_t random_seed,
                                 uint32_t capacity_hundredths = 0);

/* Race defaults used when no weapon or armor overrides them. The server
 * loads these once from mon/human.mon; fixed defaults keep isolated harnesses
 * and the no-data fallback deterministic. */
void inventory_set_race_combat(uint8_t attack, uint8_t defense,
                               uint8_t armor);

/* Append slots 1..10 to the initial login packet. */
void inventory_write_initial(const InventoryState* state, NetMsgWriter* w);

/* Wire helpers shared by floor-item updates. */
void inventory_write_item(NetMsgWriter* w, const InventoryItem* item);
void inventory_write_state(const InventoryState* state, NetMsgWriter* w);
int inventory_item_is_stackable(const InventoryItem* item);
int inventory_item_is_container(const InventoryItem* item);

/* Weight is expressed in the original catalogue's hundredths of an ounce.
 * Complete weight includes every object reachable through nested containers.
 * For a stack, count selects a partial root stack; zero means its full count.
 * Corrupt cycles/duplicate handles are bounded by the fixed store and totals
 * saturate at UINT32_MAX. */
uint32_t inventory_item_complete_weight(const InventoryStore* store,
                                        const InventoryItem* item,
                                        uint8_t count);
uint32_t inventory_total_weight(const InventoryState* state);

/* Build a compact item from a supported client sprite id. subtype is a stack
 * count for stackables, a logical fluid type for fluids, and ignored for
 * plain items. Newly built items have no container backing. */
int inventory_make_item(uint16_t client_id, uint8_t subtype,
                        InventoryItem* item);

/* Allocate container backing for an objects.srv container and return its
 * movable root item. Contents may themselves own container handles. */
int inventory_make_container(InventoryStore* store, uint16_t client_id,
                             const InventoryItem* contents, uint8_t count,
                             InventoryItem* item);

/* Release all container backing reachable from an item, then clear it. */
void inventory_release_item(InventoryStore* store, InventoryItem* item);

/* Start and process the objects.srv decay chain on a movable item. The
 * absolute deadline travels with the value while it moves between the floor,
 * equipment and containers. Container-to-container corpse stages retain the
 * stable backing handle; container-to-plain and final removal recursively
 * release contents exactly like the original corpse cron path. */
void inventory_start_decay(InventoryItem* item, uint32_t now_ms);
int inventory_decay_item(InventoryStore* store, InventoryItem* item,
                         uint32_t now_ms);
unsigned inventory_decay_store(InventoryStore* store, uint32_t now_ms);
/* Return an active absolute deadline. Paused ExpireStop remaining time is
 * deliberately hidden from world scheduling until the item is resumed. */
uint32_t inventory_item_decay_deadline(const InventoryItem* item);
uint32_t inventory_store_next_decay(const InventoryStore* store);

/* Derive combat values from the items currently worn in their proper slots. */
InventoryCombatStats inventory_combat_stats(const InventoryState* state);

/* When slot 10 is empty and a bow is equipped, move one whole compatible
 * ammunition stack from the carried container tree into slot 10. The move
 * preserves the item value and container backing; it never creates or
 * destroys ammunition. Returns 1 when a stack was moved, otherwise 0. */
int inventory_reload_ammunition(InventoryState* state);

/* Find an item at an inventory/container protocol position. */
const InventoryItem* inventory_find(const InventoryState* state,
                                    uint16_t x, uint16_t y, uint8_t z);
InventoryItem* inventory_find_mut(InventoryState* state,
                                  uint16_t x, uint16_t y, uint8_t z);

/* Toggle a source-catalogue ChangeUse light in an inventory/equipment/open
 * container protocol position. The transformed item keeps its absolute
 * decay deadline as it moves; turning an Expire light off pauses its
 * remaining lifetime and turning the corresponding ExpireStop stage on
 * resumes that lifetime instead of refilling it. */
int inventory_toggle_light(InventoryState* state, NetMsgWriter* w,
                           uint16_t x, uint16_t y, uint8_t z,
                           uint16_t sprite_id, uint32_t now_ms);
int inventory_toggle_light_item(InventoryItem* item, uint32_t now_ms);

/* Brightest currently equipped portable source (slots 1..10). Returns its
 * source-backed brightness and stores its colour when color is non-null. */
uint8_t inventory_equipped_light(const InventoryState* state, uint8_t* color);

/* Classify a protocol inventory position by ownership. Equipment and windows
 * rooted in equipped containers are carried; windows rooted on the floor are
 * shared-world storage. Returns 1 for carried, 0 for world, and -1 for an
 * invalid/stale position. */
int inventory_position_is_owned(const InventoryState* state,
                                uint16_t x, uint16_t y);

/* Predict the exact carried-weight change of a valid move. This accounts for
 * partial stack merges and equipment exchanges without mutating the state.
 * added/removed are zero for moves that do not cross the ownership boundary. */
int inventory_move_weight_change(const InventoryState* state,
                                 uint16_t from_x, uint16_t from_y,
                                 uint8_t from_z, uint16_t sprite_id,
                                 uint8_t from_stackpos, uint16_t to_x,
                                 uint16_t to_y, uint8_t to_z, uint8_t count,
                                 uint32_t* added, uint32_t* removed);

/* Open the container at a validated source position in window_id. */
int inventory_open(InventoryState* state, NetMsgWriter* w,
                   uint16_t x, uint16_t y, uint8_t z,
                   uint16_t sprite_id, uint8_t window_id);

/* Open a container whose root currently belongs to the shared floor. */
int inventory_open_world(InventoryState* state, NetMsgWriter* w,
                         const InventoryItem* item, uint16_t sprite_id,
                         uint8_t window_id);

/* Close stale windows and optionally refresh the rest. floor_roots contains
 * the world-container roots that are currently adjacent to this player. */
int inventory_revalidate_windows(InventoryState* state, NetMsgWriter* w,
                                 const uint16_t* floor_roots,
                                 uint8_t floor_root_count, int refresh);

/* Close, navigate to the parent, or resend one client container window. */
void inventory_close(InventoryState* state, uint8_t window_id);
int inventory_up(InventoryState* state, NetMsgWriter* w, uint8_t window_id);
int inventory_refresh(const InventoryState* state, NetMsgWriter* w, uint8_t window_id);

/*
 * Validate and apply client opcode 0x78, then append a synchronized view.
 * Returns 1 when applied, -1 when a valid move was rejected (the view is
 * resynchronized), and 0 for a malformed or stale request.
 */
int inventory_move(InventoryState* state, NetMsgWriter* w,
                   uint16_t from_x, uint16_t from_y, uint8_t from_z,
                   uint16_t sprite_id, uint8_t from_stackpos,
                   uint16_t to_x, uint16_t to_y, uint8_t to_z,
                   uint8_t count);

/* Transfer one item (or part of a stack) across the inventory/world boundary.
 * Both functions append a synchronized inventory view on success. */
int inventory_take(InventoryState* state, NetMsgWriter* w,
                   uint16_t from_x, uint16_t from_y, uint8_t from_z,
                   uint16_t sprite_id, uint8_t count, InventoryItem* taken);
int inventory_put(InventoryState* state,
                  uint16_t to_x, uint16_t to_y, uint8_t to_z,
                  const InventoryItem* item);

/*
 * Consume one food item at a validated protocol position. available_seconds
 * is the remaining room in the player's food condition. Returns 1 when eaten,
 * -1 when the player is too full, and 0 when the item is not usable food.
 */
int inventory_consume_food_item(InventoryItem* item,
                                uint16_t available_seconds,
                                uint16_t* food_seconds, const char** sound,
                                int* remove_item);
int inventory_eat(InventoryState* state, NetMsgWriter* w,
                  uint16_t x, uint16_t y, uint8_t z, uint16_t sprite_id,
                  uint16_t available_seconds, uint16_t* food_seconds,
                  const char** sound);

/* Drink a supported fluid and leave its empty container in place. */
int inventory_drink(InventoryState* state, NetMsgWriter* w,
                    uint16_t x, uint16_t y, uint8_t z, uint16_t sprite_id,
                    uint16_t* mana_gain, uint16_t* hp_gain, const char** sound,
                    uint8_t* fluid_type);

uint16_t inventory_client_id(const InventoryItem* item);

/* Produce a traditional "You see ..." line for inventory items. */
void inventory_look_text(const InventoryItem* item, char* out, int outcap);

/* Coin client IDs */
#define ITEM_GOLD_COIN_ID     3031
#define ITEM_PLATINUM_COIN_ID 3035
#define ITEM_CRYSTAL_COIN_ID  3043

/* Count matching items across slots 1..10 and all carried containers.
 * For stackables, returns the total sum of subtypes. For plain items, returns the count. */
uint32_t inventory_count_item(const InventoryState* state, uint16_t item_type);

/* Count total gold value across all coin types (gold=1, platinum=100, crystal=10000). */
uint32_t inventory_count_money(const InventoryState* state);

/* Delete amount of item_type from player slots and containers. Returns 1 on success, 0 on failure. */
int inventory_delete_item(InventoryState* state, uint16_t item_type, uint32_t amount);

/* Delete gold amount from player. Returns 1 on success, 0 on failure. */
int inventory_delete_money(InventoryState* state, uint32_t amount);

/* Add item into carried containers (preferring equipped backpack slot 3), hands, or arrow slot.
 * Returns 1 if placed, 0 if inventory is completely full. */
int inventory_give_item(InventoryState* state, InventoryItem item);

#endif /* TIBIAESP_INVENTORY_H */
