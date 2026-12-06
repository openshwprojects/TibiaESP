/*
 * world_map.h - read-only loader for the original Tibia 7.7 text sectors.
 *
 * A sector is a 32x32 floor slice named XXXX-YYYY-ZZ.sec. The loader keeps
 * one compact sector cache and reads another sector only when the viewport
 * crosses a sector/floor boundary. No map data is copied into a session.
 */
#ifndef TIBIAESP_WORLD_MAP_H
#define TIBIAESP_WORLD_MAP_H

#include <stdint.h>

#define WORLD_MAP_TILE_ITEMS 10

enum WorldMapItemFlags {
    WORLD_MAP_ITEM_SUBTYPE        = 1,
    WORLD_MAP_ITEM_BLOCKS         = 2,
    WORLD_MAP_ITEM_BEFORE_CREATURE = 4,
    WORLD_MAP_ITEM_FLUID          = 8,
    WORLD_MAP_ITEM_USE            = 16,
    WORLD_MAP_ITEM_ROPE_SPOT      = 32,
    WORLD_MAP_ITEM_TEXT           = 64,
    WORLD_MAP_ITEM_CHANGE_USE     = 128
};

/* Compact, immutable equipment facts loaded from dat/objects.srv.  These
 * flags deliberately describe the original object catalogue rather than
 * guesses based on sprite ids. */
enum WorldMapEquipmentFlags {
    WORLD_MAP_EQUIPMENT_TAKE    = 0x001,
    WORLD_MAP_EQUIPMENT_CLOTHES = 0x002,
    WORLD_MAP_EQUIPMENT_WEAPON  = 0x004,
    WORLD_MAP_EQUIPMENT_SHIELD  = 0x008,
    WORLD_MAP_EQUIPMENT_BOW     = 0x010,
    WORLD_MAP_EQUIPMENT_THROW   = 0x020,
    WORLD_MAP_EQUIPMENT_WAND    = 0x040,
    WORLD_MAP_EQUIPMENT_AMMO    = 0x080,
    WORLD_MAP_EQUIPMENT_ARMOR   = 0x100
};

struct WorldMapEquipmentInfo {
    uint32_t weight;          /* hundredths of an ounce, per object/unit */
    uint16_t flags;           /* WorldMapEquipmentFlags */
    uint8_t body_position;    /* original inventory position; 0 = 2 hands */
    uint8_t weapon_type;      /* 1 sword, 2 club, 3 axe */
    uint8_t attack;
    uint8_t defense;
    uint8_t armor;
    uint8_t range;
    uint8_t ammo_type;        /* shared AmmoType/BowAmmoType value */
};

struct WorldMapItem {
    uint16_t id;               /* also the Tibia 7.70 client sprite id */
    uint8_t subtype;           /* amount or liquid type */
    uint8_t flags;
};

struct WorldMapTile {
    uint8_t count;
    WorldMapItem items[WORLD_MAP_TILE_ITEMS];
};

#define WORLD_MAP_ITEM_TYPE_CAP 6000u
extern int g_world_map_enabled;
extern int g_world_map_catalog_ready;
extern uint32_t g_world_map_mutation_epoch;
extern const uint32_t* g_world_map_type_flags;
extern const uint16_t* g_world_map_type_speeds;
extern const uint32_t* g_world_map_type_weights;

/* Load metadata and enable sectors under root/origmap. The start position is
 * used to verify the matching sector exists. Returns 1 on success. */
int world_map_init(const char* root, int start_x, int start_y, int start_z);
static inline int world_map_enabled(void) { return g_world_map_enabled; }
static inline int world_map_catalog_ready(void) { return g_world_map_catalog_ready; }
const char* world_map_root_path(void);

/* Returns 1 and fills tile when a non-empty map tile exists. */
int world_map_get_tile(int x, int y, int z, WorldMapTile* tile);

/* Fast single-sector handle for bulk 32x32 tile reads (valid until next sector load). */
const void* world_map_acquire_sector(int sector_x, int sector_y, int z);
int world_map_sector_tile(const void* sec_handle, int rx, int ry, WorldMapTile* tile);

/* A tile is walkable when it exists and has no object flagged Unpass. */
int world_map_is_walkable(int x, int y, int z);

/* Waypoints value of a tile's ground object, or fallback when unavailable. */
uint16_t world_map_walk_speed(int x, int y, int z, uint16_t fallback);
static inline uint16_t world_map_item_walk_speed(uint16_t item_id, uint16_t fallback)
{
    if (!g_world_map_type_speeds || item_id >= WORLD_MAP_ITEM_TYPE_CAP) {
        return fallback;
    }
    uint16_t speed = g_world_map_type_speeds[item_id];
    return speed ? speed : fallback;
}

/* Object-type action metadata from dat/objects.srv. A zero target/time means
 * that the corresponding attribute is absent. Flags are the public
 * WorldMapItemFlags for a client TypeID. */
static inline uint8_t world_map_item_type_flags(uint16_t item_id)
{
    return (g_world_map_type_flags && item_id < WORLD_MAP_ITEM_TYPE_CAP)
        ? (uint8_t)(g_world_map_type_flags[item_id] & 0xFFu) : 0u;
}
static inline int world_map_item_is_light(uint16_t item_id)
{
    return (g_world_map_type_flags && item_id < WORLD_MAP_ITEM_TYPE_CAP &&
            (g_world_map_type_flags[item_id] & 0x00200u) != 0u) ? 1 : 0;
}
/* Source-backed portable/static light values. A dark ChangeUse stage has
 * brightness zero even though it still carries the Light catalogue flag. */
uint8_t world_map_item_brightness(uint16_t item_id);
uint8_t world_map_item_light_color(uint16_t item_id);
/* TEXT objects with FontSize >= 2 are read through LOOK within that many
 * tiles. FontSize 1 objects (books, writable paper and house doors) use the
 * text-window action instead. Zero means that no FontSize was declared. */
uint8_t world_map_item_read_range(uint16_t item_id);
/* Compact collision movement loaded from the original moveuse.dat. The
 * displacement is relative to the colliding map object's position, exactly
 * like MoveTopRel(Obj1,[dx,dy,dz]). */
int world_map_collision_displacement(uint16_t item_id,
                                     int8_t* dx, int8_t* dy, int8_t* dz);
/* Generic object metadata, keyed by the TypeID used in objects.srv and on
 * the 7.70 client wire. Names are copied from objects.srv and are always
 * NUL-terminated when outcap is positive. */
static inline int world_map_item_exists(uint16_t item_id)
{
    return (g_world_map_type_flags && item_id < WORLD_MAP_ITEM_TYPE_CAP &&
            (g_world_map_type_flags[item_id] & 0x80000000u) != 0u) ? 1 : 0;
}
static inline int world_map_item_is_stackable(uint16_t item_id)
{
    return (g_world_map_type_flags && item_id < WORLD_MAP_ITEM_TYPE_CAP &&
            (g_world_map_type_flags[item_id] & 0x80000100u) == 0x80000100u) ? 1 : 0;
}
static inline int world_map_item_is_container(uint16_t item_id)
{
    return (g_world_map_type_flags && item_id < WORLD_MAP_ITEM_TYPE_CAP &&
            (g_world_map_type_flags[item_id] & 0x80000400u) == 0x80000400u) ? 1 : 0;
}
static inline int world_map_item_is_corpse(uint16_t item_id)
{
    return (g_world_map_type_flags && item_id < WORLD_MAP_ITEM_TYPE_CAP &&
            (g_world_map_type_flags[item_id] & 0x80001000u) == 0x80001000u) ? 1 : 0;
}
int world_map_item_can_expire(uint16_t item_id);
uint8_t world_map_container_capacity(uint16_t item_id);
static inline int world_map_item_is_takeable(uint16_t item_id)
{
    return (g_world_map_type_flags && item_id < WORLD_MAP_ITEM_TYPE_CAP &&
            (g_world_map_type_flags[item_id] & 0x80004000u) == 0x80004000u) ? 1 : 0;
}
static inline uint32_t world_map_item_weight(uint16_t item_id)
{
    return (g_world_map_type_flags && item_id < WORLD_MAP_ITEM_TYPE_CAP &&
            (g_world_map_type_flags[item_id] & 0x80000000u) != 0u)
        ? g_world_map_type_weights[item_id] : 0u;
}
/* Returns 1 for a known TypeID and fills every field, including zero values. */
int world_map_item_equipment_info(uint16_t item_id,
                                  WorldMapEquipmentInfo* info);
int world_map_item_name(uint16_t item_id, char* out, int outcap);
/* Original monster loot uses a bag for equipment and timed objects instead
 * of first trying an empty body slot. */
int world_map_item_prefers_loot_bag(uint16_t item_id);
uint16_t world_map_change_target(uint16_t item_id);
uint16_t world_map_keydoor_target(uint16_t item_id);
uint16_t world_map_rotate_target(uint16_t item_id);
int world_map_item_is_rotatable(uint16_t item_id);
int world_map_item_is_writable(uint16_t item_id);
uint16_t world_map_expire_target(uint16_t item_id);
uint32_t world_map_total_expire_time(uint16_t item_id);
uint16_t world_map_item_disguise_target(uint16_t item_id);

/* Decode the exact per-instance String="..." attribute from one original-map
 * item. item_index is its index in WorldMapTile::items, not a composed client
 * stack position. Returns 1 when a String attribute exists, including an
 * empty one, and always NUL-terminates a valid output buffer. */
int world_map_item_text(int x, int y, int z, uint8_t item_index,
                        char* out, int outcap);

/* Produce an objects.srv-backed traditional look description. */
void world_map_look_text(uint16_t item_id, char* out, int outcap);

/* In-memory sector tile item manipulation for runtime pickups. */
int world_map_remove_item(int x, int y, int z, uint8_t item_index);
int world_map_set_subtype(int x, int y, int z, uint8_t item_index, uint8_t subtype);

/* Returns the liquid type produced by a LiquidSource item, or 0 if none. */
uint8_t world_map_source_liquid_type(uint16_t item_id);

/* Add an item to an in-memory sector tile stack (marks sector dirty). */
int world_map_add_item(int x, int y, int z, uint16_t item_id, uint8_t subtype, uint8_t flags);

/* Check if a cached sector is currently marked dirty. */
int world_map_sector_is_dirty(int sector_x, int sector_y, int sector_z);

/* Save per-sector delta (map/XXXX-YYYY-ZZ.delta). Returns 1 on success. */
int world_map_save_sector_delta(int sector_x, int sector_y, int sector_z);

/* Save all active sectors marked dirty in cache. Returns count of saved sectors. */
int world_map_save_all_dirty(void);

/* Redirect mutable sector .delta reads/writes to <state_root>/map (with read
 * fallback to <map_root>/map) so tests and snapshots never pollute origmap/map. */
int world_map_set_delta_root(const char* state_root);
void world_map_invalidate_sector_cache(void);
static inline uint32_t world_map_mutation_epoch(void) { return g_world_map_mutation_epoch; }

/* Check if world.pak archive is active. */
int world_map_pak_enabled(void);

/* O(log N) lookup of coordinate-based teleporters from dat/moveuse.dat. */
int world_map_find_portal(int x, int y, int z,
                          uint16_t* dst_x, uint16_t* dst_y, uint8_t* dst_z,
                          uint8_t* set_start);

/* On-demand .sec tile parser for ChestQuestNumber and reward Content={...}. */
int world_map_get_quest_chest(int x, int y, int z,
                              uint16_t* out_quest_id,
                              uint16_t out_items[4],
                              uint8_t out_counts[4],
                              uint16_t out_actions[4],
                              int* out_item_count);

/* On-demand .sec tile parser for KeyholeNumber, DoorLevel, and DoorQuestNumber. */
int world_map_get_door_info(int x, int y, int z,
                            uint16_t* out_key_hole,
                            uint16_t* out_level,
                            uint16_t* out_quest);

enum MoveUseTrigger {
    MOVEUSE_TRIGGER_USE        = 1,
    MOVEUSE_TRIGGER_COLLISION  = 2,
    MOVEUSE_TRIGGER_SEPARATION = 3,
    MOVEUSE_TRIGGER_MULTIUSE   = 4
};

/* O(log N) lookup of coordinate-bound Use, Collision, Separation, and MultiUse
 * rules from dat/moveuse.dat. Returns the number of matching rule lines read
 * into rule_lines (up to max_rules). */
int world_map_get_coord_rules(uint8_t trigger, int x, int y, int z,
                              uint16_t item_id,
                              char rule_lines[][512], int max_rules);
int world_map_has_coord_rule_at(uint8_t trigger, int x, int y, int z);
void world_map_fill_sector_step_rules(int sector_x, int sector_y, int z,
                                      uint32_t sep_rows[32], uint32_t col_rows[32]);

int world_map_portal_count(void);
int world_map_coord_rule_count(void);

/* Fast single-pass search of dat/objects.srv for items whose Name contains
 * query (case-insensitive). Returns number of matches up to max_results. */
int world_map_search_items(const char* query, uint16_t* out_ids,
                           char out_names[][32], int max_results);

#endif /* TIBIAESP_WORLD_MAP_H */


