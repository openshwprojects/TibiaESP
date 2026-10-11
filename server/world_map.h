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
    WORLD_MAP_ITEM_BEFORE_CREATURE = 4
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

/* Load metadata and enable sectors under root/origmap. The start position is
 * used to verify the matching sector exists. Returns 1 on success. */
int world_map_init(const char* root, int start_x, int start_y, int start_z);
int world_map_enabled(void);

/* Returns 1 and fills tile when a non-empty map tile exists. */
int world_map_get_tile(int x, int y, int z, WorldMapTile* tile);

/* A tile is walkable when it exists and has no object flagged Unpass. */
int world_map_is_walkable(int x, int y, int z);

/* Waypoints value of a tile's ground object, or fallback when unavailable. */
uint16_t world_map_walk_speed(int x, int y, int z, uint16_t fallback);

/* Produce an objects.srv-backed traditional look description. */
void world_map_look_text(uint16_t item_id, char* out, int outcap);

#endif /* TIBIAESP_WORLD_MAP_H */
