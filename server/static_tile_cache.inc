/*
 * static_tile_cache.inc - cached walk/hazard flags of static map tiles.
 *
 * Included into game_session.cpp in every build: the player and monster
 * walking code reads these flags, not only the AI in rookgaard_ai.inc.
 * Moved out of rookgaard_ai.inc so ENABLE_AI 0 builds keep it.
 */

#if defined(ESP_PLATFORM)
#define ROOK_TILE_CACHE_BITS 10
#else
#define ROOK_TILE_CACHE_BITS 18
#endif
#define ROOK_TILE_CACHE_SIZE (1u << ROOK_TILE_CACHE_BITS)
#define ROOK_TILE_CACHE_MASK (ROOK_TILE_CACHE_SIZE - 1u)

#define RTC_VALID           0x01u
#define RTC_SAFE_WALK0      0x02u
#define RTC_SAFE_WALK1      0x04u
#define RTC_OPENABLE_DOOR   0x08u
#define RTC_CHOKE_CHECKED   0x10u
#define RTC_CHOKE_YES       0x20u
#define RTC_PZ              0x80u

#define RXF_VCELLAR_CHECKED 0x01u
#define RXF_VCELLAR_YES     0x02u
#define RXF_CREATURE_WALK   0x04u
#define RXF_STATIC_HAZARD   0x08u
#define RXF_PLAIN_STEP      0x10u
#define RXF_TILE_WALK       0x20u
#define RXF_GATE_CAND       0x40u

#define RVF_UP_CHECKED      0x01u
#define RVF_UP_OK           0x02u
#define RVF_UP_USE          0x04u
#define RVF_DN_CHECKED       0x08u
#define RVF_DN_OK            0x10u
#define RVF_DN_USE           0x20u
#define RVF_EASY_UP8_CHECKED 0x40u
#define RVF_EASY_UP8_YES     0x80u

struct RookStaticTileCacheEntry {
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint8_t  flags;
    uint8_t  vflags;
    uint8_t  xflags;
};

static RookStaticTileCacheEntry s_rook_tile_cache[ROOK_TILE_CACHE_SIZE];
static uint16_t s_rook_tile_speed[ROOK_TILE_CACHE_SIZE];
static uint32_t s_rook_tile_cache_epoch = 0u;

static inline uint32_t rook_tile_cache_hash(int x, int y, int z)
{
    uint32_t h = (uint32_t)x * 73856093u ^
                 (uint32_t)y * 19349663u ^
                 ((uint32_t)z * 83492791u);
    return (h ^ (h >> ROOK_TILE_CACHE_BITS)) & ROOK_TILE_CACHE_MASK;
}

static uint8_t rook_eval_static_tile_body(const GameWorld* world,
                                          int x, int y, int z,
                                          const WorldMapTile* tile,
                                          int check_pz,
                                          int check_rook_bridge,
                                          uint8_t* out_vflags,
                                          uint8_t* out_xflags,
                                          uint16_t* out_speed)
{
    if (tile->count == 0) {
        if (out_xflags) *out_xflags = RXF_TILE_WALK;
        return RTC_VALID;
    }
    if (out_speed) {
        *out_speed = world_map_item_walk_speed(tile->items[0].id, GROUND_SPEED);
    }
    int before_count = 0;
    int blocks = 0;
    int trap_hazard = 0;
    int collision_block = 0;
    int has_disp = 0;
    int has_up_cand = 0;
    int has_dn_cand = 0;
    int candidate_door = 0;
    int non_door_block = 0;
    int has_gate_cand = 0;
    uint16_t door_ids[WORLD_MAP_TILE_ITEMS];
    int door_cnt = 0;

    for (int i = 0; i < tile->count; ++i) {
        uint8_t flags = tile->items[i].flags;
        uint16_t tid = tile->items[i].id;
        if (tid == 1948u || tid == 1968u ||
            (z >= 8 && ((flags & WORLD_MAP_ITEM_ROPE_SPOT) != 0 || tid == 386u))) {
            has_up_cand = 1;
        } else if (tid == 435u) {
            has_dn_cand = 1;
        }
        if (!has_disp) {
            int8_t cdx = 0, cdy = 0, cdz = 0;
            if (world_map_collision_displacement(tid, &cdx, &cdy, &cdz)) {
                has_disp = 1;
                collision_block = 1;
                if (cdz < 0) has_up_cand = 1;
                else if (cdz > 0) has_dn_cand = 1;
            }
        }
        if (flags & WORLD_MAP_ITEM_BEFORE_CREATURE) {
            ++before_count;
        }
        if (flags & WORLD_MAP_ITEM_BLOCKS) {
            blocks = 1;
            if ((flags & WORLD_MAP_ITEM_CHANGE_USE) || is_level_door(tid)) {
                has_gate_cand = 1;
            }
            if (is_level_door(tid) || !(flags & WORLD_MAP_ITEM_CHANGE_USE)) {
                non_door_block = 1;
            } else {
                door_ids[door_cnt++] = tid;
                candidate_door = 1;
            }
            continue;
        }
        if (tid == 3482 ||
            (tid >= 2118 && tid <= 2135)) {
            trap_hazard = 1;
        }
        if (!collision_block &&
            (tid == 1949 || tid == 1387 || tid == 452 || tid == 430)) {
            collision_block = 1;
        }
    }
    if (out_vflags) {
        *out_vflags = (uint8_t)((has_up_cand ? 0u : RVF_UP_CHECKED) |
                                (has_dn_cand ? 0u : RVF_DN_CHECKED));
    }
    if (out_xflags) {
        int cwalk = (!blocks && before_count < WORLD_MAP_TILE_ITEMS);
        *out_xflags = (uint8_t)((cwalk ? RXF_CREATURE_WALK : 0u) |
                                (trap_hazard ? RXF_STATIC_HAZARD : 0u) |
                                ((cwalk && !trap_hazard && !collision_block)
                                     ? RXF_PLAIN_STEP : 0u) |
                                (!blocks ? RXF_TILE_WALK : 0u) |
                                (has_gate_cand ? RXF_GATE_CAND : 0u));
    }
    if (check_rook_bridge &&
        ((x == 32057 && (y == 32192 || y == 32193) && z == 7) ||
         (z == 6 && y == 32175 && (x == 32091 || x == 32092)))) {
        return RTC_VALID;
    }
    uint8_t out = RTC_VALID;
    if (!blocks && !trap_hazard && before_count < WORLD_MAP_TILE_ITEMS) {
        out |= RTC_SAFE_WALK1;
        if (!collision_block) {
            out |= RTC_SAFE_WALK0;
        }
    }
    if (check_pz && tile_is_protection_zone(world, x, y, (uint8_t)z)) {
        out |= RTC_PZ;
    }
    if (candidate_door && !non_door_block &&
        !house_find_by_door(x, y, (uint8_t)z, 0) &&
        house_find_by_tile(x, y, (uint8_t)z) == 0) {
        int door_ok = 1;
        for (int d = 0; d < door_cnt; ++d) {
            uint16_t target = world_map_change_target(door_ids[d]);
            if (!target ||
                (world_map_item_type_flags(target) & WORLD_MAP_ITEM_BLOCKS)) {
                door_ok = 0;
                break;
            }
        }
        if (door_ok) {
            out |= RTC_OPENABLE_DOOR;
        }
    }
    return out;
}

static uint8_t rook_eval_and_cache_static_tile(const GameWorld* world,
                                               int x, int y, int z,
                                               uint8_t* out_vflags,
                                               uint8_t* out_xflags,
                                               uint16_t* out_speed)
{
    if (out_vflags) *out_vflags = (uint8_t)(RVF_UP_CHECKED | RVF_DN_CHECKED);
    if (out_xflags) *out_xflags = 0u;
    if (out_speed) *out_speed = GROUND_SPEED;
    WorldMapTile tile;
    if (!world_map_get_tile(x, y, z, &tile)) {
        return RTC_VALID;
    }
    return rook_eval_static_tile_body(world, x, y, z, &tile, 1, 1,
                                      out_vflags, out_xflags, out_speed);
}

static inline RookStaticTileCacheEntry* rook_get_static_tile_entry(const GameWorld* world,
                                                                   int x, int y, int z)
{
    uint32_t cur_ep = world_map_mutation_epoch();
    if (s_rook_tile_cache_epoch != cur_ep) {
        memset(s_rook_tile_cache, 0, sizeof(s_rook_tile_cache));
        s_rook_tile_cache_epoch = cur_ep;
    }
    uint32_t h = rook_tile_cache_hash(x, y, z) & ~3u;
    RookStaticTileCacheEntry* base = &s_rook_tile_cache[h];
    for (int way = 0; way < 4; ++way) {
        RookStaticTileCacheEntry* e = &base[way];
        if ((e->flags & RTC_VALID) &&
            e->x == (uint16_t)x && e->y == (uint16_t)y && e->z == (uint8_t)z) {
            return e;
        }
    }
    RookStaticTileCacheEntry* dst = &base[(x ^ y ^ z) & 3];
    for (int way = 0; way < 4; ++way) {
        if (!(base[way].flags & RTC_VALID)) {
            dst = &base[way];
            break;
        }
    }
    uint8_t vf = 0u, xf = 0u;
    uint16_t wspd = GROUND_SPEED;
    uint8_t f = rook_eval_and_cache_static_tile(world, x, y, z, &vf, &xf, &wspd);
    dst->x = (uint16_t)x;
    dst->y = (uint16_t)y;
    dst->z = (uint8_t)z;
    dst->flags = f;
    dst->vflags = vf;
    dst->xflags = xf;
    s_rook_tile_speed[dst - s_rook_tile_cache] = wspd;
    return dst;
}
