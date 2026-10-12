/*
 * game_session.cpp - see game_session.h
 *
 * Packet layouts follow what the 7.72 client expects (as implemented by
 * the Nostalrius / TFS 7.72 servers, which were written against this exact
 * client).
 */
#include "game_session.h"

#include "accounts.h"
#include "combat_model.h"
#include "config.h"
#include "fluids.h"
#include "frame.h"
#include "monster_catalog.h"
#include "netmsg.h"
#include "npc_catalog.h"
#include "rsa.h"
#include "spells.h"
#include "world_map.h"

#include <stdio.h>
#include <string.h>

/* client -> server */
#define CLIENT_GAME_LOGIN       0x0A
#define CLIENT_LOGOUT           0x14
#define CLIENT_PING             0x1E
#define CLIENT_AUTOWALK         0x64
#define CLIENT_WALK_NORTH       0x65
#define CLIENT_WALK_EAST        0x66
#define CLIENT_WALK_SOUTH       0x67
#define CLIENT_WALK_WEST        0x68
#define CLIENT_STOP_WALK        0x69
#define CLIENT_WALK_NORTHEAST   0x6A
#define CLIENT_WALK_SOUTHEAST   0x6B
#define CLIENT_WALK_SOUTHWEST   0x6C
#define CLIENT_WALK_NORTHWEST   0x6D
#define CLIENT_TURN_NORTH       0x6F
#define CLIENT_TURN_EAST        0x70
#define CLIENT_TURN_SOUTH       0x71
#define CLIENT_TURN_WEST        0x72
#define CLIENT_MOVE_THING       0x78
#define CLIENT_USE_ITEM         0x82
#define CLIENT_USE_ITEM_EX      0x83
#define CLIENT_CLOSE_CONTAINER  0x87
#define CLIENT_UP_CONTAINER     0x88
#define CLIENT_LOOK             0x8C
#define CLIENT_SAY              0x96
#define CLIENT_FIGHT_MODES      0xA0
#define CLIENT_ATTACK           0xA1
#define CLIENT_CANCEL_TARGET    0xBE
#define CLIENT_REFRESH_CONTAINER 0xCA

/* server -> client */
#define SERVER_INIT             0x0A
#define SERVER_LOGIN_ERROR      0x14
#define SERVER_PING             0x1E
#define SERVER_MAP              0x64
#define SERVER_MAP_ROW_NORTH    0x65
#define SERVER_MAP_COL_EAST     0x66
#define SERVER_MAP_ROW_SOUTH    0x67
#define SERVER_MAP_COL_WEST     0x68
#define SERVER_TILE_REFRESH     0x69
#define SERVER_TILE_ITEM_ADD    0x6A
#define SERVER_CREATURE_TURN    0x6B
#define SERVER_TILE_THING_REMOVE 0x6C
#define SERVER_CREATURE_MOVE    0x6D
#define SERVER_WORLD_LIGHT      0x82
#define SERVER_MAGIC_EFFECT     0x83
#define SERVER_ANIMATED_TEXT    0x84
#define SERVER_CREATURE_HEALTH  0x8C
#define SERVER_CREATURE_LIGHT   0x8D
#define SERVER_CREATURE_OUTFIT  0x8E
#define SERVER_CREATURE_SPEED   0x8F
#define SERVER_TEXT_WINDOW      0x96
#define SERVER_STATS            0xA0
#define SERVER_SKILLS           0xA1
#define SERVER_CANCEL_TARGET    0xA3
#define SERVER_CREATURE_SPEAK   0xAA
#define SERVER_TEXT_MESSAGE     0xB4
#define SERVER_CANCEL_WALK      0xB5

/* markers inside tile descriptions */
#define CREATURE_UNKNOWN        0x61
#define CREATURE_KNOWN          0x62
#define CREATURE_TURN_MARKER    0x63

#define MESSAGE_EVENT           0x13    /* white event message */
#define MESSAGE_EVENT_DEFAULT   0x14    /* white, game window + console */
#define MESSAGE_INFO_DESCR      0x16    /* green, "You see ..." */
#define MESSAGE_FAILURE         0x17    /* white failure message */

#define TALKTYPE_SAY            0x01
#define TALKTYPE_WHISPER        0x02
#define TALKTYPE_YELL           0x03
#define TALKTYPE_PRIVATE        0x04
#define TALKTYPE_CHANNEL_Y      0x05
#define TALKTYPE_RVR_ANSWER     0x07
#define TALKTYPE_CHANNEL_R1     0x0A
#define TALKTYPE_PRIVATE_RED    0x0B
#define TALKTYPE_CHANNEL_R2     0x0E
#define TALKTYPE_MONSTER_SAY    0x10

/* Internal 7.72 effect ids. The protocol sends each value plus one. */
#define EFFECT_PUFF             0x02
#define EFFECT_EXPLOSION_AREA   0x04
#define EFFECT_FIRE_AREA        0x06
#define EFFECT_YELLOW_RINGS     0x07
#define EFFECT_TELEPORT         0x0A
#define EFFECT_MAGIC_ENERGY     0x0C
#define EFFECT_COUNT            25

#define TEXTCOLOR_YELLOW        210
#define TEXTCOLOR_RED           180

/* Directions as numbered by the client. */
#define DIR_NORTH               0
#define DIR_EAST                1
#define DIR_SOUTH               2
#define DIR_WEST                3
#define DIR_SOUTHWEST           4
#define DIR_SOUTHEAST           5
#define DIR_NORTHWEST           6
#define DIR_NORTHEAST           7

#define VIEWPORT_WIDTH          18      /* tiles the client wants around the player */
#define VIEWPORT_HEIGHT         14
#define SERVER_BEAT_MS          50
#define LIGHT_LEVEL_DAY         250
#define LIGHT_COLOR_WHITE       215
#define SKILL_COUNT             7
#define FOOD_MAX_SECONDS        1200
#define FOOD_REGEN_SECONDS      6
#define SPELL_EXHAUSTION_MS     1000
#define PLAYER_IDLE_TIMEOUT_MS  30000
#define PLAYER_DEAD_TIMEOUT_MS  30000
#define COMBAT_INTERVAL_MS      2000
#define COMBAT_RANGE_RETRY_MS    200
#define MONSTER_STEP_MS         500
#define ITEM_DECAY_BATCH        8
#define PLAYER_DEATH_LOSS_PERCENT 10
#define CHASE_RADIUS            9
#define CHASE_DIAMETER          (CHASE_RADIUS * 2 + 1)
#define CHASE_NODE_COUNT        (CHASE_DIAMETER * CHASE_DIAMETER)

static uint8_t g_out[MAX_GAME_PACKET_OUT];
static uint32_t g_statement_id;
static uint32_t g_text_window_id;
static uint16_t g_chase_queue[CHASE_NODE_COUNT];
static uint8_t g_chase_visited[CHASE_NODE_COUNT];
static uint8_t g_chase_first_dir[CHASE_NODE_COUNT];

static void sync_container_windows(GameSession* s, int refresh);
static uint32_t world_random(GameWorld* world);
static void apply_player_damage(GameSession* victim, uint32_t damage,
                                uint32_t now);

/* ---- outgoing packets --------------------------------------------------- */

static void out_begin(NetMsgWriter* w)
{
    nmw_init(w, g_out + FRAME_HEADER_BYTES,
             MAX_GAME_PACKET_OUT - FRAME_HEADER_BYTES - FRAME_PADDING_BYTES);
}

static int out_send(GameSession* s, NetMsgWriter* w)
{
    if (w->error) {
        printf("[%s] outgoing packet too large, closing\n", s->peer_ip);
        game_session_close(s);
        return 0;
    }
    int n = frame_seal(g_out, w->len, s->key);
    if (!net_send_all(s->sock, g_out, n, CLIENT_SEND_TIMEOUT_MS)) {
        printf("[%s] send failed, closing\n", s->peer_ip);
        game_session_close(s);
        return 0;
    }
    return 1;
}

static void add_position(NetMsgWriter* w, int x, int y, int z)
{
    nmw_u16(w, (uint16_t)x);
    nmw_u16(w, (uint16_t)y);
    nmw_u8(w, (uint8_t)z);
}

/* ---- the world ----------------------------------------------------------- */

static int get_tile(const GameWorld* world, int x, int y, int z,
                    WorldMapTile* tile)
{
    if (world_map_enabled()) {
        if (!world_map_get_tile(x, y, z, tile)) {
            return 0;
        }
        if (world) {
            for (int i = 0; i < WORLD_ITEM_CHANGE_CAPACITY; ++i) {
                const WorldItemChange* change = &world->item_changes[i];
                if (!change->active || change->x != x || change->y != y ||
                    change->z != z || change->item_index >= tile->count) {
                    continue;
                }
                WorldMapItem* item = &tile->items[change->item_index];
                if (item->id == change->original_id) {
                    item->id = change->current_id;
                    item->flags = world_map_item_type_flags(item->id);
                }
            }
        }
        return 1;
    }
    tile->count = 0;
    if (z != GROUND_FLOOR) {
        return 0;
    }
    tile->count = 1;
    tile->items[0].id = GROUND_ITEM_ID;
    tile->items[0].subtype = 0;
    tile->items[0].flags = WORLD_MAP_ITEM_BEFORE_CREATURE;
    return 1;
}

static int tile_is_walkable(const GameWorld* world, int x, int y, int z)
{
    WorldMapTile tile;
    if (!get_tile(world, x, y, z, &tile)) {
        return 0;
    }
    for (int i = 0; i < tile.count; ++i) {
        if (tile.items[i].flags & WORLD_MAP_ITEM_BLOCKS) {
            return 0;
        }
    }
    return 1;
}

static uint8_t health_percent(const GameSession* subject)
{
    unsigned maximum = subject->max_health ? subject->max_health : 1u;
    unsigned percent = ((unsigned)subject->health * 100u + maximum - 1u) /
                       maximum;
    return (uint8_t)(percent < 100u ? percent : 100u);
}

static uint8_t monster_health_percent(const Monster* monster)
{
    const MonsterDefinition* type = monster->definition
        ? monster->definition : monster_catalog_fallback();
    uint32_t maximum = type->max_hit_points > 0
        ? (uint32_t)type->max_hit_points : 1u;
    uint32_t percent = (monster->health * 100u + maximum - 1u) / maximum;
    return (uint8_t)(percent < 100u ? percent : 100u);
}

static void add_creature(NetMsgWriter* w, GameSession* viewer,
                         const GameSession* subject)
{
    uint8_t mask = (uint8_t)(1u << subject->player_index);
    if (viewer->known_players & mask) {
        nmw_u16(w, CREATURE_KNOWN);
        nmw_u32(w, subject->creature_id);
    } else {
        nmw_u16(w, CREATURE_UNKNOWN);
        nmw_u32(w, 0);                      /* no creature to forget */
        nmw_u32(w, subject->creature_id);
        nmw_string(w, subject->name);
        viewer->known_players = (uint8_t)(viewer->known_players | mask);
    }
    nmw_u8(w, health_percent(subject));
    nmw_u8(w, subject->dir);
    nmw_u16(w, PLAYER_LOOKTYPE);
    nmw_u8(w, subject->look_head);
    nmw_u8(w, subject->look_body);
    nmw_u8(w, subject->look_legs);
    nmw_u8(w, subject->look_feet);
    nmw_u8(w, subject->light_level);
    nmw_u8(w, subject->light_color);
    nmw_u16(w, subject->speed ? subject->speed : PLAYER_SPEED);
    nmw_u8(w, 0);                           /* skull */
    nmw_u8(w, 0);                           /* party shield */
}

static void add_monster(NetMsgWriter* w, GameSession* viewer,
                        const Monster* monster, uint8_t monster_slot)
{
    const MonsterDefinition* type = monster->definition
        ? monster->definition : monster_catalog_fallback();
    if (viewer->known_monsters[monster_slot] == monster->id) {
        nmw_u16(w, CREATURE_KNOWN);
        nmw_u32(w, monster->id);
    } else {
        nmw_u16(w, CREATURE_UNKNOWN);
        nmw_u32(w, viewer->known_monsters[monster_slot]);
        nmw_u32(w, monster->id);
        nmw_string(w, type->name);
        viewer->known_monsters[monster_slot] = monster->id;
    }
    nmw_u8(w, monster_health_percent(monster));
    nmw_u8(w, monster->dir);
    nmw_u16(w, type->outfit.look_type);
    if (type->outfit.look_type != 0) {
        nmw_u8(w, type->outfit.colors[0]);
        nmw_u8(w, type->outfit.colors[1]);
        nmw_u8(w, type->outfit.colors[2]);
        nmw_u8(w, type->outfit.colors[3]);
    } else {
        nmw_u16(w, type->outfit.look_item);
    }
    nmw_u8(w, 0);                           /* light level */
    nmw_u8(w, 0);                           /* light color */
    uint32_t speed = type->speed > 0 ? (uint32_t)type->speed : 1u;
    nmw_u16(w, (uint16_t)(speed > 0xFFFFu ? 0xFFFFu : speed));
    nmw_u8(w, 0);                           /* skull */
    nmw_u8(w, 0);                           /* party shield */
}

static void add_npc(NetMsgWriter* w, GameSession* viewer,
                    const Npc* npc, uint8_t npc_slot)
{
    const NpcDefinition* type = npc->definition;
    uint32_t mask = 1u << npc_slot;
    if (viewer->known_npcs & mask) {
        nmw_u16(w, CREATURE_KNOWN);
        nmw_u32(w, npc->id);
    } else {
        nmw_u16(w, CREATURE_UNKNOWN);
        nmw_u32(w, 0);                      /* stable NPC slot forgets nobody */
        nmw_u32(w, npc->id);
        nmw_string(w, type->name);
        viewer->known_npcs |= mask;
    }
    nmw_u8(w, 100);                         /* NPCs are not combat targets */
    nmw_u8(w, npc->dir);
    nmw_u16(w, type->outfit.look_type);
    if (type->outfit.look_type != 0) {
        nmw_u8(w, type->outfit.colors[0]);
        nmw_u8(w, type->outfit.colors[1]);
        nmw_u8(w, type->outfit.colors[2]);
        nmw_u8(w, type->outfit.colors[3]);
    } else {
        nmw_u16(w, type->outfit.look_item);
    }
    nmw_u8(w, 0);                           /* light level */
    nmw_u8(w, 0);                           /* light color */
    nmw_u16(w, type->speed ? type->speed : 1);
    nmw_u8(w, 0);                           /* skull */
    nmw_u8(w, 0);                           /* party shield */
}

static void add_world_item(NetMsgWriter* w, const WorldMapItem* item)
{
    nmw_u16(w, item->id);
    if (item->flags & WORLD_MAP_ITEM_SUBTYPE) {
        nmw_u8(w, (item->flags & WORLD_MAP_ITEM_FLUID)
                    ? fluid_wire_color(item->subtype) : item->subtype);
    }
}

static int floor_item_at(const FloorItem* item, int x, int y, int z)
{
    return item->x == x && item->y == y && item->z == z;
}

enum TileThingKind {
    TILE_THING_WORLD,
    TILE_THING_PLAYER,
    TILE_THING_NPC,
    TILE_THING_MONSTER,
    TILE_THING_FLOOR
};

struct TileThing {
    uint8_t kind;
    uint8_t index;
};

static int compose_tile(const GameWorld* world, int x, int y, int z,
                        const WorldMapTile* tile, TileThing things[WORLD_MAP_TILE_ITEMS])
{
    int count = 0;
    for (int i = 0; i < tile->count && count < WORLD_MAP_TILE_ITEMS; ++i) {
        if (tile->items[i].id != 0 &&
            (tile->items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE)) {
            things[count].kind = TILE_THING_WORLD;
            things[count++].index = (uint8_t)i;
        }
    }
    for (int i = 0; i < world->session_count && count < WORLD_MAP_TILE_ITEMS; ++i) {
        const GameSession* player = &world->sessions[i];
        if (player->logged_in && player->x == x && player->y == y && player->z == z) {
            things[count].kind = TILE_THING_PLAYER;
            things[count++].index = (uint8_t)i;
        }
    }
    for (int i = 0; i < world->npc_count && count < WORLD_MAP_TILE_ITEMS; ++i) {
        const Npc* npc = &world->npcs[i];
        if (npc->active && npc->x == x && npc->y == y && npc->z == z) {
            things[count].kind = TILE_THING_NPC;
            things[count++].index = (uint8_t)i;
        }
    }
    for (int i = 0; i < MAX_MONSTERS && count < WORLD_MAP_TILE_ITEMS; ++i) {
        const Monster* monster = &world->monsters[i];
        if (monster->active && monster->x == x && monster->y == y &&
            monster->z == z) {
            things[count].kind = TILE_THING_MONSTER;
            things[count++].index = (uint8_t)i;
        }
    }
    for (int i = world->floor_count - 1;
         i >= 0 && count < WORLD_MAP_TILE_ITEMS; --i) {
        if (floor_item_at(&world->floor_items[i], x, y, z)) {
            things[count].kind = TILE_THING_FLOOR;
            things[count++].index = (uint8_t)i;
        }
    }
    for (int i = 0; i < tile->count && count < WORLD_MAP_TILE_ITEMS; ++i) {
        if (tile->items[i].id != 0 &&
            !(tile->items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE)) {
            things[count].kind = TILE_THING_WORLD;
            things[count++].index = (uint8_t)i;
        }
    }
    return count;
}

static void add_tile(NetMsgWriter* w, GameSession* viewer, int x, int y, int z,
                     const WorldMapTile* tile)
{
    TileThing things[WORLD_MAP_TILE_ITEMS];
    int count = compose_tile(viewer->world, x, y, z, tile, things);
    for (int i = 0; i < count; ++i) {
        const TileThing* thing = &things[i];
        if (thing->kind == TILE_THING_WORLD) {
            add_world_item(w, &tile->items[thing->index]);
        } else if (thing->kind == TILE_THING_PLAYER) {
            add_creature(w, viewer, &viewer->world->sessions[thing->index]);
        } else if (thing->kind == TILE_THING_NPC) {
            add_npc(w, viewer, &viewer->world->npcs[thing->index],
                    thing->index);
        } else if (thing->kind == TILE_THING_MONSTER) {
            add_monster(w, viewer, &viewer->world->monsters[thing->index],
                        thing->index);
        } else {
            inventory_write_item(w, &viewer->world->floor_items[thing->index].item);
        }
    }
}

static void add_tile_refresh(NetMsgWriter* w, GameSession* s,
                             int x, int y, int z)
{
    WorldMapTile tile;
    if (!get_tile(s->world, x, y, z, &tile)) {
        return;
    }
    nmw_u8(w, SERVER_TILE_REFRESH);
    add_position(w, x, y, z);
    add_tile(w, s, x, y, z, &tile);
    nmw_u8(w, 0);
    nmw_u8(w, 0xFF);
}

static int position_visible(const GameSession* viewer, int x, int y, int z)
{
    return viewer->logged_in && z == viewer->z &&
           x >= viewer->x - 8 && x <= viewer->x + 9 &&
           y >= viewer->y - 6 && y <= viewer->y + 7;
}

static void broadcast_tile_refresh(GameWorld* world, int x, int y, int z,
                                   const GameSession* exclude)
{
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !position_visible(viewer, x, y, z) ||
            viewer == exclude) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        add_tile_refresh(&w, viewer, x, y, z);
        out_send(viewer, &w);
    }
}

static int tile_stack_position(const GameWorld* world, int x, int y, int z,
                               uint8_t kind, uint8_t index)
{
    WorldMapTile tile;
    if (!get_tile(world, x, y, z, &tile)) {
        return -1;
    }
    TileThing things[WORLD_MAP_TILE_ITEMS];
    int count = compose_tile(world, x, y, z, &tile, things);
    for (int i = 0; i < count; ++i) {
        if (things[i].kind == kind && things[i].index == index) {
            return i;
        }
    }
    return -1;
}

static int player_stack_position(const GameSession* player,
                                 int x, int y, int z)
{
    return tile_stack_position(player->world, x, y, z,
                               TILE_THING_PLAYER, player->slot);
}

/* Tiles are sent column by column. A tile ends with "u8 skip, 0xFF" where
 * skip is the number of empty tiles that follow it; 0xFF 0xFF skips 255.
 * (Same lazy encoding as TFS, so the first tile has no leading marker.) */
static void add_floor(NetMsgWriter* w, GameSession* s, int x, int y, int z,
                      int width, int height, int offset, int* skip)
{
    for (int nx = 0; nx < width; ++nx) {
        for (int ny = 0; ny < height; ++ny) {
            int tx = x + nx + offset;
            int ty = y + ny + offset;
            WorldMapTile tile;
            if (get_tile(s->world, tx, ty, z, &tile)) {
                if (*skip >= 0) {
                    nmw_u8(w, (uint8_t)*skip);
                    nmw_u8(w, 0xFF);
                }
                *skip = 0;
                add_tile(w, s, tx, ty, z, &tile);
            } else if (*skip == 0xFE) {
                nmw_u8(w, 0xFF);
                nmw_u8(w, 0xFF);
                *skip = -1;
            } else {
                ++*skip;
            }
        }
    }
}

/* Map description of a width x height area whose top-left tile is x, y on
 * the floor z, including the floors the client can see above/below it. */
static void add_map(NetMsgWriter* w, GameSession* s, int x, int y, int z, int width, int height)
{
    int skip = -1;
    int startz, endz, zstep;

    if (z > 7) {                            /* underground: 2 floors each way */
        startz = z - 2;
        endz = (z + 2 < 15) ? z + 2 : 15;
        zstep = 1;
    } else {                                /* surface: everything up to the sky */
        startz = 7;
        endz = 0;
        zstep = -1;
    }

    for (int nz = startz; nz != endz + zstep; nz += zstep) {
        add_floor(w, s, x, y, nz, width, height, z - nz, &skip);
    }
    if (skip >= 0) {
        nmw_u8(w, (uint8_t)skip);
        nmw_u8(w, 0xFF);
    }
}

/* ---- packets we send ------------------------------------------------------ */

static void send_login_error(GameSession* s, const char* text)
{
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_LOGIN_ERROR);
    nmw_string(&w, text);
    out_send(s, &w);
}

static void send_text(GameSession* s, uint8_t type, const char* text)
{
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_TEXT_MESSAGE);
    nmw_u8(&w, type);
    nmw_string(&w, text);
    out_send(s, &w);
}

static void send_cancel_walk(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_CANCEL_WALK);
    nmw_u8(&w, s->dir);
    out_send(s, &w);
}

static uint32_t player_capacity_hundredths(const GameSession* s)
{
    uint32_t capacity = s->world->player_capacity_base;
    uint32_t add_level = s->world->player_capacity_per_level;
    if (s->level > 1u) {
        uint32_t levels = (uint32_t)s->level - 1u;
        if (add_level != 0u &&
            levels > (0xFFFFFFFFu - capacity) / add_level) {
            capacity = 0xFFFFFFFFu;
        } else {
            capacity += levels * add_level;
        }
    }
    return capacity > 0xFFFFFFFFu / 100u
        ? 0xFFFFFFFFu : capacity * 100u;
}

static uint16_t player_remaining_capacity(const GameSession* s)
{
    uint32_t maximum = player_capacity_hundredths(s);
    uint32_t carried = inventory_total_weight(&s->inventory);
    uint32_t remaining = carried < maximum ? maximum - carried : 0u;
    remaining /= 100u;
    return (uint16_t)(remaining > 0xFFFFu ? 0xFFFFu : remaining);
}

static void add_stats(NetMsgWriter* w, const GameSession* s)
{
    nmw_u8(w, SERVER_STATS);
    nmw_u16(w, s->health);
    nmw_u16(w, s->max_health);
    nmw_u16(w, player_remaining_capacity(s));
    nmw_u32(w, s->experience);
    nmw_u16(w, s->level);
    nmw_u8(w, s->level_percent);
    nmw_u16(w, s->mana);
    nmw_u16(w, s->max_mana);
    nmw_u8(w, 0);                           /* magic level */
    nmw_u8(w, 0);                           /* magic level percent */
    nmw_u8(w, PLAYER_SOUL);
}

static void add_skills(NetMsgWriter* w, const GameSession* s)
{
    nmw_u8(w, SERVER_SKILLS);
    for (int i = 0; i < SKILL_COUNT; ++i) {
        nmw_u8(w, s->skills[i]);
        nmw_u8(w, s->skill_percents[i]);
    }
}

static void send_skills(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);
    add_skills(&w, s);
    out_send(s, &w);
}

static void send_stats(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);
    add_stats(&w, s);
    out_send(s, &w);
}

static void broadcast_health(GameSession* subject)
{
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < subject->world->session_count; ++i) {
            GameSession* viewer = &subject->world->sessions[i];
            if ((viewer == subject) != (pass == 1) || !viewer->active ||
                !position_visible(viewer, subject->x, subject->y, subject->z)) {
                continue;
            }
            NetMsgWriter w;
            out_begin(&w);
            nmw_u8(&w, SERVER_CREATURE_HEALTH);
            nmw_u32(&w, subject->creature_id);
            nmw_u8(&w, health_percent(subject));
            out_send(viewer, &w);
        }
    }
}

static void broadcast_light(GameSession* subject)
{
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < subject->world->session_count; ++i) {
            GameSession* viewer = &subject->world->sessions[i];
            if ((viewer == subject) != (pass == 1) || !viewer->active ||
                !position_visible(viewer, subject->x, subject->y, subject->z)) {
                continue;
            }
            NetMsgWriter w;
            out_begin(&w);
            nmw_u8(&w, SERVER_CREATURE_LIGHT);
            nmw_u32(&w, subject->creature_id);
            nmw_u8(&w, subject->light_level);
            nmw_u8(&w, subject->light_color);
            out_send(viewer, &w);
        }
    }
}

static void broadcast_speed(GameSession* subject)
{
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < subject->world->session_count; ++i) {
            GameSession* viewer = &subject->world->sessions[i];
            if ((viewer == subject) != (pass == 1) || !viewer->active ||
                !position_visible(viewer, subject->x, subject->y, subject->z)) {
                continue;
            }
            NetMsgWriter w;
            out_begin(&w);
            nmw_u8(&w, SERVER_CREATURE_SPEED);
            nmw_u32(&w, subject->creature_id);
            nmw_u16(&w, subject->speed ? subject->speed : PLAYER_SPEED);
            out_send(viewer, &w);
        }
    }
}

static void refresh_player_light(GameSession* subject)
{
    uint8_t item_color = 0;
    uint8_t item_level = inventory_equipped_light(&subject->inventory,
                                                   &item_color);
    uint8_t level = subject->spell_light_level;
    uint8_t color = subject->spell_light_color;
    /* Classic player light gives equipped items precedence on an equal
     * brightness level (notably magic light wand vs. utevo gran lux). */
    if (item_level >= level) {
        level = item_level;
        color = item_color;
    }
    if (level == subject->light_level && color == subject->light_color) {
        return;
    }
    subject->light_level = level;
    subject->light_color = level ? color : 0;
    if (subject->active && subject->logged_in) {
        broadcast_light(subject);
    }
}

/* Everything the client needs to enter the world, in one frame. */
static int send_initial_state(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);

    nmw_u8(&w, SERVER_INIT);
    nmw_u32(&w, s->creature_id);
    nmw_u16(&w, SERVER_BEAT_MS);            /* client-side draw speed */
    nmw_u8(&w, 0);                          /* can report bugs: no */

    nmw_u8(&w, SERVER_MAP);
    add_position(&w, s->x, s->y, s->z);
    add_map(&w, s, s->x - 8, s->y - 6, s->z, VIEWPORT_WIDTH, VIEWPORT_HEIGHT);

    inventory_write_initial(&s->inventory, &w);

    add_stats(&w, s);

    add_skills(&w, s);

    nmw_u8(&w, SERVER_WORLD_LIGHT);
    nmw_u8(&w, LIGHT_LEVEL_DAY);
    nmw_u8(&w, LIGHT_COLOR_WHITE);

    nmw_u8(&w, SERVER_CREATURE_LIGHT);
    nmw_u32(&w, s->creature_id);
    nmw_u8(&w, s->light_level);
    nmw_u8(&w, s->light_color);

    nmw_u8(&w, SERVER_TEXT_MESSAGE);
    nmw_u8(&w, MESSAGE_EVENT_DEFAULT);
    nmw_string(&w, WELCOME_TEXT);

    return out_send(s, &w);
}

/* ---- login ---------------------------------------------------------------- */

static int tile_has_creature(const GameWorld* world, int x, int y, int z)
{
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* player = &world->sessions[i];
        if (player->logged_in && player->x == x && player->y == y && player->z == z) {
            return 1;
        }
    }
    for (int i = 0; i < world->npc_count; ++i) {
        const Npc* npc = &world->npcs[i];
        if (npc->active && npc->x == x && npc->y == y && npc->z == z) {
            return 1;
        }
    }
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        const Monster* monster = &world->monsters[i];
        if (monster->active && monster->x == x && monster->y == y &&
            monster->z == z) {
            return 1;
        }
    }
    return 0;
}

static int tile_can_show_creature(const GameWorld* world, int x, int y, int z)
{
    WorldMapTile tile;
    if (!get_tile(world, x, y, z, &tile)) {
        return 0;
    }
    int before_count = 0;
    for (int i = 0; i < tile.count; ++i) {
        if (tile.items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE) {
            ++before_count;
        }
    }
    return before_count < WORLD_MAP_TILE_ITEMS;
}

static int choose_spawn(GameSession* s)
{
    static const int8_t offsets[][2] = {
        {0, 0}, {1, 0}, {0, 1}, {-1, 0}, {0, -1},
        {1, 1}, {-1, 1}, {-1, -1}, {1, -1},
        {2, 0}, {0, 2}, {-2, 0}, {0, -2}
    };
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        int x = START_X + offsets[i][0];
        int y = START_Y + offsets[i][1];
        if (tile_is_walkable(s->world, x, y, GROUND_FLOOR) &&
            tile_can_show_creature(s->world, x, y, GROUND_FLOOR) &&
            !tile_has_creature(s->world, x, y, GROUND_FLOOR)) {
            s->x = (uint16_t)x;
            s->y = (uint16_t)y;
            s->z = GROUND_FLOOR;
            return 1;
        }
    }
    return 0;
}

static void make_empty_inventory_state(InventoryState* state,
                                       InventoryStore* store)
{
    memset(state, 0, sizeof(*state));
    state->store = store;
    for (int slot = 0; slot <= INVENTORY_LAST_SLOT; ++slot) {
        state->slots[slot].container = INVENTORY_NO_CONTAINER;
    }
    for (int window = 0; window < INVENTORY_WINDOW_COUNT; ++window) {
        state->open[window] = INVENTORY_NO_CONTAINER;
        state->open_anchor[window] = INVENTORY_NO_CONTAINER;
    }
}

static int initialize_character(GameWorld* world, uint8_t player_index)
{
    if (!world || player_index >= ACCOUNT_COUNT) {
        return 0;
    }
    CharacterRuntimeState* character = &world->characters[player_index];
    if (character->initialized) {
        return character->inventory_ready;
    }

    memset(character, 0, sizeof(*character));
    character->max_health = PLAYER_HEALTH;
    character->health = PLAYER_HEALTH;
    character->max_mana = PLAYER_MANA;
    character->mana = PLAYER_MANA;
    character->level = PLAYER_LEVEL;
    for (int i = 0; i < SKILL_COUNT; ++i) {
        character->skills[i] = 10;
    }
    character->inventory_ready = (uint8_t)inventory_state_init(
        &character->inventory, &world->inventory_store);
    if (!character->inventory_ready) {
        return 0;
    }
    character->initialized = 1;
    return 1;
}

static int load_character_state(GameSession* s, uint8_t player_index)
{
    if (!initialize_character(s->world, player_index)) {
        return 0;
    }
    CharacterRuntimeState* character = &s->world->characters[player_index];
    if (!character->inventory_ready || s->inventory_ready) {
        return 0;
    }

    s->health = character->health;
    s->max_health = character->max_health;
    s->mana = character->mana;
    s->max_mana = character->max_mana;
    s->experience = character->experience;
    s->level = character->level;
    s->level_percent = character->level_percent;
    memcpy(s->skills, character->skills, sizeof(s->skills));
    memcpy(s->skill_tries, character->skill_tries, sizeof(s->skill_tries));
    memcpy(s->skill_percents, character->skill_percents,
           sizeof(s->skill_percents));
    s->food_seconds = character->food_seconds;
    s->food_regen_progress = character->food_regen_progress;
    if (character->respawn_pending) {
        s->health = s->max_health;
        s->mana = s->max_mana;
        s->food_seconds = 0;
        s->food_regen_progress = 0;
        character->respawn_pending = 0;
    }

    s->inventory = character->inventory;
    s->inventory_ready = 1;
    make_empty_inventory_state(&character->inventory,
                               &s->world->inventory_store);
    character->inventory_ready = 0;
    return 1;
}

static void save_character_state(GameSession* s)
{
    if (!s || s->player_index >= ACCOUNT_COUNT) {
        return;
    }
    CharacterRuntimeState* character = &s->world->characters[s->player_index];
    if (!character->initialized) {
        return;
    }

    character->health = s->health;
    character->max_health = s->max_health;
    character->mana = s->mana;
    character->max_mana = s->max_mana;
    character->experience = s->experience;
    character->level = s->level;
    character->level_percent = s->level_percent;
    memcpy(character->skills, s->skills, sizeof(character->skills));
    memcpy(character->skill_tries, s->skill_tries,
           sizeof(character->skill_tries));
    memcpy(character->skill_percents, s->skill_percents,
           sizeof(character->skill_percents));
    character->food_seconds = s->food_seconds;
    character->food_regen_progress = s->food_regen_progress;

    if (s->inventory_ready) {
        character->inventory = s->inventory;
        for (int window = 0; window < INVENTORY_WINDOW_COUNT; ++window) {
            character->inventory.open[window] = INVENTORY_NO_CONTAINER;
            character->inventory.open_anchor[window] = INVENTORY_NO_CONTAINER;
        }
        character->inventory_ready = 1;
        make_empty_inventory_state(&s->inventory,
                                   &s->world->inventory_store);
        s->inventory_ready = 0;
    }
}

static void handle_game_login(GameSession* s, const uint8_t* in, int inlen)
{
    NetMsgReader r;
    nmr_init(&r, in, inlen);

    uint8_t opcode = nmr_u8(&r);
    if (r.error || opcode != CLIENT_GAME_LOGIN) {
        printf("[%s] expected game login (0x0A), got 0x%02X, closing\n", s->peer_ip, (unsigned)opcode);
        game_session_close(s);
        return;
    }

    /* Two layouts exist for this packet (both seen on the wire):
     *   7.70: 0x0A, rsa[128]                                (129 bytes)
     *         block = 0x00, key[4], u16 OS, u16 version, u8 gamemaster, ...
     *   7.72: 0x0A, u16 OS, u16 version, rsa[128]           (133 bytes)
     *         block = 0x00, key[4], u8 gamemaster, ...
     * Whatever sits between the opcode and the RSA block is OS + version. */
    int plain_len = inlen - 1 - RSA_BLOCK_SIZE;
    if (plain_len != 0 && plain_len != 4) {
        printf("[%s] unsupported game login layout (%d plain bytes), closing\n",
               s->peer_ip, plain_len);
        game_session_close(s);
        return;
    }
    uint16_t client_os = 0;
    uint16_t version = 0;
    if (plain_len >= 4) {
        client_os = nmr_u16(&r);
        version = nmr_u16(&r);
        nmr_skip(&r, plain_len - 4);
    } else {
        nmr_skip(&r, plain_len);
    }
    const uint8_t* encrypted = nmr_bytes(&r, RSA_BLOCK_SIZE);

    uint8_t block[RSA_BLOCK_SIZE];
    memcpy(block, encrypted, RSA_BLOCK_SIZE);
    if (!rsa_decrypt(block)) {
        printf("[%s] RSA decryption failed: does the client use the key selected in config.h?\n", s->peer_ip);
        game_session_close(s);
        return;
    }

    NetMsgReader b;
    nmr_init(&b, block + 1, RSA_BLOCK_SIZE - 1);    /* skip the 0x00 byte */
    for (int i = 0; i < 4; ++i) {
        s->key[i] = nmr_u32(&b);
    }

    /* 7.72 keeps only the gamemaster byte here. 7.70 additionally keeps OS
     * and version inside the RSA block before that byte. */
    int header_start = b.pos;
    int header_len = plain_len >= 4 ? 1 : 5;
    printf("[%s] game login header (%d bytes):", s->peer_ip, header_len);
    for (int i = 0; i < header_len; ++i) {
        printf(" %02X", b.buf[header_start + i]);
    }
    printf("\n");
    if (header_len >= 4 && version == 0) {
        b.pos = header_start;
        client_os = nmr_u16(&b);
        version = nmr_u16(&b);
    }
    b.pos = header_start + header_len;

    uint32_t account = nmr_u32(&b);
    char name[32];
    char password[64];
    nmr_string(&b, name, sizeof(name));
    nmr_string(&b, password, sizeof(password));
    if (b.error) {
        printf("[%s] malformed game login block, closing\n", s->peer_ip);
        game_session_close(s);
        return;
    }

    printf("[%s] game login: version %u, os %u, account %u, character \"%s\"\n",
           s->peer_ip, (unsigned)version, (unsigned)client_os,
           (unsigned)account, name);

    if (version < MIN_CLIENT_VERSION || version > MAX_CLIENT_VERSION) {
        printf("[%s] -> rejected: unsupported client version\n", s->peer_ip);
        send_login_error(s, "Only clients with protocol 7.7 - 7.72 allowed!");
        game_session_close(s);
        return;
    }
    const AccountRecord* record =
        account_authenticate_character(account, password, name);
    if (!record) {
        printf("[%s] -> rejected: wrong account, password or character\n", s->peer_ip);
        send_login_error(s, "Please enter a valid account number and password.");
        game_session_close(s);
        return;
    }
    for (int i = 0; i < s->world->session_count; ++i) {
        GameSession* other = &s->world->sessions[i];
        if (other != s && other->logged_in &&
            other->account_number == record->number) {
            printf("[%s] -> rejected: character already online\n", s->peer_ip);
            send_login_error(s, "This character is already logged in.");
            game_session_close(s);
            return;
        }
    }

    s->player_index = record->player_index;
    s->account_number = record->number;
    s->creature_id = record->creature_id;
    s->look_head = record->look_head;
    s->look_body = record->look_body;
    s->look_legs = record->look_legs;
    s->look_feet = record->look_feet;
    strncpy(s->name, record->character, sizeof(s->name) - 1);
    s->name[sizeof(s->name) - 1] = 0;
    if (!choose_spawn(s)) {
        printf("[%s] -> rejected: no free visible spawn tile\n", s->peer_ip);
        send_login_error(s, "There is no free place to enter the game.");
        game_session_close(s);
        return;
    }
    if (!load_character_state(s, record->player_index)) {
        printf("[%s] -> rejected: world container pool exhausted\n", s->peer_ip);
        send_login_error(s, "The game world cannot load that inventory yet.");
        game_session_close(s);
        return;
    }
    refresh_player_light(s);
    s->logged_in = 1;
    s->login_deadline_ms = 0;
    s->dir = DIR_SOUTH;
    s->known_players = 0;
    s->walk_count = 0;

    uint32_t now = net_now_ms();
    s->next_step_ms = now;
    s->next_ping_ms = now + PING_INTERVAL_MS;
    s->next_spell_ms = now;
    s->next_attack_ms = now;
    s->next_defense_ms = now;
    s->next_food_tick_ms = s->food_seconds ? now + 1000u : 0u;
    s->last_activity_ms = now;

    printf("[%s] -> %s enters the world at %u,%u,%u\n", s->peer_ip, s->name,
           (unsigned)s->x, (unsigned)s->y, (unsigned)s->z);
    if (send_initial_state(s) && s->logged_in) {
        broadcast_tile_refresh(s->world, s->x, s->y, s->z, s);
    }
}

/* ---- walking --------------------------------------------------------------- */

static void direction_delta(uint8_t dir, int* dx, int* dy)
{
    *dx = 0;
    *dy = 0;
    switch (dir) {
    case DIR_NORTH:     *dy = -1; break;
    case DIR_EAST:      *dx = 1;  break;
    case DIR_SOUTH:     *dy = 1;  break;
    case DIR_WEST:      *dx = -1; break;
    case DIR_SOUTHWEST: *dx = -1; *dy = 1;  break;
    case DIR_SOUTHEAST: *dx = 1;  *dy = 1;  break;
    case DIR_NORTHWEST: *dx = -1; *dy = -1; break;
    case DIR_NORTHEAST: *dx = 1;  *dy = -1; break;
    default: break;
    }
}

static void queue_step(GameSession* s, uint8_t dir)
{
    if (s->walk_count < WALK_QUEUE_SIZE) {
        s->walk_queue[s->walk_count++] = dir;
    }
}

static const char* direction_name(uint8_t dir)
{
    static const char* names[8] = {
        "north", "east", "south", "west",
        "southwest", "southeast", "northwest", "northeast"
    };
    return dir < 8 ? names[dir] : "invalid";
}

static void queue_client_step(GameSession* s, uint8_t dir, uint32_t now)
{
    int32_t wait = (int32_t)(s->next_step_ms - now);
    queue_step(s, dir);
    printf("[%s] %s requests %s at %u,%u,%u (queue %d, wait %d ms)\n",
           s->peer_ip, s->name, direction_name(dir),
           (unsigned)s->x, (unsigned)s->y, (unsigned)s->z,
           s->walk_count, wait > 0 ? (int)wait : 0);
}

static void broadcast_creature_move(GameSession* subject,
                                    int ox, int oy, int oz,
                                    int nx, int ny, int nz,
                                    uint8_t old_stackpos)
{
    GameWorld* world = subject->world;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (viewer == subject || !viewer->active || !viewer->logged_in) {
            continue;
        }
        int saw_old = position_visible(viewer, ox, oy, oz);
        int sees_new = position_visible(viewer, nx, ny, nz);
        if (!saw_old && !sees_new) {
            continue;
        }

        NetMsgWriter w;
        out_begin(&w);
        if (saw_old && sees_new) {
            nmw_u8(&w, SERVER_CREATURE_MOVE);
            add_position(&w, ox, oy, oz);
            nmw_u8(&w, old_stackpos);
            add_position(&w, nx, ny, nz);
        } else if (saw_old) {
            nmw_u8(&w, SERVER_TILE_THING_REMOVE);
            add_position(&w, ox, oy, oz);
            nmw_u8(&w, old_stackpos);
        } else {
            nmw_u8(&w, SERVER_TILE_ITEM_ADD);
            add_position(&w, nx, ny, nz);
            add_creature(&w, viewer, subject);
        }
        out_send(viewer, &w);
    }
}

static int teleport_player(GameSession* s, int nx, int ny, int nz);

static int tile_collision_displacement(const GameWorld* world,
                                       int x, int y, int z,
                                       int8_t* dx, int8_t* dy, int8_t* dz)
{
    WorldMapTile tile;
    if (!get_tile(world, x, y, z, &tile)) {
        return 0;
    }
    for (int i = 0; i < tile.count; ++i) {
        if (world_map_collision_displacement(tile.items[i].id,
                                             dx, dy, dz)) {
            return 1;
        }
    }
    return 0;
}

/* Move one tile and send the creature move plus the newly visible map
 * row/column, exactly the way the client expects it. */
static void do_step(GameSession* s, uint8_t dir, uint32_t now)
{
    int dx, dy;
    direction_delta(dir, &dx, &dy);

    int ox = s->x, oy = s->y, z = s->z;
    int nx = ox + dx, ny = oy + dy;
    if (!tile_is_walkable(s->world, nx, ny, z) ||
        !tile_can_show_creature(s->world, nx, ny, z) ||
        tile_has_creature(s->world, nx, ny, z)) {
        s->walk_count = 0;
        printf("[%s] %s cannot walk to %d,%d,%d (blocked)\n",
               s->peer_ip, s->name, nx, ny, z);
        send_cancel_walk(s);
        return;
    }
    int old_stackpos = player_stack_position(s, ox, oy, z);
    if (old_stackpos < 0) {
        s->walk_count = 0;
        send_cancel_walk(s);
        return;
    }

    s->x = (uint16_t)nx;
    s->y = (uint16_t)ny;
    if (dy < 0) {
        s->dir = DIR_NORTH;
    } else if (dy > 0) {
        s->dir = DIR_SOUTH;
    }
    if (dx > 0) {
        s->dir = DIR_EAST;
    } else if (dx < 0) {
        s->dir = DIR_WEST;
    }

    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_CREATURE_MOVE);
    add_position(&w, ox, oy, z);
    nmw_u8(&w, (uint8_t)old_stackpos);
    add_position(&w, nx, ny, z);

    if (oy > ny) {                          /* north: new top row */
        nmw_u8(&w, SERVER_MAP_ROW_NORTH);
        add_map(&w, s, ox - 8, ny - 6, z, VIEWPORT_WIDTH, 1);
    } else if (oy < ny) {                   /* south: new bottom row */
        nmw_u8(&w, SERVER_MAP_ROW_SOUTH);
        add_map(&w, s, ox - 8, ny + 7, z, VIEWPORT_WIDTH, 1);
    }
    if (ox < nx) {                          /* east: new right column */
        nmw_u8(&w, SERVER_MAP_COL_EAST);
        add_map(&w, s, nx + 9, ny - 6, z, 1, VIEWPORT_HEIGHT);
    } else if (ox > nx) {                   /* west: new left column */
        nmw_u8(&w, SERVER_MAP_COL_WEST);
        add_map(&w, s, nx - 8, ny - 6, z, 1, VIEWPORT_HEIGHT);
    }
    if (!out_send(s, &w)) {
        /* The close path refreshes the new tile. Observers have not received
         * the move yet, so also clear the creature from its old tile. */
        broadcast_tile_refresh(s->world, ox, oy, z, s);
        return;
    }
    broadcast_creature_move(s, ox, oy, z, nx, ny, z,
                            (uint8_t)old_stackpos);

    /* Step duration the way the client computes it, rounded up to the beat. */
    uint16_t ground_speed = world_map_enabled()
        ? world_map_walk_speed(nx, ny, z, GROUND_SPEED) : GROUND_SPEED;
    uint32_t speed = s->speed ? (uint32_t)s->speed : (uint32_t)PLAYER_SPEED;
    uint32_t duration = 1000u * ground_speed / speed;
    if (duration < 10) {
        duration = 10;
    }
    if (dx != 0 && dy != 0) {
        duration *= 2;                      /* 7.7 diagonal step factor */
    }
    if (speed <= PLAYER_SPEED) {
        duration = ((duration + SERVER_BEAT_MS - 1) / SERVER_BEAT_MS) * SERVER_BEAT_MS;
    }
    s->next_step_ms = now + duration;
    printf("[%s] %s walks %d,%d,%d -> %d,%d,%d (stack %u, ground %u)\n",
           s->peer_ip, s->name, ox, oy, z, nx, ny, z,
           (unsigned)old_stackpos, (unsigned)ground_speed);
    sync_container_windows(s, 0);

    int8_t collision_dx;
    int8_t collision_dy;
    int8_t collision_dz;
    if (tile_collision_displacement(s->world, nx, ny, z,
                                    &collision_dx, &collision_dy,
                                    &collision_dz)) {
        teleport_player(s, nx + collision_dx, ny + collision_dy,
                        z + collision_dz);
    }
}

static void process_walk_queue(GameSession* s, uint32_t now)
{
    if (s->walk_count > 0 && (int32_t)(now - s->next_step_ms) >= 0) {
        uint8_t dir = s->walk_queue[0];
        --s->walk_count;
        memmove(s->walk_queue, s->walk_queue + 1, (size_t)s->walk_count);
        do_step(s, dir, now);
    }
}

static void do_turn(GameSession* s, uint8_t dir)
{
    s->dir = dir;
    int stackpos = player_stack_position(s, s->x, s->y, s->z);
    if (stackpos < 0) {
        return;
    }
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* viewer = &s->world->sessions[i];
            if ((viewer == s) != (pass == 1) || !viewer->active ||
                !position_visible(viewer, s->x, s->y, s->z)) {
                continue;
            }
            NetMsgWriter w;
            out_begin(&w);
            nmw_u8(&w, SERVER_CREATURE_TURN);
            add_position(&w, s->x, s->y, s->z);
            nmw_u8(&w, (uint8_t)stackpos);
            nmw_u16(&w, CREATURE_TURN_MARKER);
            nmw_u32(&w, s->creature_id);
            nmw_u8(&w, dir);
            out_send(viewer, &w);
        }
    }
}

/* ---- talking --------------------------------------------------------------- */

static const char* talk_type_name(uint8_t type)
{
    switch (type) {
    case TALKTYPE_SAY:     return "says";
    case TALKTYPE_WHISPER: return "whispers";
    case TALKTYPE_YELL:    return "yells";
    default:               return "speaks";
    }
}

static void uppercase_ascii(char* text)
{
    for (; *text; ++text) {
        if (*text >= 'a' && *text <= 'z') {
            *text = (char)(*text - 'a' + 'A');
        }
    }
}

static void add_spatial_speech(NetMsgWriter* w, const GameSession* s,
                               uint32_t statement_id, uint8_t type,
                               const char* text)
{
    nmw_u8(w, SERVER_CREATURE_SPEAK);
    nmw_u32(w, statement_id);               /* present in every 7.70+ speech packet */
    nmw_string(w, s->name);
    nmw_u8(w, type);
    add_position(w, s->x, s->y, s->z);
    nmw_string(w, text);
}

static void broadcast_spatial_speech(GameSession* s, uint8_t type,
                                     const char* text, uint32_t statement_id,
                                     const GameSession* exclude)
{
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* viewer = &s->world->sessions[i];
            if (viewer == exclude || (viewer == s) != (pass == 1) ||
                !viewer->active ||
                !viewer->logged_in || viewer->z != s->z) {
                continue;
            }
            int dx = viewer->x > s->x ? viewer->x - s->x : s->x - viewer->x;
            int dy = viewer->y > s->y ? viewer->y - s->y : s->y - viewer->y;
            int in_range = type == TALKTYPE_YELL
                ? dx <= 30 && dy <= 30 : dx <= 8 && dy <= 6;
            if (!in_range) {
                continue;
            }
            const char* heard = text;
            if (type == TALKTYPE_WHISPER && (dx > 1 || dy > 1)) {
                heard = "pspsps";
            }
            NetMsgWriter w;
            out_begin(&w);
            add_spatial_speech(&w, s, statement_id, type, heard);
            out_send(viewer, &w);
        }
    }
}

static void send_spatial_speech(GameSession* s, uint8_t type, const char* text)
{
    broadcast_spatial_speech(s, type, text, ++g_statement_id, 0);
}

static int floor_add(GameWorld* world, int x, int y, int z, InventoryItem item);
static int append_container_window_sync(GameSession* s, NetMsgWriter* w, int refresh);
static int make_loot_item(GameWorld* world, uint16_t object_id, uint8_t subtype, InventoryItem* item);

static uint8_t calculate_dir_toward(int from_x, int from_y, int to_x, int to_y, uint8_t current_dir)
{
    int dx = to_x - from_x;
    int dy = to_y - from_y;
    int abs_x = dx < 0 ? -dx : dx;
    int abs_y = dy < 0 ? -dy : dy;
    if (abs_x > abs_y) {
        return dx > 0 ? DIR_EAST : DIR_WEST;
    } else if (abs_y > abs_x) {
        return dy > 0 ? DIR_SOUTH : DIR_NORTH;
    } else if (dx != 0 || dy != 0) {
        uint8_t horiz = dx > 0 ? DIR_EAST : DIR_WEST;
        uint8_t vert = dy > 0 ? DIR_SOUTH : DIR_NORTH;
        if (current_dir == horiz || current_dir == vert) {
            return current_dir;
        }
        return vert;
    }
    return current_dir;
}

static int npc_interlocutor_valid(const GameWorld* world, const Npc* npc,
                                  uint32_t now)
{
    if (npc->interlocutor_slot >= world->session_count ||
        (int32_t)(now - npc->last_talk_ms) >= 30000) {
        return 0;
    }
    const GameSession* player = &world->sessions[npc->interlocutor_slot];
    if (!player->active || !player->logged_in || player->dead ||
        player->generation != npc->interlocutor_generation ||
        player->z != npc->z) {
        return 0;
    }
    int dx = player->x > npc->x ? player->x - npc->x : npc->x - player->x;
    int dy = player->y > npc->y ? player->y - npc->y : npc->y - player->y;
    return dx <= 8 && dy <= 6;
}

static void npc_release_focus(Npc* npc)
{
    npc->interlocutor_slot = 0xFF;
    npc->interlocutor_generation = 0;
    npc->last_talk_ms = 0;
    npc->topic = 0;
    npc->trade_type = 0;
    npc->trade_amount = 0;
    npc->trade_price = 0;
}

static void release_stale_npc_focus(GameWorld* world, uint32_t now)
{
    for (int i = 0; i < world->npc_count; ++i) {
        Npc* npc = &world->npcs[i];
        if (npc->active && npc->interlocutor_slot != 0xFF &&
            !npc_interlocutor_valid(world, npc, now)) {
            npc_release_focus(npc);
        }
    }
}

static void add_npc_spatial_speech(NetMsgWriter* w, const Npc* npc,
                                   uint32_t statement_id, const char* text)
{
    nmw_u8(w, SERVER_CREATURE_SPEAK);
    nmw_u32(w, statement_id);
    nmw_string(w, npc->definition->name);
    nmw_u8(w, TALKTYPE_SAY);
    add_position(w, npc->x, npc->y, npc->z);
    nmw_string(w, text);
}

static void broadcast_npc_speech(GameWorld* world, const Npc* npc,
                                 const char* text)
{
    uint32_t statement_id = ++g_statement_id;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !position_visible(viewer, npc->x, npc->y,
                                                  npc->z)) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        add_npc_spatial_speech(&w, npc, statement_id, text);
        out_send(viewer, &w);
    }
}

static void broadcast_npc_turn(GameWorld* world, int slot, uint8_t dir)
{
    Npc* npc = &world->npcs[slot];
    int stack = tile_stack_position(world, npc->x, npc->y, npc->z,
                                    TILE_THING_NPC, (uint8_t)slot);
    if (stack < 0) {
        return;
    }
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !viewer->logged_in ||
            !position_visible(viewer, npc->x, npc->y, npc->z)) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        nmw_u8(&w, SERVER_CREATURE_TURN);
        add_position(&w, npc->x, npc->y, npc->z);
        nmw_u8(&w, (uint8_t)stack);
        nmw_u16(&w, CREATURE_TURN_MARKER);
        nmw_u32(&w, npc->id);
        nmw_u8(&w, dir);
        out_send(viewer, &w);
    }
}

static void turn_npc_toward(GameWorld* world, int slot, uint16_t tx, uint16_t ty)
{
    Npc* npc = &world->npcs[slot];
    uint8_t dir = calculate_dir_toward(npc->x, npc->y, tx, ty, npc->dir);
    if (npc->dir != dir) {
        npc->dir = dir;
        broadcast_npc_turn(world, slot, dir);
    }
}

static void player_give_or_drop_item(GameSession* s, uint16_t item_type, uint32_t amount)
{
    if (!s || item_type == 0 || amount == 0) {
        return;
    }
    GameWorld* world = s->world;
    int floor_dropped = 0;

    InventoryItem probe;
    probe.type = item_type;
    probe.subtype = 1;
    probe.container = INVENTORY_NO_CONTAINER;
    probe.expires_at_ms = 0;
    int stackable = inventory_item_is_stackable(&probe);

    if (stackable) {
        while (amount > 0) {
            uint8_t count = amount > 100 ? 100 : (uint8_t)amount;
            amount -= count;
            InventoryItem item;
            if (!make_loot_item(world, item_type, count, &item)) {
                break;
            }
            if (!inventory_give_item(&s->inventory, item)) {
                floor_add(world, s->x, s->y, s->z, item);
                floor_dropped = 1;
            }
        }
    } else {
        while (amount > 0) {
            --amount;
            InventoryItem item;
            if (!make_loot_item(world, item_type, 0, &item)) {
                break;
            }
            if (!inventory_give_item(&s->inventory, item)) {
                floor_add(world, s->x, s->y, s->z, item);
                floor_dropped = 1;
            }
        }
    }

    if (floor_dropped) {
        broadcast_tile_refresh(world, s->x, s->y, s->z, 0);
    }
}

static void player_give_or_drop_money(GameSession* s, uint32_t amount)
{
    if (!s || amount == 0) {
        return;
    }
    uint32_t crystals = amount / 10000;
    amount %= 10000;
    uint32_t plats = amount / 100;
    amount %= 100;
    uint32_t golds = amount;

    if (crystals > 0) {
        player_give_or_drop_item(s, ITEM_CRYSTAL_COIN_ID, crystals);
    }
    if (plats > 0) {
        player_give_or_drop_item(s, ITEM_PLATINUM_COIN_ID, plats);
    }
    if (golds > 0) {
        player_give_or_drop_item(s, ITEM_GOLD_COIN_ID, golds);
    }
}

static uint32_t npc_count_item_cb(void* user_data, uint16_t item_type)
{
    const GameSession* s = (const GameSession*)user_data;
    if (!s) {
        return 0;
    }
    return inventory_count_item(&s->inventory, item_type);
}

static void handle_npc_speech(GameSession* speaker, const char* text,
                              uint32_t now)
{
    GameWorld* world = speaker->world;
    release_stale_npc_focus(world, now);
    for (int i = 0; i < world->npc_count; ++i) {
        Npc* npc = &world->npcs[i];
        if (!npc->active || npc->z != speaker->z) {
            continue;
        }
        int dx = speaker->x > npc->x ? speaker->x - npc->x
                                     : npc->x - speaker->x;
        int dy = speaker->y > npc->y ? speaker->y - npc->y
                                     : npc->y - speaker->y;
        if (dx > 3 || dy > 3) {
            continue;
        }

        uint8_t situation;
        if (npc->interlocutor_slot == 0xFF) {
            situation = NPC_SITUATION_ADDRESS;
        } else if (npc->interlocutor_slot == speaker->slot &&
                   npc->interlocutor_generation == speaker->generation) {
            situation = NPC_SITUATION_DEFAULT;
        } else {
            situation = NPC_SITUATION_BUSY;
        }

        if (situation == NPC_SITUATION_ADDRESS) {
            npc->topic = 0;
            npc->trade_type = 0;
            npc->trade_amount = 0;
            npc->trade_price = 0;
        }

        NpcReplyContext context;
        context.player_name = speaker->name;
        context.level = speaker->level;
        context.sex = NPC_SEX_MALE;         /* current test characters use look 128 */
        context.premium = 0;
        context.topic = npc->topic;
        context.trade_type = npc->trade_type;
        context.trade_amount = npc->trade_amount;
        context.trade_price = npc->trade_price;
        context.player_money = inventory_count_money(&speaker->inventory);
        context.item_count = npc->trade_type ? inventory_count_item(&speaker->inventory, npc->trade_type) : 0;
        context.count_item_callback = npc_count_item_cb;
        context.user_data = speaker;

        char response[256];
        int idle = 0;
        NpcReplyResult result;
        memset(&result, 0, sizeof(result));
        int matched = npc_catalog_reply(npc->definition, situation, &context,
                                        text, response, sizeof(response),
                                        &idle, &result);
        if (!matched) {
            if (npc_catalog_last_error()[0]) {
                fprintf(stderr, "NPC %s dialogue error: %s\n",
                        npc->definition->name, npc_catalog_last_error());
            }
            continue;
        }

        if (situation == NPC_SITUATION_ADDRESS && !idle) {
            npc->interlocutor_slot = speaker->slot;
            npc->interlocutor_generation = speaker->generation;
            npc->last_talk_ms = now;
        } else if (situation == NPC_SITUATION_DEFAULT) {
            npc->last_talk_ms = now;
            if (idle) {
                npc_release_focus(npc);
            }
        }

        if (situation != NPC_SITUATION_BUSY && !idle) {
            uint32_t amount = result.set_amount ? result.trade_amount : npc->trade_amount;
            if (amount == 0) {
                amount = 1;
            }
            uint32_t price = result.set_price ? result.trade_price : npc->trade_price;
            uint16_t c_type = result.create_type ? result.create_type : npc->trade_type;
            uint16_t d_type = result.delete_type ? result.delete_type : npc->trade_type;

            if (result.action_flags != NPC_ACTION_NONE) {
                int inventory_mutated = 0;
                if (result.action_flags & NPC_ACTION_DELETE_MONEY) {
                    if (inventory_delete_money(&speaker->inventory, price)) {
                        inventory_mutated = 1;
                    }
                }
                if (result.action_flags & NPC_ACTION_CREATE_ITEM) {
                    player_give_or_drop_item(speaker, c_type, amount);
                    inventory_mutated = 1;
                }
                if (result.action_flags & NPC_ACTION_DELETE_ITEM) {
                    if (inventory_delete_item(&speaker->inventory, d_type, amount)) {
                        inventory_mutated = 1;
                    }
                }
                if (result.action_flags & NPC_ACTION_CREATE_MONEY) {
                    player_give_or_drop_money(speaker, price);
                    inventory_mutated = 1;
                }
                if (inventory_mutated) {
                    NetMsgWriter inv_w;
                    out_begin(&inv_w);
                    append_container_window_sync(speaker, &inv_w, 0);
                    inventory_write_state(&speaker->inventory, &inv_w);
                    add_stats(&inv_w, speaker);
                    out_send(speaker, &inv_w);
                }
            }

            if (result.set_type) {
                npc->trade_type = result.trade_type;
            }
            if (result.set_amount) {
                npc->trade_amount = result.trade_amount;
            }
            if (result.set_price) {
                npc->trade_price = result.trade_price;
            }
            if (result.set_topic) {
                npc->topic = result.topic;
            } else {
                npc->topic = 0;
                npc->trade_type = 0;
                npc->trade_amount = 0;
                npc->trade_price = 0;
            }
        }

        turn_npc_toward(world, i, speaker->x, speaker->y);

        if (response[0]) {
            printf("[NPC] %s says to %s: %s\n", npc->definition->name,
                   speaker->name, response);
            broadcast_npc_speech(world, npc, response);
        }
    }
}

static void add_magic_effect(NetMsgWriter* w, int x, int y, int z, uint8_t effect)
{
    nmw_u8(w, SERVER_MAGIC_EFFECT);
    add_position(w, x, y, z);
    nmw_u8(w, (uint8_t)(effect + 1));
}

static void broadcast_magic_effect(GameSession* source, int x, int y, int z,
                                   uint8_t effect)
{
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < source->world->session_count; ++i) {
            GameSession* viewer = &source->world->sessions[i];
            if ((viewer == source) != (pass == 1) || !viewer->active ||
                !position_visible(viewer, x, y, z)) {
                continue;
            }
            NetMsgWriter w;
            out_begin(&w);
            add_magic_effect(&w, x, y, z, effect);
            out_send(viewer, &w);
        }
    }
}

static void add_animated_text(NetMsgWriter* w, int x, int y, int z,
                              uint8_t color, const char* text)
{
    nmw_u8(w, SERVER_ANIMATED_TEXT);
    add_position(w, x, y, z);
    nmw_u8(w, color);
    nmw_string(w, text);
}

static void send_sample_effects(GameSession* s)
{
    static const struct {
        int8_t dx;
        int8_t dy;
        uint8_t effect;
    } effects[] = {
        {-2, -1, EFFECT_PUFF},
        { 0, -1, EFFECT_EXPLOSION_AREA},
        { 2, -1, EFFECT_FIRE_AREA},
        {-2,  1, EFFECT_YELLOW_RINGS},
        { 0,  1, EFFECT_TELEPORT},
        { 2,  1, EFFECT_MAGIC_ENERGY}
    };

    NetMsgWriter w;
    out_begin(&w);
    for (unsigned i = 0; i < sizeof(effects) / sizeof(effects[0]); ++i) {
        add_magic_effect(&w, s->x + effects[i].dx, s->y + effects[i].dy,
                         s->z, effects[i].effect);
    }
    add_animated_text(&w, s->x, s->y, s->z, TEXTCOLOR_YELLOW, "Effects OK");
    out_send(s, &w);
}

static void send_all_effects(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);
    for (uint8_t effect = 0; effect < EFFECT_COUNT; ++effect) {
        int x = s->x + ((effect % 5) - 2) * 2;
        int y = s->y + ((effect / 5) - 2) * 2;
        add_magic_effect(&w, x, y, s->z, effect);
    }
    add_animated_text(&w, s->x, s->y - 5, s->z,
                      TEXTCOLOR_YELLOW, "Effects 0-24");
    out_send(s, &w);
}

static void send_one_effect(GameSession* s, uint8_t effect)
{
    char label[32];
    sprintf(label, "Effect %u", (unsigned)effect);

    NetMsgWriter w;
    out_begin(&w);
    add_magic_effect(&w, s->x, s->y, s->z, effect);
    add_animated_text(&w, s->x, s->y, s->z, TEXTCOLOR_YELLOW, label);
    out_send(s, &w);
}

#define MONSTER_BODY_LOOT_SLOTS 10

static void release_loot_items(GameWorld* world, InventoryItem* items,
                               uint8_t count)
{
    for (uint8_t i = 0; i < count; ++i) {
        inventory_release_item(&world->inventory_store, &items[i]);
    }
}

static int make_loot_item(GameWorld* world, uint16_t object_id,
                          uint8_t subtype, InventoryItem* item)
{
    if (world_map_item_is_container(object_id)) {
        return inventory_make_container(&world->inventory_store, object_id,
                                        0, 0, item);
    }
    return inventory_make_item(object_id, subtype, item);
}

static int append_loot_item(GameWorld* world, InventoryItem* items,
                            uint8_t* count, uint8_t capacity,
                            uint16_t object_id, uint8_t subtype)
{
    InventoryItem item;
    if (!make_loot_item(world, object_id, subtype, &item)) {
        return 0;
    }
    if (*count >= capacity) {
        inventory_release_item(&world->inventory_store, &item);
        return 0;
    }
    items[(*count)++] = item;
    return 1;
}

static void prepare_monster_corpse(GameWorld* world, Monster* monster,
                                   const MonsterDefinition* type)
{
    InventoryItem body[MONSTER_BODY_LOOT_SLOTS];
    InventoryItem bag_items[8];
    uint8_t body_count = 0;
    uint8_t bag_count = 0;
    monster->corpse.type = 0;
    monster->corpse.subtype = 0;
    monster->corpse.container = INVENTORY_NO_CONTAINER;

    for (uint8_t i = 0; i < type->loot_count; ++i) {
        const MonsterLootDefinition* loot = &type->loot[i];
        if (world_random(world) % 1000u > loot->probability) {
            continue;
        }
        uint16_t amount = (uint16_t)(1u +
            world_random(world) % (uint32_t)loot->maximum);
        int in_bag = world_map_item_prefers_loot_bag(loot->object_id);
        InventoryItem* destination = in_bag ? bag_items : body;
        uint8_t* destination_count = in_bag ? &bag_count : &body_count;
        uint8_t destination_capacity = in_bag ? 8 : MONSTER_BODY_LOOT_SLOTS;

        if (world_map_item_is_stackable(loot->object_id)) {
            while (amount > 0) {
                uint8_t stack = (uint8_t)(amount > 100 ? 100 : amount);
                append_loot_item(world, destination, destination_count,
                                 destination_capacity, loot->object_id, stack);
                amount = (uint16_t)(amount - stack);
            }
        } else {
            while (amount-- > 0) {
                append_loot_item(world, destination, destination_count,
                                 destination_capacity, loot->object_id, 0);
            }
        }
    }

    if (bag_count > 0) {
        InventoryItem bag;
        if (inventory_make_container(&world->inventory_store, 2853,
                                     bag_items, bag_count, &bag)) {
            if (body_count == MONSTER_BODY_LOOT_SLOTS) {
                --body_count;
                inventory_release_item(&world->inventory_store,
                                       &body[body_count]);
            }
            for (int i = body_count; i > 0; --i) {
                body[i] = body[i - 1];
            }
            body[0] = bag;
            ++body_count;
        } else {
            release_loot_items(world, bag_items, bag_count);
        }
    }

    uint16_t corpse_id = type->male_corpse;
    if (!corpse_id || !world_map_item_exists(corpse_id)) {
        release_loot_items(world, body, body_count);
        return;
    }
    if (world_map_item_is_container(corpse_id)) {
        uint8_t capacity = world_map_container_capacity(corpse_id);
        while (body_count > capacity || body_count > INVENTORY_CONTAINER_MAX) {
            --body_count;
            inventory_release_item(&world->inventory_store, &body[body_count]);
        }
        if (!inventory_make_container(&world->inventory_store, corpse_id,
                                      body, body_count, &monster->corpse)) {
            release_loot_items(world, body, body_count);
        }
    } else {
        release_loot_items(world, body, body_count);
        inventory_make_item(corpse_id, 0, &monster->corpse);
    }
}

struct MonsterSpawnPoint {
    uint16_t x;
    uint16_t y;
};

#define MONSTER_SPAWN_RADIUS 4
#define MAX_COMMAND_MONSTERS 16

static int append_monster_spawn_point(
    const GameSession* s, int x, int y,
    MonsterSpawnPoint points[MAX_MONSTERS], uint8_t* count)
{
    if (x < 0 || x > 65535 || y < 0 || y > 65535 ||
        *count >= MAX_MONSTERS ||
        !tile_is_walkable(s->world, x, y, s->z) ||
        !tile_can_show_creature(s->world, x, y, s->z) ||
        tile_has_creature(s->world, x, y, s->z)) {
        return 0;
    }
    for (uint8_t i = 0; i < *count; ++i) {
        if (points[i].x == x && points[i].y == y) {
            return 0;
        }
    }
    points[*count].x = (uint16_t)x;
    points[*count].y = (uint16_t)y;
    ++*count;
    return 1;
}

static uint8_t find_monster_spawn_points(
    const GameSession* s, uint8_t requested,
    MonsterSpawnPoint points[MAX_MONSTERS])
{
    uint8_t count = 0;
    static const int8_t turn_offsets[4] = {
        0, 1, 3, 2                         /* front, right, left, back */
    };
    for (unsigned i = 0;
         i < sizeof(turn_offsets) && count < requested; ++i) {
        uint8_t dir = (uint8_t)((s->dir + turn_offsets[i]) & 3);
        int dx;
        int dy;
        direction_delta(dir, &dx, &dy);
        append_monster_spawn_point(s, s->x + dx, s->y + dy,
                                   points, &count);
    }

    /* Continue in expanding Chebyshev rings.  The four facing-relative
     * cardinal tiles above preserve the useful single-spawn behavior; the
     * rings provide enough deterministic nearby positions for batch tests. */
    for (int radius = 1;
         radius <= MONSTER_SPAWN_RADIUS && count < requested; ++radius) {
        for (int dy = -radius; dy <= radius && count < requested; ++dy) {
            for (int dx = -radius; dx <= radius && count < requested; ++dx) {
                int edge_x = dx < 0 ? -dx : dx;
                int edge_y = dy < 0 ? -dy : dy;
                if ((edge_x > edge_y ? edge_x : edge_y) != radius) {
                    continue;
                }
                append_monster_spawn_point(s, s->x + dx, s->y + dy,
                                           points, &count);
            }
        }
    }
    return count;
}

static void initialize_monster_at(GameWorld* world, uint8_t slot,
                                  const MonsterDefinition* type,
                                  uint16_t x, uint16_t y, uint8_t z,
                                  uint16_t home_index, uint32_t now)
{
    Monster* monster = &world->monsters[slot];
    memset(monster, 0, sizeof(*monster));
    monster->active = 1;
    monster->definition = type;
    monster->dir = DIR_SOUTH;
    monster->target_slot = 0xFF;
    monster->home_index = home_index;
    monster->id = world->next_monster_id++;
    if (monster->id < 0x40000001u) {
        monster->id = 0x40000001u;
        world->next_monster_id = 0x40000002u;
    }
    monster->x = x;
    monster->y = y;
    monster->z = z;
    monster->health = type->hit_points > 0
        ? (uint32_t)type->hit_points
        : (type->max_hit_points > 0 ? (uint32_t)type->max_hit_points : 1u);
    prepare_monster_corpse(world, monster, type);
    monster->next_ai_ms = now;
    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
    monster->next_step_ms = now + MONSTER_STEP_MS;
    broadcast_tile_refresh(world, x, y, z, 0);
}

static void initialize_monster(GameSession* s, uint8_t slot,
                               const MonsterDefinition* type,
                               const MonsterSpawnPoint* point, uint32_t now)
{
    initialize_monster_at(s->world, slot, type, point->x, point->y, s->z,
                          MONSTER_HOME_NONE, now);
    printf("[%s] %s spawns %s (%u) at %d,%d,%u\n", s->peer_ip,
           s->name, type->name,
           (unsigned)s->world->monsters[slot].id,
           (int)point->x, (int)point->y, (unsigned)s->z);
}

static int spawn_monsters(GameSession* s, const MonsterDefinition* type,
                          uint8_t requested, uint32_t now)
{
    uint8_t free_slots[MAX_MONSTERS];
    uint8_t free_count = 0;
    uint8_t command_count = 0;
    MonsterSpawnPoint points[MAX_MONSTERS];
    if (!type || requested == 0 || requested > MAX_COMMAND_MONSTERS) {
        return 0;
    }
    for (uint8_t i = 0; i < MAX_MONSTERS; ++i) {
        if (!s->world->monsters[i].active) {
            free_slots[free_count++] = i;
        } else if (s->world->monsters[i].home_index == MONSTER_HOME_NONE) {
            ++command_count;
        }
    }
    if ((unsigned)command_count + requested > MAX_COMMAND_MONSTERS ||
        free_count < requested ||
        find_monster_spawn_points(s, requested, points) < requested) {
        return 0;
    }

    /* Slots and distinct tiles are fully reserved before the first mutation,
     * so a batch request is never partially visible. */
    for (uint8_t i = 0; i < requested; ++i) {
        initialize_monster(s, free_slots[i], type, &points[i], now);
    }
    return 1;
}

static int parse_spawn_arguments(const char* arguments, char* name,
                                 unsigned name_capacity, uint8_t* count)
{
    if (!arguments || !name || name_capacity < 2 || !count) {
        return 0;
    }
    while (*arguments == ' ' || *arguments == '\t') {
        ++arguments;
    }
    size_t length = strlen(arguments);
    while (length > 0 &&
           (arguments[length - 1] == ' ' || arguments[length - 1] == '\t')) {
        --length;
    }
    if (length == 0 || length >= name_capacity) {
        return 0;
    }
    memcpy(name, arguments, length);
    name[length] = 0;

    size_t token = length;
    while (token > 0 && name[token - 1] != ' ' && name[token - 1] != '\t') {
        --token;
    }
    int numeric = token < length;
    unsigned parsed = 0;
    for (size_t i = token; numeric && i < length; ++i) {
        if (name[i] < '0' || name[i] > '9') {
            numeric = 0;
        } else if (parsed <= (unsigned)MAX_COMMAND_MONSTERS) {
            parsed = parsed * 10u + (unsigned)(name[i] - '0');
        }
    }
    *count = 1;
    if (numeric) {
        while (token > 0 &&
               (name[token - 1] == ' ' || name[token - 1] == '\t')) {
            --token;
        }
        name[token] = 0;
        if (token == 0 || parsed == 0 || parsed > MAX_COMMAND_MONSTERS) {
            return 0;
        }
        *count = (uint8_t)parsed;
    }
    return 1;
}

static int teleport_player(GameSession* s, int nx, int ny, int nz)
{
    if (nx < 0 || nx > 65535 || ny < 0 || ny > 65535 || nz < 0 || nz > 15 ||
        !tile_is_walkable(s->world, nx, ny, nz) ||
        !tile_can_show_creature(s->world, nx, ny, nz) ||
        tile_has_creature(s->world, nx, ny, nz)) {
        return 0;
    }

    int ox = s->x;
    int oy = s->y;
    int oz = s->z;
    int old_stack = player_stack_position(s, ox, oy, oz);
    if (old_stack < 0) {
        return 0;
    }

    s->x = (uint16_t)nx;
    s->y = (uint16_t)ny;
    s->z = (uint8_t)nz;
    s->walk_count = 0;
    s->next_step_ms = net_now_ms();

    NetMsgWriter self;
    out_begin(&self);
    nmw_u8(&self, SERVER_TILE_THING_REMOVE);
    add_position(&self, ox, oy, oz);
    nmw_u8(&self, (uint8_t)old_stack);
    nmw_u8(&self, SERVER_MAP);
    add_position(&self, nx, ny, nz);
    add_map(&self, s, nx - 8, ny - 6, nz, VIEWPORT_WIDTH, VIEWPORT_HEIGHT);
    if (!out_send(s, &self)) {
        broadcast_tile_refresh(s->world, ox, oy, oz, s);
        broadcast_tile_refresh(s->world, nx, ny, nz, s);
        return 1;
    }

    for (int i = 0; i < s->world->session_count; ++i) {
        GameSession* viewer = &s->world->sessions[i];
        if (viewer == s || !viewer->active || !viewer->logged_in) {
            continue;
        }
        int saw_old = position_visible(viewer, ox, oy, oz);
        int sees_new = position_visible(viewer, nx, ny, nz);
        if (!saw_old && !sees_new) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        if (saw_old) {
            nmw_u8(&w, SERVER_TILE_THING_REMOVE);
            add_position(&w, ox, oy, oz);
            nmw_u8(&w, (uint8_t)old_stack);
        }
        if (sees_new) {
            nmw_u8(&w, SERVER_TILE_ITEM_ADD);
            add_position(&w, nx, ny, nz);
            add_creature(&w, viewer, s);
        }
        out_send(viewer, &w);
    }
    sync_container_windows(s, 0);
    return 1;
}

static int handle_slash_command(GameSession* s, const char* text)
{
    char extra;
    if (strcmp(text, "/fx") == 0) {
        send_sample_effects(s);
        return 1;
    }
    if (strcmp(text, "/fx all") == 0) {
        send_all_effects(s);
        return 1;
    }
    unsigned effect;
    if (strncmp(text, "/fx", 3) == 0) {
        if (sscanf(text, "/fx %u %c", &effect, &extra) == 1 &&
            effect < EFFECT_COUNT) {
            broadcast_magic_effect(s, s->x, s->y, s->z, (uint8_t)effect);
        } else {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: /fx [all|0-24]");
        }
        return 1;
    }
    if (strncmp(text, "/spawn", 6) == 0 &&
        (text[6] == 0 || text[6] == ' ' || text[6] == '\t')) {
        char name[64];
        uint8_t count = 1;
        if (!parse_spawn_arguments(text + 6, name, sizeof(name), &count)) {
            send_text(s, MESSAGE_EVENT_DEFAULT,
                      "Usage: /spawn monster name [1-16]");
            return 1;
        }
        const MonsterDefinition* type = monster_catalog_find_name(name);
        if (!type && (strcmp(name, "rat") == 0 || strcmp(name, "Rat") == 0)) {
            type = monster_catalog_fallback();
        }
        if (!type) {
            char error[192];
            snprintf(error, sizeof(error), "Cannot spawn monster: %s",
                     monster_catalog_last_error());
            error[sizeof(error) - 1] = 0;
            send_text(s, MESSAGE_EVENT_DEFAULT, error);
        } else if (!spawn_monsters(s, type, count, net_now_ms())) {
            send_text(s, MESSAGE_EVENT_DEFAULT,
                      "There is not enough room to spawn all requested monsters.");
        }
        return 1;
    }
    if (strcmp(text, "/coord") == 0 || strcmp(text, "/pos") == 0) {
        char msg[64];
        snprintf(msg, sizeof(msg), "Position: %u, %u, %u",
                 (unsigned)s->x, (unsigned)s->y, (unsigned)s->z);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncmp(text, "/tp", 3) == 0 || strncmp(text, "/tele", 5) == 0) {
        int x, y, z;
        const char* args = strchr(text, ' ');
        if (args && sscanf(args, " %d %d %d %c", &x, &y, &z, &extra) == 3) {
            if (!teleport_player(s, x, y, z)) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
            }
        } else {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: /tp x y z (or /tele x y z)");
        }
        return 1;
    }
    if (strncmp(text, "/speed", 6) == 0 &&
        (text[6] == 0 || text[6] == ' ' || text[6] == '\t')) {
        const char* args = text + 6;
        while (*args == ' ' || *args == '\t') {
            args++;
        }
        unsigned mult = 1;
        if (*args != 0) {
            if (sscanf(args, "%u %c", &mult, &extra) != 1 || mult == 0 || mult > 50) {
                send_text(s, MESSAGE_EVENT_DEFAULT,
                          "Usage: /speed [1-50] (e.g. /speed 1 for normal, /speed 10 for 10x)");
                return 1;
            }
        }
        s->speed = (uint16_t)(PLAYER_SPEED * mult);
        broadcast_speed(s);
        char msg[80];
        snprintf(msg, sizeof(msg), "Speed multiplier set to %ux (%u speed).",
                 mult, (unsigned)s->speed);
        msg[sizeof(msg) - 1] = 0;
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    return text[0] == '/';
}

static int handle_effect_command(GameSession* s, const char* text)
{
    if (strcmp(text, "!effects") == 0) {
        printf("[%s] %s runs the sample effects test\n", s->peer_ip, s->name);
        send_sample_effects(s);
        return 1;
    }
    if (strcmp(text, "!effects all") == 0) {
        printf("[%s] %s runs the full effects test\n", s->peer_ip, s->name);
        send_all_effects(s);
        return 1;
    }
    if (strncmp(text, "!effect", 7) == 0) {
        unsigned effect;
        char extra;
        if (sscanf(text, "!effect %u %c", &effect, &extra) == 1 && effect < EFFECT_COUNT) {
            printf("[%s] %s tests effect %u\n", s->peer_ip, s->name, effect);
            send_one_effect(s, (uint8_t)effect);
        } else {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: !effect 0-24");
        }
        return 1;
    }
    return 0;
}

static int handle_debug_command(GameSession* s, const char* text)
{
    unsigned amount;
    char extra;
    if (sscanf(text, "!hurt %u %c", &amount, &extra) == 1 && amount > 0) {
        uint16_t before = s->health;
        apply_player_damage(s, amount, net_now_ms());
        unsigned applied = before < amount ? before : amount;
        printf("[%s] %s takes %u test damage\n", s->peer_ip, s->name, applied);
        return 1;
    }
    return 0;
}

static int handle_spell(GameSession* s, const char* text, uint32_t now)
{
    const SpellDefinition* spell = spell_find(text);
    if (!spell) {
        return 0;
    }
    if ((int32_t)(now - s->next_spell_ms) < 0) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You are exhausted.");
        if (s->active && s->logged_in) {
            broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_PUFF);
        }
        return 1;
    }
    if (s->mana < spell->mana_cost) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You do not have enough mana.");
        if (s->active && s->logged_in) {
            broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_PUFF);
        }
        return 1;
    }

    s->mana = (uint16_t)(s->mana - spell->mana_cost);
    s->next_spell_ms = now + SPELL_EXHAUSTION_MS;

    if (spell->kind == SPELL_LIGHT) {
        s->spell_light_level = spell->light_level;
        s->spell_light_color = spell->light_color;
        s->light_step_ms = spell->duration_ms / spell->light_level;
        s->next_light_tick_ms = now + s->light_step_ms;
        broadcast_magic_effect(s, s->x, s->y, s->z, spell->effect);
        if (!s->active || !s->logged_in) {
            return 1;
        }
        refresh_player_light(s);
    } else if (spell->kind == SPELL_HEAL) {
        unsigned health = (unsigned)s->health + spell->power;
        uint16_t healed = (uint16_t)(health < s->max_health ? health : s->max_health);
        if (healed != s->health) {
            s->health = healed;
            broadcast_health(s);
            if (!s->active || !s->logged_in) {
                return 1;
            }
        }
        broadcast_magic_effect(s, s->x, s->y, s->z, spell->effect);
    } else if (spell->kind == SPELL_DIRECTION_EFFECT) {
        int dx, dy;
        direction_delta(s->dir, &dx, &dy);
        broadcast_magic_effect(s, s->x + dx, s->y + dy, s->z, spell->effect);
    }

    if (!s->active || !s->logged_in) {
        return 1;
    }
    send_spatial_speech(s, TALKTYPE_SAY, spell->words);
    if (!s->active || !s->logged_in) {
        return 1;
    }
    send_stats(s);
    printf("[%s] %s casts %s (%u mana)\n", s->peer_ip, s->name,
           spell->words, (unsigned)spell->mana_cost);
    return 1;
}

static void handle_say(GameSession* s, NetMsgReader* r)
{
    uint8_t type = nmr_u8(r);
    if (type == TALKTYPE_PRIVATE || type == TALKTYPE_PRIVATE_RED || type == TALKTYPE_RVR_ANSWER) {
        char receiver[64];
        nmr_string(r, receiver, sizeof(receiver));
    } else if (type == TALKTYPE_CHANNEL_Y || type == TALKTYPE_CHANNEL_R1 || type == TALKTYPE_CHANNEL_R2) {
        nmr_u16(r);                         /* channel id */
    }
    char text[256];
    int text_len = nmr_string(r, text, sizeof(text));
    if (r->error || text_len <= 0 || text_len > 255 || strchr(text, '\n') || strchr(text, '\r')) {
        return;
    }

    if (type != TALKTYPE_SAY && type != TALKTYPE_WHISPER && type != TALKTYPE_YELL) {
        printf("[%s] unsupported talk type 0x%02X ignored\n", s->peer_ip, (unsigned)type);
        return;
    }

    if (type == TALKTYPE_SAY) {
        if (handle_slash_command(s, text) ||
            handle_effect_command(s, text) || handle_debug_command(s, text) ||
            handle_spell(s, text, net_now_ms())) {
            return;
        }
    }

    if (type == TALKTYPE_YELL) {
        uppercase_ascii(text);
    }

    printf("[%s] %s %s: %s\n", s->peer_ip, s->name, talk_type_name(type), text);
    send_spatial_speech(s, type, text);
    if (type == TALKTYPE_SAY && s->active && s->logged_in) {
        handle_npc_speech(s, text, net_now_ms());
    }
}

/* ---- inventory and containers --------------------------------------------- */

static int floor_position_in_reach(const GameSession* s,
                                   uint16_t x, uint16_t y, uint8_t z)
{
    int dx = x > s->x ? x - s->x : s->x - x;
    int dy = y > s->y ? y - s->y : s->y - y;
    return z == s->z && dx <= 1 && dy <= 1;
}

static uint8_t accessible_floor_container_roots(const GameSession* s,
                                                uint8_t* roots,
                                                uint8_t capacity)
{
    uint8_t count = 0;
    for (int i = 0; i < s->world->floor_count && count < capacity; ++i) {
        const FloorItem* floor = &s->world->floor_items[i];
        if (inventory_item_is_container(&floor->item) &&
            floor_position_in_reach(s, floor->x, floor->y, floor->z)) {
            roots[count++] = floor->item.container;
        }
    }
    return count;
}

static int append_container_window_sync(GameSession* s, NetMsgWriter* w,
                                        int refresh)
{
    uint8_t roots[FLOOR_ITEM_CAPACITY];
    uint8_t count = accessible_floor_container_roots(
        s, roots, (uint8_t)sizeof(roots));
    return inventory_revalidate_windows(&s->inventory, w, roots, count,
                                        refresh);
}

static void sync_container_windows(GameSession* s, int refresh)
{
    if (!s->active || !s->logged_in) {
        return;
    }
    NetMsgWriter w;
    out_begin(&w);
    if (append_container_window_sync(s, &w, refresh) > 0) {
        out_send(s, &w);
    }
}

static void broadcast_world_container_windows(GameWorld* world,
                                              const GameSession* exclude)
{
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (viewer != exclude) {
            sync_container_windows(viewer, 1);
        }
    }
}

static int floor_can_add(const GameSession* s, int x, int y, int z,
                         const InventoryItem* item, const WorldMapTile* tile,
                         int releases_floor_slot)
{
    const GameWorld* world = s->world;
    int visible_prefix = 0;
    for (int i = 0; i < tile->count; ++i) {
        if (tile->items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE) {
            ++visible_prefix;
        }
    }
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        const Monster* monster = &world->monsters[i];
        if (monster->active && monster->x == x && monster->y == y &&
            monster->z == z) {
            ++visible_prefix;
        }
    }
    for (int i = 0; i < world->npc_count; ++i) {
        const Npc* npc = &world->npcs[i];
        if (npc->active && npc->x == x && npc->y == y && npc->z == z) {
            ++visible_prefix;
        }
    }
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* player = &world->sessions[i];
        if (player->logged_in && player->x == x && player->y == y &&
            player->z == z) {
            ++visible_prefix;
        }
    }
    if (visible_prefix >= WORLD_MAP_TILE_ITEMS) {
        return 0;
    }
    if (!inventory_item_is_stackable(item)) {
        return world->floor_count < FLOOR_ITEM_CAPACITY || releases_floor_slot;
    }

    unsigned free_count = 0;
    for (int i = world->floor_count - 1; i >= 0; --i) {
        const FloorItem* floor = &world->floor_items[i];
        if (floor_item_at(floor, x, y, z) &&
            floor->item.type == item->type && floor->item.subtype < 100) {
            free_count += 100u - floor->item.subtype;
        }
    }
    return free_count >= item->subtype ||
           world->floor_count < FLOOR_ITEM_CAPACITY || releases_floor_slot;
}

static int floor_add(GameWorld* world, int x, int y, int z,
                     InventoryItem item)
{
    if (inventory_item_is_stackable(&item)) {
        for (int i = world->floor_count - 1; i >= 0 && item.subtype > 0; --i) {
            FloorItem* floor = &world->floor_items[i];
            if (!floor_item_at(floor, x, y, z) ||
                floor->item.type != item.type || floor->item.subtype >= 100) {
                continue;
            }
            uint8_t free_count = (uint8_t)(100 - floor->item.subtype);
            uint8_t merged = item.subtype < free_count ? item.subtype : free_count;
            floor->item.subtype = (uint8_t)(floor->item.subtype + merged);
            item.subtype = (uint8_t)(item.subtype - merged);
        }
        if (item.subtype == 0) {
            return 1;
        }
    }

    if (world->floor_count >= FLOOR_ITEM_CAPACITY) {
        return 0;
    }

    FloorItem* floor = &world->floor_items[world->floor_count++];
    floor->x = (uint16_t)x;
    floor->y = (uint16_t)y;
    floor->z = (uint8_t)z;
    floor->item = item;
    return 1;
}

static int world_item_resolve(const GameSession* s, int x, int y, int z,
                              uint8_t stackpos, uint16_t sprite_id,
                              uint8_t* item_index, WorldMapItem* item);
static int transform_world_item(GameWorld* world, int x, int y, int z,
                                uint8_t item_index, uint16_t from_id,
                                uint16_t to_id, uint32_t now);

/* Resolve one mutable floor-overlay item from the canonical client stack. */
static int floor_resolve(const GameSession* s, int x, int y, int z,
                         uint8_t stackpos, uint16_t sprite_id)
{
    WorldMapTile tile;
    if (!get_tile(s->world, x, y, z, &tile)) {
        return -1;
    }
    TileThing things[WORLD_MAP_TILE_ITEMS];
    int count = compose_tile(s->world, x, y, z, &tile, things);
    if (stackpos >= count || things[stackpos].kind != TILE_THING_FLOOR) {
        return -1;
    }
    int index = things[stackpos].index;
    return inventory_client_id(&s->world->floor_items[index].item) == sprite_id
        ? index : -1;
}

static void floor_remove_world(GameWorld* world, int index)
{
    if (index < 0 || index >= world->floor_count) {
        return;
    }
    for (int i = index; i + 1 < world->floor_count; ++i) {
        world->floor_items[i] = world->floor_items[i + 1];
    }
    --world->floor_count;
    memset(&world->floor_items[world->floor_count], 0,
           sizeof(world->floor_items[0]));
}

static void floor_remove(GameSession* s, int index)
{
    floor_remove_world(s->world, index);
}

struct GroundItemSource {
    int floor_index;      /* >= 0 for dynamic floor_items */
    int world_item_index; /* >= 0 for static world_map items */
    InventoryItem item;
};

static int resolve_ground_source(const GameSession* s, int x, int y, int z,
                                 uint8_t stackpos, uint16_t sprite_id,
                                 GroundItemSource* out)
{
    out->floor_index = floor_resolve(s, x, y, z, stackpos, sprite_id);
    if (out->floor_index >= 0) {
        out->world_item_index = -1;
        out->item = s->world->floor_items[out->floor_index].item;
        return 1;
    }
    uint8_t map_idx = 0;
    WorldMapItem map_item;
    if (world_item_resolve(s, x, y, z, stackpos, sprite_id, &map_idx, &map_item)) {
        out->floor_index = -1;
        out->world_item_index = (int)map_idx;
        out->item.type = map_item.id;
        out->item.subtype = map_item.subtype;
        out->item.container = INVENTORY_NO_CONTAINER;
        out->item.expires_at_ms = 0;
        return 1;
    }
    return 0;
}

static void remove_ground_source(GameSession* s, const GroundItemSource* src,
                                 int x, int y, int z, uint8_t count, uint32_t now)
{
    if (src->floor_index >= 0) {
        FloorItem* source = &s->world->floor_items[src->floor_index];
        if (inventory_item_is_stackable(&src->item) && source->item.subtype > count) {
            source->item.subtype = (uint8_t)(source->item.subtype - count);
        } else {
            floor_remove(s, src->floor_index);
        }
    } else if (src->world_item_index >= 0) {
        if (inventory_item_is_stackable(&src->item) && src->item.subtype > count) {
            world_map_set_subtype(x, y, z, (uint8_t)src->world_item_index,
                                  (uint8_t)(src->item.subtype - count));
        } else {
            world_map_remove_item(x, y, z, (uint8_t)src->world_item_index);
            transform_world_item(s->world, x, y, z, (uint8_t)src->world_item_index,
                                 src->item.type, 0, now);
        }
    }
}


static void consider_item_decay(uint32_t candidate, uint32_t* earliest)
{
    if (candidate != 0 &&
        (*earliest == 0 || (int32_t)(candidate - *earliest) < 0)) {
        *earliest = candidate;
    }
}

static void recompute_item_decay_deadline(GameWorld* world)
{
    uint32_t earliest = inventory_store_next_decay(&world->inventory_store);
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* player = &world->sessions[i];
        if (!player->inventory_ready) {
            continue;
        }
        for (int slot = INVENTORY_FIRST_SLOT;
             slot <= INVENTORY_LAST_SLOT; ++slot) {
            consider_item_decay(inventory_item_decay_deadline(
                                    &player->inventory.slots[slot]),
                                &earliest);
        }
    }
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        const CharacterRuntimeState* character = &world->characters[i];
        if (!character->inventory_ready) {
            continue;
        }
        for (int slot = INVENTORY_FIRST_SLOT;
             slot <= INVENTORY_LAST_SLOT; ++slot) {
            consider_item_decay(inventory_item_decay_deadline(
                                    &character->inventory.slots[slot]),
                                &earliest);
        }
    }
    for (int i = 0; i < world->floor_count; ++i) {
        consider_item_decay(inventory_item_decay_deadline(
                                &world->floor_items[i].item),
                            &earliest);
    }
    world->next_item_decay_ms = earliest;
}

struct DecayTileRefresh {
    uint16_t x;
    uint16_t y;
    uint8_t z;
};

static void remember_decay_tile(DecayTileRefresh* tiles, uint8_t* count,
                                int x, int y, int z)
{
    for (uint8_t i = 0; i < *count; ++i) {
        if (tiles[i].x == x && tiles[i].y == y && tiles[i].z == z) {
            return;
        }
    }
    if (*count < ITEM_DECAY_BATCH) {
        DecayTileRefresh* tile = &tiles[(*count)++];
        tile->x = (uint16_t)x;
        tile->y = (uint16_t)y;
        tile->z = (uint8_t)z;
    }
}

static void broadcast_decay_tiles(GameWorld* world,
                                  const DecayTileRefresh* tiles,
                                  uint8_t count)
{
    /* Eight complete tile descriptions remain comfortably below the fixed
     * 16 KiB packet buffer. */
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !viewer->logged_in) {
            continue;
        }
        NetMsgWriter w;
        uint8_t batch_count = 0;
        out_begin(&w);
        for (uint8_t tile_index = 0; tile_index < count; ++tile_index) {
            const DecayTileRefresh* tile = &tiles[tile_index];
            if (!position_visible(viewer, tile->x, tile->y, tile->z)) {
                continue;
            }
            add_tile_refresh(&w, viewer, tile->x, tile->y, tile->z);
            ++batch_count;
            if (batch_count == ITEM_DECAY_BATCH) {
                if (!out_send(viewer, &w)) {
                    break;
                }
                out_begin(&w);
                batch_count = 0;
            }
        }
        if (viewer->active && batch_count > 0) {
            out_send(viewer, &w);
        }
    }
}

static void process_item_decay(GameWorld* world, uint32_t now)
{
    if (!world->next_item_decay_ms ||
        (int32_t)(now - world->next_item_decay_ms) < 0) {
        return;
    }

    int container_changed =
        inventory_decay_store(&world->inventory_store, now) != 0;
    int any_changed = container_changed;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* player = &world->sessions[i];
        int inventory_changed = 0;
        if (!player->inventory_ready) {
            continue;
        }
        for (int slot = INVENTORY_FIRST_SLOT;
             slot <= INVENTORY_LAST_SLOT; ++slot) {
            if (inventory_decay_item(&world->inventory_store,
                                     &player->inventory.slots[slot], now) !=
                INVENTORY_DECAY_NONE) {
                inventory_changed = 1;
                any_changed = 1;
            }
        }
        /* A store mutation may be inside this player's open backpack even
         * when no equipment root changed. The full bounded state refreshes
         * owned windows; the world-window pass below then closes stale
         * handles and refreshes accessible floor containers. */
        if ((inventory_changed || container_changed) &&
            player->active && player->logged_in) {
            NetMsgWriter w;
            out_begin(&w);
            inventory_write_state(&player->inventory, &w);
            add_stats(&w, player);
            out_send(player, &w);
            refresh_player_light(player);
        }
    }
    for (int i = 0; i < ACCOUNT_COUNT; ++i) {
        CharacterRuntimeState* character = &world->characters[i];
        if (!character->inventory_ready) {
            continue;
        }
        for (int slot = INVENTORY_FIRST_SLOT;
             slot <= INVENTORY_LAST_SLOT; ++slot) {
            if (inventory_decay_item(&world->inventory_store,
                                     &character->inventory.slots[slot], now) !=
                INVENTORY_DECAY_NONE) {
                any_changed = 1;
            }
        }
    }

    DecayTileRefresh changed_tiles[ITEM_DECAY_BATCH];
    uint8_t changed_tile_count = 0;
    uint8_t floor_changes = 0;
    int index = 0;
    while (index < world->floor_count && floor_changes < ITEM_DECAY_BATCH) {
        FloorItem* floor = &world->floor_items[index];
        int x = floor->x;
        int y = floor->y;
        int z = floor->z;
        int result = inventory_decay_item(&world->inventory_store,
                                          &floor->item, now);
        if (result == INVENTORY_DECAY_REMOVED) {
            floor_remove_world(world, index);
            remember_decay_tile(changed_tiles, &changed_tile_count, x, y, z);
            any_changed = 1;
            ++floor_changes;
            continue;
        }
        if (result == INVENTORY_DECAY_TRANSFORMED) {
            remember_decay_tile(changed_tiles, &changed_tile_count, x, y, z);
            any_changed = 1;
            ++floor_changes;
        }
        ++index;
    }

    broadcast_decay_tiles(world, changed_tiles, changed_tile_count);
    if (any_changed) {
        broadcast_world_container_windows(world, 0);
    }
    recompute_item_decay_deadline(world);
}

static void add_not_possible(NetMsgWriter* w)
{
    nmw_u8(w, SERVER_TEXT_MESSAGE);
    nmw_u8(w, MESSAGE_EVENT_DEFAULT);
    nmw_string(w, "Sorry, not possible.");
}

static void add_move_failure(NetMsgWriter* w, const char* text)
{
    nmw_u8(w, SERVER_TEXT_MESSAGE);
    nmw_u8(w, MESSAGE_FAILURE);
    nmw_string(w, text);
}

static void reject_inventory_move(GameSession* s, const char* text)
{
    NetMsgWriter w;
    out_begin(&w);
    inventory_write_state(&s->inventory, &w);
    add_move_failure(&w, text);
    out_send(s, &w);
}

static void reject_floor_move(GameSession* s, int x, int y, int z)
{
    NetMsgWriter w;
    out_begin(&w);
    inventory_write_state(&s->inventory, &w);
    add_tile_refresh(&w, s, x, y, z);
    add_not_possible(&w);
    out_send(s, &w);
}

static void handle_move_thing(GameSession* s, NetMsgReader* r)
{
    uint16_t from_x = nmr_u16(r);
    uint16_t from_y = nmr_u16(r);
    uint8_t from_z = nmr_u8(r);
    uint16_t sprite_id = nmr_u16(r);
    uint8_t from_stackpos = nmr_u8(r);
    uint16_t to_x = nmr_u16(r);
    uint16_t to_y = nmr_u16(r);
    uint8_t to_z = nmr_u8(r);
    uint8_t count = nmr_u8(r);
    if (r->error) {
        return;
    }

    sync_container_windows(s, 0);
    if (!s->active || !s->logged_in) {
        return;
    }

    int from_inventory = from_x == 0xFFFF;
    int to_inventory = to_x == 0xFFFF;

    if (from_inventory && to_inventory) {
        int from_owned = inventory_position_is_owned(&s->inventory,
                                                      from_x, from_y);
        int to_owned = inventory_position_is_owned(&s->inventory,
                                                    to_x, to_y);
        int crosses_ownership = from_owned >= 0 && to_owned >= 0 &&
                                from_owned != to_owned;
        if (crosses_ownership) {
            uint32_t added = 0;
            uint32_t removed = 0;
            const InventoryItem* source = inventory_find(
                &s->inventory, from_x, from_y, from_z);
            if (!source ||
                !inventory_move_weight_change(
                    &s->inventory, from_x, from_y, from_z, sprite_id,
                    from_stackpos, to_x, to_y, to_z, count,
                    &added, &removed)) {
                reject_inventory_move(s, "Sorry, not possible.");
                return;
            }
            if (!from_owned &&
                !world_map_item_is_takeable(source->type)) {
                reject_inventory_move(s, "You cannot take this object.");
                return;
            }
            if (!from_owned) {
                uint32_t carried = inventory_total_weight(&s->inventory);
                uint32_t remaining_carried = removed < carried
                    ? carried - removed : 0u;
                uint32_t maximum = player_capacity_hundredths(s);
                if (remaining_carried > maximum ||
                    added > maximum - remaining_carried) {
                    reject_inventory_move(s, "This object is too heavy.");
                    return;
                }
            }
        }

        NetMsgWriter w;
        out_begin(&w);
        int result = inventory_move(&s->inventory, &w,
                                    from_x, from_y, from_z, sprite_id, from_stackpos,
                                    to_x, to_y, to_z, count);
        if (result != 0) {
            if (result < 0) {
                add_not_possible(&w);
            } else {
                if (crosses_ownership) {
                    add_stats(&w, s);
                }
                append_container_window_sync(s, &w, 0);
            }
            printf("[%s] %s %s inventory item %u\n", s->peer_ip, s->name,
                   result > 0 ? "moves" : "rejects move of",
                   (unsigned)sprite_id);
            out_send(s, &w);
            if (result > 0) {
                refresh_player_light(s);
                broadcast_world_container_windows(s->world, s);
            }
        }
        return;
    }

    if (from_inventory && !to_inventory) {
        WorldMapTile tile;
        const InventoryItem* source = inventory_find(&s->inventory,
                                                     from_x, from_y, from_z);
        InventoryItem moving;
        if (!source || inventory_client_id(source) != sprite_id ||
            !floor_position_in_reach(s, to_x, to_y, to_z) ||
            !get_tile(s->world, to_x, to_y, to_z, &tile)) {
            reject_floor_move(s, to_x, to_y, to_z);
            return;
        }
        moving = *source;
        if (inventory_item_is_stackable(&moving)) {
            if (count == 0) {
                reject_floor_move(s, to_x, to_y, to_z);
                return;
            }
            if (moving.subtype > count) {
                moving.subtype = count;
            }
        }
        if (!floor_can_add(s, to_x, to_y, to_z, &moving, &tile, 0)) {
            reject_floor_move(s, to_x, to_y, to_z);
            return;
        }

        NetMsgWriter w;
        out_begin(&w);
        InventoryItem taken;
        if (!inventory_take(&s->inventory, &w, from_x, from_y, from_z,
                            sprite_id, count, &taken)) {
            reject_floor_move(s, to_x, to_y, to_z);
            return;
        }
        floor_add(s->world, to_x, to_y, to_z, taken);
        add_stats(&w, s);
        add_tile_refresh(&w, s, to_x, to_y, to_z);
        append_container_window_sync(s, &w, 0);
        printf("[%s] %s drops item %u at %u,%u,%u\n", s->peer_ip, s->name,
               (unsigned)sprite_id, (unsigned)to_x, (unsigned)to_y,
               (unsigned)to_z);
        out_send(s, &w);
        refresh_player_light(s);
        /* The shared-world mutation is committed even if the actor's socket
         * dies while receiving its inventory update. */
        broadcast_tile_refresh(s->world, to_x, to_y, to_z, s);
        broadcast_world_container_windows(s->world, s);
        return;
    }

    uint32_t now = net_now_ms();

    if (!from_inventory && to_inventory &&
        floor_position_in_reach(s, from_x, from_y, from_z)) {
        GroundItemSource src;
        if (resolve_ground_source(s, from_x, from_y, from_z,
                                  from_stackpos, sprite_id, &src)) {
            InventoryItem moving = src.item;
            int destination_owned = inventory_position_is_owned(
                &s->inventory, to_x, to_y);
            if (destination_owned < 0) {
                reject_floor_move(s, from_x, from_y, from_z);
                return;
            }
            if (inventory_item_is_stackable(&moving)) {
                if (count == 0) {
                    reject_floor_move(s, from_x, from_y, from_z);
                    return;
                }
                if (moving.subtype > count) {
                    moving.subtype = count;
                }
            }
            if (destination_owned &&
                !world_map_item_is_takeable(moving.type)) {
                NetMsgWriter w;
                out_begin(&w);
                inventory_write_state(&s->inventory, &w);
                add_tile_refresh(&w, s, from_x, from_y, from_z);
                add_move_failure(&w, "You cannot take this object.");
                out_send(s, &w);
                return;
            }
            uint32_t carried = inventory_total_weight(&s->inventory);
            uint32_t incoming = inventory_item_complete_weight(
                &s->world->inventory_store, &moving, 0);
            uint32_t maximum = player_capacity_hundredths(s);
            if (destination_owned &&
                (carried > maximum || incoming > maximum - carried)) {
                NetMsgWriter w;
                out_begin(&w);
                inventory_write_state(&s->inventory, &w);
                add_tile_refresh(&w, s, from_x, from_y, from_z);
                add_move_failure(&w, "This object is too heavy.");
                out_send(s, &w);
                return;
            }

            NetMsgWriter w;
            out_begin(&w);
            if (inventory_put(&s->inventory, to_x, to_y, to_z, &moving)) {
                remove_ground_source(s, &src, from_x, from_y, from_z, moving.subtype, now);
                /* The floor root is gone before its anchored windows are
                 * validated, so the client never receives a stale OPEN just
                 * before the matching CLOSE. */
                append_container_window_sync(s, &w, 0);
                inventory_write_state(&s->inventory, &w);
                if (destination_owned) {
                    add_stats(&w, s);
                }
                add_tile_refresh(&w, s, from_x, from_y, from_z);
                printf("[%s] %s picks up item %u from %u,%u,%u\n",
                       s->peer_ip, s->name, (unsigned)sprite_id,
                       (unsigned)from_x, (unsigned)from_y, (unsigned)from_z);
                out_send(s, &w);
                refresh_player_light(s);
                broadcast_tile_refresh(s->world, from_x, from_y, from_z, s);
                broadcast_world_container_windows(s->world, s);
                return;
            }
        }
    }

    if (!from_inventory && !to_inventory &&
        floor_position_in_reach(s, from_x, from_y, from_z) &&
        floor_position_in_reach(s, to_x, to_y, to_z) &&
        (from_x != to_x || from_y != to_y || from_z != to_z)) {
        WorldMapTile destination_tile;
        GroundItemSource src;
        if (resolve_ground_source(s, from_x, from_y, from_z,
                                  from_stackpos, sprite_id, &src) &&
            get_tile(s->world, to_x, to_y, to_z, &destination_tile)) {
            InventoryItem moving = src.item;
            int removes_source = 1;
            if (inventory_item_is_stackable(&moving)) {
                if (count == 0) {
                    reject_floor_move(s, from_x, from_y, from_z);
                    return;
                }
                if (moving.subtype > count) {
                    moving.subtype = count;
                    removes_source = 0;
                }
            }
            if (!floor_can_add(s, to_x, to_y, to_z, &moving,
                               &destination_tile, removes_source)) {
                reject_floor_move(s, from_x, from_y, from_z);
                return;
            }

            NetMsgWriter w;
            out_begin(&w);
            remove_ground_source(s, &src, from_x, from_y, from_z, moving.subtype, now);
            floor_add(s->world, to_x, to_y, to_z, moving);
            add_tile_refresh(&w, s, from_x, from_y, from_z);
            add_tile_refresh(&w, s, to_x, to_y, to_z);
            append_container_window_sync(s, &w, 0);
            printf("[%s] %s moves floor item %u from %u,%u,%u to %u,%u,%u\n",
                   s->peer_ip, s->name, (unsigned)sprite_id,
                   (unsigned)from_x, (unsigned)from_y, (unsigned)from_z,
                   (unsigned)to_x, (unsigned)to_y, (unsigned)to_z);
            out_send(s, &w);
            broadcast_tile_refresh(s->world, from_x, from_y, from_z, s);
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, s);
            broadcast_world_container_windows(s->world, s);
            return;
        }
    }

    reject_floor_move(s, from_inventory ? to_x : from_x,
                      from_inventory ? to_y : from_y,
                      from_inventory ? to_z : from_z);
}

static int world_item_resolve(const GameSession* s, int x, int y, int z,
                              uint8_t stackpos, uint16_t sprite_id,
                              uint8_t* item_index, WorldMapItem* item)
{
    WorldMapTile tile;
    if (!get_tile(s->world, x, y, z, &tile)) {
        return 0;
    }
    TileThing things[WORLD_MAP_TILE_ITEMS];
    int count = compose_tile(s->world, x, y, z, &tile, things);
    if (stackpos >= count || things[stackpos].kind != TILE_THING_WORLD) {
        return 0;
    }
    uint8_t index = things[stackpos].index;
    if (tile.items[index].id != sprite_id) {
        return 0;
    }
    if (item_index) {
        *item_index = index;
    }
    if (item) {
        *item = tile.items[index];
    }
    return 1;
}

static WorldItemChange* find_world_item_change(GameWorld* world,
                                                int x, int y, int z,
                                                uint8_t item_index)
{
    for (int i = 0; i < WORLD_ITEM_CHANGE_CAPACITY; ++i) {
        WorldItemChange* change = &world->item_changes[i];
        if (change->active && change->x == x && change->y == y &&
            change->z == z && change->item_index == item_index) {
            return change;
        }
    }
    return 0;
}

static uint32_t world_item_change_deadline(uint32_t now, uint32_t seconds)
{
    if (seconds == 0) {
        return 0;
    }
    const uint32_t maximum_seconds = 0x7FFFFFFFu / 1000u;
    if (seconds > maximum_seconds) {
        seconds = maximum_seconds;
    }
    uint32_t deadline = now + seconds * 1000u;
    return deadline != 0 ? deadline : 1u;
}

static int transform_world_item(GameWorld* world, int x, int y, int z,
                                uint8_t item_index, uint16_t from_id,
                                uint16_t to_id, uint32_t now)
{
    WorldItemChange* change = find_world_item_change(world, x, y, z,
                                                      item_index);
    if (change && to_id == change->original_id &&
        world_map_total_expire_time(to_id) == 0) {
        memset(change, 0, sizeof(*change));
        return 1;
    }
    if (!change) {
        for (int i = 0; i < WORLD_ITEM_CHANGE_CAPACITY; ++i) {
            if (!world->item_changes[i].active) {
                change = &world->item_changes[i];
                memset(change, 0, sizeof(*change));
                change->active = 1;
                change->x = (uint16_t)x;
                change->y = (uint16_t)y;
                change->z = (uint8_t)z;
                change->item_index = item_index;
                change->original_id = from_id;
                break;
            }
        }
    }
    if (!change) {
        return 0;
    }
    change->current_id = to_id;
    change->expires_at_ms = world_item_change_deadline(
        now, world_map_total_expire_time(to_id));
    return 1;
}

/* The paired rat-bridge levers below are transcribed from the original
 * moveuse.dat "Rookgaard Rat Bridge" rules.  Keep the runtime representation
 * tiny: six entries in the existing fixed overlay are enough for the two
 * levers, two bridge grounds and two decorative clips. */
struct StaticMapTransform {
    uint16_t x;
    uint16_t y;
    uint8_t z;
    uint8_t item_index;
    uint16_t original_id;
    uint16_t from_id;
    uint16_t to_id;
};

static const StaticMapTransform ROOKGAARD_RAT_BRIDGE_OPEN[] = {
    {32104, 32204, 8, 1, 2772, 2772, 2773},
    {32098, 32204, 8, 1, 2772, 2772, 2773},
    {32100, 32205, 8, 0,  622,  622, 1771},
    {32101, 32205, 8, 0,  622,  622, 1771},
    {32100, 32205, 8, 1, 4788, 4788,    0},
    {32101, 32205, 8, 1, 4786, 4786,    0}
};

static const StaticMapTransform ROOKGAARD_RAT_BRIDGE_CLOSE[] = {
    {32104, 32204, 8, 1, 2772, 2773, 2772},
    {32098, 32204, 8, 1, 2772, 2773, 2772},
    {32100, 32205, 8, 0,  622, 1771,  622},
    {32101, 32205, 8, 0,  622, 1771,  622},
    {32100, 32205, 8, 1, 4788,    0, 4788},
    {32101, 32205, 8, 1, 4786,    0, 4786}
};

#define ROOKGAARD_RAT_BRIDGE_TRANSFORMS 6
#define ROOKGAARD_RAT_BRIDGE_Z          8
#define ROOKGAARD_RAT_BRIDGE_Y          32205
#define ROOKGAARD_RAT_BRIDGE_FIRST_X    32100
#define ROOKGAARD_RAT_BRIDGE_LAST_X     32101
#define ROOKGAARD_RAT_BRIDGE_SAFE_X     32102

/* Reserve every required overlay entry before changing any state. This makes
 * a bridge toggle all-or-nothing even when the bounded overlay is full. */
static int reserve_static_map_transforms(
    GameWorld* world, const StaticMapTransform* transforms, int count,
    WorldItemChange* reserved[ROOKGAARD_RAT_BRIDGE_TRANSFORMS])
{
    uint8_t claimed[WORLD_ITEM_CHANGE_CAPACITY];
    memset(claimed, 0, sizeof(claimed));

    for (int op = 0; op < count; ++op) {
        const StaticMapTransform* transform = &transforms[op];
        WorldMapTile original;
        WorldMapTile current;
        if (!world_map_get_tile(transform->x, transform->y, transform->z,
                                &original) ||
            transform->item_index >= original.count ||
            original.items[transform->item_index].id != transform->original_id ||
            !get_tile(world, transform->x, transform->y, transform->z,
                      &current) ||
            transform->item_index >= current.count ||
            current.items[transform->item_index].id != transform->from_id) {
            return 0;
        }

        WorldItemChange* change = find_world_item_change(
            world, transform->x, transform->y, transform->z,
            transform->item_index);
        if (change) {
            int slot = (int)(change - world->item_changes);
            if (slot < 0 || slot >= WORLD_ITEM_CHANGE_CAPACITY ||
                claimed[slot] || change->original_id != transform->original_id) {
                return 0;
            }
            claimed[slot] = 1;
            reserved[op] = change;
            continue;
        }

        if (transform->to_id == transform->original_id) {
            /* Returning to the original object without an overlay is already
             * a no-op. This is not expected for the bridge, but is safe. */
            reserved[op] = 0;
            continue;
        }

        reserved[op] = 0;
        for (int slot = 0; slot < WORLD_ITEM_CHANGE_CAPACITY; ++slot) {
            if (!world->item_changes[slot].active && !claimed[slot]) {
                claimed[slot] = 1;
                reserved[op] = &world->item_changes[slot];
                break;
            }
        }
        if (!reserved[op]) {
            return 0;
        }
    }
    return 1;
}

static void apply_static_map_transforms(
    const StaticMapTransform* transforms, int count,
    WorldItemChange* reserved[ROOKGAARD_RAT_BRIDGE_TRANSFORMS], uint32_t now)
{
    for (int op = 0; op < count; ++op) {
        const StaticMapTransform* transform = &transforms[op];
        WorldItemChange* change = reserved[op];
        if (transform->to_id == transform->original_id) {
            if (change) {
                memset(change, 0, sizeof(*change));
            }
            continue;
        }

        if (!change->active) {
            memset(change, 0, sizeof(*change));
            change->active = 1;
            change->x = transform->x;
            change->y = transform->y;
            change->z = transform->z;
            change->item_index = transform->item_index;
            change->original_id = transform->original_id;
        }
        change->current_id = transform->to_id;
        change->expires_at_ms = world_item_change_deadline(
            now, world_map_total_expire_time(transform->to_id));
    }
}

static int rookgaard_rat_bridge_tile(int x, int y, int z)
{
    return z == ROOKGAARD_RAT_BRIDGE_Z &&
           y == ROOKGAARD_RAT_BRIDGE_Y &&
           x >= ROOKGAARD_RAT_BRIDGE_FIRST_X &&
           x <= ROOKGAARD_RAT_BRIDGE_LAST_X;
}

struct RatBridgePlayerMove {
    GameSession* player;
    uint16_t old_x;
    uint16_t old_y;
    uint8_t old_z;
    uint8_t old_stack;
};

static int collect_rat_bridge_players(
    GameWorld* world, RatBridgePlayerMove moved[MAX_GAME_SESSIONS])
{
    int count = 0;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* player = &world->sessions[i];
        if (!player->logged_in ||
            !rookgaard_rat_bridge_tile(player->x, player->y, player->z)) {
            continue;
        }
        int stack = player_stack_position(player, player->x, player->y,
                                          player->z);
        moved[count].player = player;
        moved[count].old_x = player->x;
        moved[count].old_y = player->y;
        moved[count].old_z = player->z;
        moved[count].old_stack = stack >= 0 && stack < 0xFF
            ? (uint8_t)stack : 0xFF;
        ++count;
    }
    return count;
}

static void send_rat_bridge_player_map(const RatBridgePlayerMove* move)
{
    GameSession* player = move->player;
    if (!player->active || !player->logged_in) {
        return;
    }
    NetMsgWriter w;
    out_begin(&w);
    if (move->old_stack != 0xFF) {
        nmw_u8(&w, SERVER_TILE_THING_REMOVE);
        add_position(&w, move->old_x, move->old_y, move->old_z);
        nmw_u8(&w, move->old_stack);
    }
    nmw_u8(&w, SERVER_MAP);
    add_position(&w, player->x, player->y, player->z);
    add_map(&w, player, player->x - 8, player->y - 6, player->z,
            VIEWPORT_WIDTH, VIEWPORT_HEIGHT);
    out_send(player, &w);
}

/* This is moveuse.dat's MoveTopOnMap(...,1771,[32102,32205,8]) for
 * the two bridge grounds. All mutable things above either drawbridge are
 * moved before water is restored. Multiple creatures may share the classic
 * destination tile, so this intentionally does not use normal walk checks. */
static void evacuate_rookgaard_rat_bridge(
    GameWorld* world, RatBridgePlayerMove moved[MAX_GAME_SESSIONS],
    int moved_count, uint32_t now)
{
    for (int i = 0; i < moved_count; ++i) {
        GameSession* player = moved[i].player;
        player->x = ROOKGAARD_RAT_BRIDGE_SAFE_X;
        player->y = ROOKGAARD_RAT_BRIDGE_Y;
        player->z = ROOKGAARD_RAT_BRIDGE_Z;
        player->walk_count = 0;
        player->next_step_ms = now;
    }
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster* monster = &world->monsters[i];
        if (!monster->active ||
            !rookgaard_rat_bridge_tile(monster->x, monster->y, monster->z)) {
            continue;
        }
        monster->x = ROOKGAARD_RAT_BRIDGE_SAFE_X;
        monster->y = ROOKGAARD_RAT_BRIDGE_Y;
        monster->z = ROOKGAARD_RAT_BRIDGE_Z;
        monster->next_step_ms = now + MONSTER_STEP_MS;
    }
    for (int i = 0; i < world->floor_count; ++i) {
        FloorItem* floor = &world->floor_items[i];
        if (rookgaard_rat_bridge_tile(floor->x, floor->y, floor->z)) {
            floor->x = ROOKGAARD_RAT_BRIDGE_SAFE_X;
            floor->y = ROOKGAARD_RAT_BRIDGE_Y;
            floor->z = ROOKGAARD_RAT_BRIDGE_Z;
        }
    }
}

static int use_rookgaard_rat_bridge(GameSession* s, int x, int y, int z,
                                    uint16_t item_id, uint32_t now)
{
    if (z != 8 || y != 32204 ||
        !((x == 32104 || x == 32098) &&
          (item_id == 2772 || item_id == 2773))) {
        return 0;
    }

    const int opening = item_id == 2772;
    const StaticMapTransform* transforms = opening
        ? ROOKGAARD_RAT_BRIDGE_OPEN : ROOKGAARD_RAT_BRIDGE_CLOSE;
    WorldItemChange* reserved[ROOKGAARD_RAT_BRIDGE_TRANSFORMS];
    if (!reserve_static_map_transforms(
            s->world, transforms, ROOKGAARD_RAT_BRIDGE_TRANSFORMS,
            reserved)) {
        return 0;
    }

    RatBridgePlayerMove moved[MAX_GAME_SESSIONS];
    int moved_count = 0;
    if (!opening) {
        moved_count = collect_rat_bridge_players(s->world, moved);
        evacuate_rookgaard_rat_bridge(s->world, moved, moved_count, now);
    }
    apply_static_map_transforms(
        transforms, ROOKGAARD_RAT_BRIDGE_TRANSFORMS, reserved, now);

    for (int i = 0; i < moved_count; ++i) {
        send_rat_bridge_player_map(&moved[i]);
    }

    /* Refresh every source-truth position, including the common eviction
     * tile which may now hold players, monsters or runtime floor items. */
    broadcast_tile_refresh(s->world, 32104, 32204, 8, 0);
    broadcast_tile_refresh(s->world, 32098, 32204, 8, 0);
    broadcast_tile_refresh(s->world, 32100, 32205, 8, 0);
    broadcast_tile_refresh(s->world, 32101, 32205, 8, 0);
    broadcast_tile_refresh(s->world, 32102, 32205, 8, 0);
    if (!opening) {
        broadcast_world_container_windows(s->world, 0);
    }
    printf("[%s] %s turns the Rookgaard rat bridge %s\n",
           s->peer_ip, s->name, opening ? "on" : "off");
    return 1;
}

static void send_map_text_window(GameSession* s, const WorldMapItem* item,
                                 const char* text)
{
    size_t length = strlen(text);
    if (length > 0xFFFFu) {
        length = 0xFFFFu;
    }
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_TEXT_WINDOW);
    nmw_u32(&w, ++g_text_window_id);
    add_world_item(&w, item);
    nmw_u16(&w, (uint16_t)length);           /* read-only maximum */
    nmw_string(&w, text);
    nmw_string(&w, "");                     /* anonymous map author */
    out_send(s, &w);
}

static int use_world_item(GameSession* s, int x, int y, int z,
                          uint16_t sprite_id, uint8_t stackpos, uint32_t now)
{
    if (!floor_position_in_reach(s, (uint16_t)x, (uint16_t)y, (uint8_t)z)) {
        return 0;
    }
    uint8_t item_index;
    WorldMapItem item;
    if (!world_item_resolve(s, x, y, z, stackpos, sprite_id,
                            &item_index, &item)) {
        return 0;
    }

    if (use_rookgaard_rat_bridge(s, x, y, z, item.id, now)) {
        return 1;
    }

    if ((item.flags & WORLD_MAP_ITEM_TEXT) &&
        world_map_item_read_range(item.id) == 1) {
        char text[1024];
        if (world_map_item_text(x, y, z, item_index, text, sizeof(text))) {
            send_map_text_window(s, &item, text);
            return 1;
        }
    }

    if (item.id == 435) {                   /* sewer grate */
        return teleport_player(s, x, y, z + 1);
    }
    if (item.id == 1948 || item.id == 1968) { /* ladder */
        return teleport_player(s, x, y + 1, z - 1);
    }

    if (item.id == 3699) {                  /* blueberry bush */
        InventoryItem berries;
        WorldMapTile tile;
        if (!inventory_make_item(3588, 3, &berries) ||
            !get_tile(s->world, x, y, z, &tile) ||
            !floor_can_add(s, x, y, z, &berries, &tile, 0) ||
            !transform_world_item(s->world, x, y, z, item_index,
                                  item.id, 3700, now)) {
            return 0;
        }
        floor_add(s->world, x, y, z, berries);
        broadcast_tile_refresh(s->world, x, y, z, 0);
        return 1;
    }

    if ((item.flags & WORLD_MAP_ITEM_CHANGE_USE) &&
        world_map_item_is_light(item.id)) {
        uint16_t target = world_map_change_target(item.id);
        if (target && transform_world_item(s->world, x, y, z, item_index,
                                           item.id, target, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            return 1;
        }
    }
    return 0;
}

static void finish_eating(GameSession* s, NetMsgWriter* w,
                          uint16_t sprite_id, uint16_t food_seconds,
                          const char* eat_sound, uint32_t now)
{
    if (s->food_seconds == 0) {
        s->next_food_tick_ms = now + 1000;
    }
    s->food_seconds = (uint16_t)(s->food_seconds + food_seconds);
    add_stats(w, s);
    uint32_t statement_id = ++g_statement_id;
    add_spatial_speech(w, s, statement_id, TALKTYPE_MONSTER_SAY, eat_sound);
    append_container_window_sync(s, w, 0);
    printf("[%s] %s eats item %u (%u food seconds)\n",
           s->peer_ip, s->name, (unsigned)sprite_id,
           (unsigned)food_seconds);
    out_send(s, w);
    broadcast_spatial_speech(s, TALKTYPE_MONSTER_SAY, eat_sound,
                             statement_id, s);
    broadcast_world_container_windows(s->world, s);
}

static void handle_use_item(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint16_t x = nmr_u16(r);
    uint16_t y = nmr_u16(r);
    uint8_t z = nmr_u8(r);
    uint16_t sprite_id = nmr_u16(r);
    uint8_t stackpos = nmr_u8(r);
    uint8_t window_id = nmr_u8(r);
    if (r->error) {
        return;
    }

    sync_container_windows(s, 0);
    if (!s->active || !s->logged_in) {
        return;
    }

    if (x != 0xFFFF) {
        if (floor_position_in_reach(s, x, y, z)) {
            if (use_world_item(s, x, y, z, sprite_id, stackpos, now)) {
                return;
            }
            int index = floor_resolve(s, x, y, z, stackpos, sprite_id);
            if (index >= 0) {
                if (inventory_toggle_light_item(
                        &s->world->floor_items[index].item, now)) {
                    recompute_item_decay_deadline(s->world);
                    NetMsgWriter light_out;
                    out_begin(&light_out);
                    add_tile_refresh(&light_out, s, x, y, z);
                    out_send(s, &light_out);
                    broadcast_tile_refresh(s->world, x, y, z, s);
                    return;
                }
                uint16_t food_seconds = 0;
                const char* eat_sound = 0;
                int remove_item = 0;
                uint16_t available =
                    (uint16_t)(FOOD_MAX_SECONDS - s->food_seconds);
                int ate = inventory_consume_food_item(
                    &s->world->floor_items[index].item, available,
                    &food_seconds, &eat_sound, &remove_item);
                if (ate > 0) {
                    if (remove_item) {
                        floor_remove(s, index);
                    }
                    NetMsgWriter food_out;
                    out_begin(&food_out);
                    add_tile_refresh(&food_out, s, x, y, z);
                    finish_eating(s, &food_out, sprite_id, food_seconds,
                                  eat_sound, now);
                    broadcast_tile_refresh(s->world, x, y, z, s);
                    return;
                }
                if (ate < 0) {
                    send_text(s, MESSAGE_EVENT_DEFAULT, "You are full.");
                    return;
                }
                NetMsgWriter floor_out;
                out_begin(&floor_out);
                if (inventory_open_world(
                        &s->inventory, &floor_out,
                        &s->world->floor_items[index].item,
                        sprite_id, window_id)) {
                    printf("[%s] %s opens floor container %u\n",
                           s->peer_ip, s->name, (unsigned)window_id);
                    out_send(s, &floor_out);
                    return;
                }
            }
        }
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }

    NetMsgWriter w;
    out_begin(&w);
    if (inventory_toggle_light(&s->inventory, &w, x, y, z,
                               sprite_id, now)) {
        recompute_item_decay_deadline(s->world);
        out_send(s, &w);
        refresh_player_light(s);
        broadcast_world_container_windows(s->world, s);
        return;
    }

    out_begin(&w);
    uint16_t mana_gain = 0;
    const char* drink_sound = 0;
    if (inventory_drink(&s->inventory, &w, x, y, z, sprite_id,
                        &mana_gain, &drink_sound)) {
        unsigned mana = (unsigned)s->mana + mana_gain;
        s->mana = (uint16_t)(mana < s->max_mana ? mana : s->max_mana);
        add_stats(&w, s);
        uint32_t statement_id = ++g_statement_id;
        add_spatial_speech(&w, s, statement_id,
                           TALKTYPE_MONSTER_SAY, drink_sound);
        append_container_window_sync(s, &w, 0);
        printf("[%s] %s drinks item %u (%u mana)\n",
               s->peer_ip, s->name, (unsigned)sprite_id,
               (unsigned)mana_gain);
        out_send(s, &w);
        broadcast_spatial_speech(s, TALKTYPE_MONSTER_SAY, drink_sound,
                                 statement_id, s);
        broadcast_world_container_windows(s->world, s);
        return;
    }

    out_begin(&w);
    uint16_t food_seconds = 0;
    const char* eat_sound = 0;
    uint16_t available = (uint16_t)(FOOD_MAX_SECONDS - s->food_seconds);
    int ate = inventory_eat(&s->inventory, &w, x, y, z, sprite_id,
                            available, &food_seconds, &eat_sound);
    if (ate > 0) {
        finish_eating(s, &w, sprite_id, food_seconds, eat_sound, now);
        return;
    }
    if (ate < 0) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You are full.");
        return;
    }
    if (inventory_open(&s->inventory, &w, x, y, z, sprite_id, window_id)) {
        printf("[%s] %s opens container %u\n",
               s->peer_ip, s->name, (unsigned)window_id);
        out_send(s, &w);
    }
}

static void handle_use_item_ex(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint16_t from_x = nmr_u16(r);
    uint16_t from_y = nmr_u16(r);
    uint8_t from_z = nmr_u8(r);
    uint16_t source_id = nmr_u16(r);
    nmr_u8(r);                              /* source stack position */
    uint16_t to_x = nmr_u16(r);
    uint16_t to_y = nmr_u16(r);
    uint8_t to_z = nmr_u8(r);
    uint16_t target_id = nmr_u16(r);
    uint8_t target_stack = nmr_u8(r);
    (void)now;
    if (r->error || source_id != 3003 || from_x != 0xFFFF) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }
    const InventoryItem* rope = inventory_find(&s->inventory,
                                                from_x, from_y, from_z);
    WorldMapItem target;
    if (!rope || inventory_client_id(rope) != 3003 ||
        !floor_position_in_reach(s, to_x, to_y, to_z) ||
        !world_item_resolve(s, to_x, to_y, to_z, target_stack, target_id,
                            0, &target) ||
        !(target.flags & WORLD_MAP_ITEM_ROPE_SPOT) || to_z == 0 ||
        !teleport_player(s, to_x, to_y + 1, to_z - 1)) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
    }
}

static void handle_close_container(GameSession* s, NetMsgReader* r)
{
    uint8_t window_id = nmr_u8(r);
    if (!r->error) {
        inventory_close(&s->inventory, window_id);
    }
}

static void handle_up_container(GameSession* s, NetMsgReader* r)
{
    uint8_t window_id = nmr_u8(r);
    if (r->error) {
        return;
    }
    sync_container_windows(s, 0);
    if (!s->active || !s->logged_in) {
        return;
    }
    NetMsgWriter w;
    out_begin(&w);
    if (inventory_up(&s->inventory, &w, window_id)) {
        out_send(s, &w);
    }
}

static void handle_refresh_container(GameSession* s, NetMsgReader* r)
{
    uint8_t window_id = nmr_u8(r);
    if (r->error) {
        return;
    }
    sync_container_windows(s, 0);
    if (!s->active || !s->logged_in) {
        return;
    }
    NetMsgWriter w;
    out_begin(&w);
    if (inventory_refresh(&s->inventory, &w, window_id)) {
        out_send(s, &w);
    }
}

static void handle_look(GameSession* s, NetMsgReader* r)
{
    uint16_t x = nmr_u16(r);
    uint16_t y = nmr_u16(r);
    uint8_t z = nmr_u8(r);
    if (r->error) {
        return;
    }

    sync_container_windows(s, 0);
    if (!s->active || !s->logged_in) {
        return;
    }

    const InventoryItem* item = inventory_find(&s->inventory, x, y, z);
    if (item) {
        char text[128];
        inventory_look_text(item, text, sizeof(text));
        send_text(s, MESSAGE_INFO_DESCR, text);
    } else if (x != 0xFFFF && position_visible(s, x, y, z)) {
        WorldMapTile tile;
        if (!get_tile(s->world, x, y, z, &tile)) {
            return;
        }
        TileThing things[WORLD_MAP_TILE_ITEMS];
        int count = compose_tile(s->world, x, y, z, &tile, things);
        if (count == 0) {
            return;
        }

        /* Opcode 0x8C in the classic protocol contains only a position. The
         * server therefore resolves the authoritative top-visible thing. */
        const TileThing* thing = &things[count - 1];
        char text[1400];
        if (thing->kind == TILE_THING_PLAYER) {
            const GameSession* subject = &s->world->sessions[thing->index];
            if (subject == s) {
                snprintf(text, sizeof(text), "You see yourself (Level %u).",
                         (unsigned)subject->level);
            } else {
                snprintf(text, sizeof(text), "You see %s (Level %u).",
                         subject->name, (unsigned)subject->level);
            }
        } else if (thing->kind == TILE_THING_NPC) {
            const Npc* npc = &s->world->npcs[thing->index];
            snprintf(text, sizeof(text), "You see %s.",
                     npc->definition->name);
        } else if (thing->kind == TILE_THING_MONSTER) {
            const Monster* monster = &s->world->monsters[thing->index];
            const MonsterDefinition* type = monster->definition
                ? monster->definition : monster_catalog_fallback();
            if (type->article[0]) {
                snprintf(text, sizeof(text), "You see %s %s.",
                         type->article, type->name);
            } else {
                snprintf(text, sizeof(text), "You see %s.", type->name);
            }
        } else if (thing->kind == TILE_THING_FLOOR) {
            inventory_look_text(&s->world->floor_items[thing->index].item,
                                text, sizeof(text));
        } else if (world_map_enabled()) {
            const WorldMapItem* map_item = &tile.items[thing->index];
            world_map_look_text(map_item->id, text, sizeof(text));
            if (map_item->flags & WORLD_MAP_ITEM_TEXT) {
                const uint8_t read_range =
                    world_map_item_read_range(map_item->id);
                char written[1024];
                const int has_written = world_map_item_text(
                    x, y, z, thing->index, written, sizeof(written));
                const int dx = s->x > x ? s->x - x : x - s->x;
                const int dy = s->y > y ? s->y - y : y - s->y;
                size_t used = strlen(text);
                if (read_range >= 2) {
                    if (s->z != z || dx > read_range || dy > read_range) {
                        snprintf(text + used, sizeof(text) - used,
                                 "\nYou are too far away to read it.");
                    } else if (!has_written || !written[0]) {
                        snprintf(text + used, sizeof(text) - used,
                                 "\nNothing is written on it.");
                    } else {
                        snprintf(text + used, sizeof(text) - used,
                                 "\nYou read: %s", written);
                    }
                } else if (read_range == 0 && has_written && written[0]) {
                    snprintf(text + used, sizeof(text) - used,
                             "\n%s", written);
                }
            }
        } else {
            snprintf(text, sizeof(text),
                     "You see grass. It goes on forever.");
        }
        text[sizeof(text) - 1] = 0;
        send_text(s, MESSAGE_INFO_DESCR, text);
    }
}

/* ---- targeting and combat ------------------------------------------------- */

static GameSession* player_by_creature_id(GameWorld* world, uint32_t id)
{
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* player = &world->sessions[i];
        if (player->logged_in && player->creature_id == id) {
            return player;
        }
    }
    return 0;
}

static Monster* monster_by_id(GameWorld* world, uint32_t id, int* slot)
{
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster* monster = &world->monsters[i];
        if (monster->active && monster->id == id) {
            if (slot) {
                *slot = i;
            }
            return monster;
        }
    }
    return 0;
}

static void send_cancel_target(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_CANCEL_TARGET);
    out_send(s, &w);
}

static void clear_target(GameSession* s, int notify)
{
    int had_target = s->attack_target_id != 0;
    s->attack_target_id = 0;
    if (notify && (had_target || s->active)) {
        send_cancel_target(s);
    }
}

static int positions_adjacent(int ax, int ay, int az, int bx, int by, int bz)
{
    int dx = ax > bx ? ax - bx : bx - ax;
    int dy = ay > by ? ay - by : by - ay;
    return az == bz && dx <= 1 && dy <= 1 && (dx != 0 || dy != 0);
}

static int secure_mode_blocks(GameSession* attacker,
                              const GameSession* victim, int notify)
{
    if (!attacker || !victim || !attacker->secure_mode) {
        return 0;
    }
    if (notify) {
        clear_target(attacker, 1);
        if (attacker->active) {
            send_text(attacker, MESSAGE_FAILURE,
                      "Turn secure mode off if you really want to attack unmarked players.");
        }
    }
    return 1;
}

static void handle_fight_modes(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint8_t fight = nmr_u8(r);
    uint8_t chase = nmr_u8(r);
    uint8_t secure = nmr_u8(r);
    if (r->error || fight < COMBAT_FIGHT_ATTACK ||
        fight > COMBAT_FIGHT_DEFENSIVE || chase > 1 || secure > 1) {
        return;
    }
    if (fight != s->fight_mode) {
        uint32_t delayed = now + COMBAT_INTERVAL_MS;
        if ((int32_t)(delayed - s->next_attack_ms) > 0) {
            s->next_attack_ms = delayed;
        }
    }
    s->fight_mode = fight;
    s->chase_mode = chase;
    s->secure_mode = secure;
    GameSession* target = player_by_creature_id(s->world,
                                                 s->attack_target_id);
    if (target) {
        secure_mode_blocks(s, target, 1);
    }
}

static void handle_attack(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint32_t id = nmr_u32(r);
    if (r->error) {
        return;
    }
    GameSession* player = player_by_creature_id(s->world, id);
    int monster_slot = -1;
    Monster* monster = monster_by_id(s->world, id, &monster_slot);
    int valid = player && player != s &&
        position_visible(s, player->x, player->y, player->z);
    if (!valid && monster) {
        valid = position_visible(s, monster->x, monster->y, monster->z);
    }
    if (!valid) {
        clear_target(s, 1);
        return;
    }
    if (player && secure_mode_blocks(s, player, 1)) {
        return;
    }
    s->walk_count = 0;
    s->attack_target_id = id;
    /* Selecting or switching a target must not erase a future attack delay
     * established by a fight-mode change or an earlier swing. */
    if ((int32_t)(now - s->next_attack_ms) >= 0) {
        s->next_attack_ms = now;
    }
}

static int positions_in_attack_range(int ax, int ay, int az,
                                     int bx, int by, int bz,
                                     uint8_t range)
{
    int dx = ax > bx ? ax - bx : bx - ax;
    int dy = ay > by ? ay - by : by - ay;
    int distance = dx > dy ? dx : dy;
    return az == bz && distance > 0 && distance <= range;
}

static int chase_next_direction(GameSession* s, int target_x, int target_y,
                                int target_z, uint8_t range,
                                uint8_t* result_dir)
{
    static const uint8_t directions[8] = {
        DIR_NORTH, DIR_EAST, DIR_SOUTH, DIR_WEST,
        DIR_SOUTHWEST, DIR_SOUTHEAST, DIR_NORTHWEST, DIR_NORTHEAST
    };
    if (!result_dir || target_z != s->z) {
        return 0;
    }

    memset(g_chase_visited, 0, sizeof(g_chase_visited));
    memset(g_chase_first_dir, 0xFF, sizeof(g_chase_first_dir));
    const uint16_t start = (uint16_t)(CHASE_RADIUS * CHASE_DIAMETER +
                                      CHASE_RADIUS);
    uint16_t head = 0;
    uint16_t tail = 0;
    g_chase_queue[tail++] = start;
    g_chase_visited[start] = 1;

    while (head < tail) {
        uint16_t node = g_chase_queue[head++];
        int local_x = node % CHASE_DIAMETER;
        int local_y = node / CHASE_DIAMETER;
        int world_x = (int)s->x + local_x - CHASE_RADIUS;
        int world_y = (int)s->y + local_y - CHASE_RADIUS;
        if (node != start &&
            positions_in_attack_range(world_x, world_y, s->z,
                                      target_x, target_y, target_z, range)) {
            *result_dir = g_chase_first_dir[node];
            return 1;
        }

        for (int i = 0; i < 8; ++i) {
            int dx, dy;
            direction_delta(directions[i], &dx, &dy);
            int next_x = local_x + dx;
            int next_y = local_y + dy;
            if (next_x < 0 || next_x >= CHASE_DIAMETER ||
                next_y < 0 || next_y >= CHASE_DIAMETER) {
                continue;
            }
            uint16_t next = (uint16_t)(next_y * CHASE_DIAMETER + next_x);
            if (g_chase_visited[next]) {
                continue;
            }
            int nx = (int)s->x + next_x - CHASE_RADIUS;
            int ny = (int)s->y + next_y - CHASE_RADIUS;
            if (!position_visible(s, nx, ny, s->z) ||
                !tile_is_walkable(s->world, nx, ny, s->z) ||
                !tile_can_show_creature(s->world, nx, ny, s->z) ||
                tile_has_creature(s->world, nx, ny, s->z)) {
                continue;
            }
            g_chase_visited[next] = 1;
            g_chase_first_dir[next] = node == start
                ? directions[i] : g_chase_first_dir[node];
            g_chase_queue[tail++] = next;
        }
    }
    return 0;
}

static void process_chase(GameSession* s, uint32_t now)
{
    if (!s->chase_mode || !s->attack_target_id || s->walk_count > 0 ||
        (int32_t)(now - s->next_step_ms) < 0) {
        return;
    }

    int target_x;
    int target_y;
    int target_z;
    GameSession* player = player_by_creature_id(s->world,
                                                 s->attack_target_id);
    if (player) {
        if (player == s ||
            !position_visible(s, player->x, player->y, player->z)) {
            clear_target(s, 1);
            return;
        }
        if (secure_mode_blocks(s, player, 1)) {
            return;
        }
        target_x = player->x;
        target_y = player->y;
        target_z = player->z;
    } else {
        Monster* monster = monster_by_id(s->world, s->attack_target_id, 0);
        if (!monster ||
            !position_visible(s, monster->x, monster->y, monster->z)) {
            clear_target(s, 1);
            return;
        }
        target_x = monster->x;
        target_y = monster->y;
        target_z = monster->z;
    }

    /* The classic chase flag is CHASE_MODE_CLOSE: it follows to adjacency
     * even when the equipped weapon can attack from farther away. */
    const uint8_t range = 1;
    if (positions_in_attack_range(s->x, s->y, s->z,
                                  target_x, target_y, target_z, range)) {
        s->next_step_ms = now + COMBAT_RANGE_RETRY_MS;
        return;
    }
    uint8_t direction;
    if (chase_next_direction(s, target_x, target_y, target_z,
                             range, &direction)) {
        do_step(s, direction, now);
    } else {
        s->next_step_ms = now + COMBAT_RANGE_RETRY_MS;
    }
}

static uint32_t world_random(GameWorld* world)
{
    world->rng_state = world->rng_state * 1664525u + 1013904223u;
    return world->rng_state;
}

static CombatRandomRolls combat_random_rolls(GameWorld* world)
{
    CombatRandomRolls rolls;
    rolls.attack_a = world_random(world);
    rolls.attack_b = world_random(world);
    rolls.defense_a = world_random(world);
    rolls.defense_b = world_random(world);
    rolls.armor = world_random(world);
    return rolls;
}

static CombatFightMode player_defense_mode(const GameSession* player)
{
    /* The original combat state treats a player who is not attacking as
     * defensive, independently of the stance selected in the client. */
    return player->attack_target_id != 0
        ? (CombatFightMode)player->fight_mode
        : COMBAT_FIGHT_DEFENSIVE;
}

static void broadcast_animated_damage(GameWorld* world, int x, int y, int z,
                                      unsigned amount)
{
    char text[16];
    snprintf(text, sizeof(text), "%u", amount);
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !position_visible(viewer, x, y, z)) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        add_animated_text(&w, x, y, z, TEXTCOLOR_RED, text);
        out_send(viewer, &w);
    }
}

static void broadcast_monster_health(GameWorld* world, const Monster* monster)
{
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active ||
            !position_visible(viewer, monster->x, monster->y, monster->z)) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        nmw_u8(&w, SERVER_CREATURE_HEALTH);
        nmw_u32(&w, monster->id);
        nmw_u8(&w, monster_health_percent(monster));
        out_send(viewer, &w);
    }
}

static void advance_player_skill(GameSession* player, uint8_t skill,
                                 uint32_t tries)
{
    if (skill >= SKILL_COUNT || tries == 0) {
        return;
    }
    CombatSkillState state;
    state.level = player->skills[skill];
    state.tries = player->skill_tries[skill];
    combat_add_skill_tries((CombatSkill)skill, &state, tries);
    player->skills[skill] = (uint8_t)(state.level > 255 ? 255 : state.level);
    player->skill_tries[skill] = state.tries > 0xFFFFFFFFu
        ? 0xFFFFFFFFu : (uint32_t)state.tries;
    player->skill_percents[skill] = combat_skill_percent(
        (CombatSkill)skill, player->skills[skill], player->skill_tries[skill]);
    send_skills(player);
}

static void award_experience(GameSession* player, uint32_t amount)
{
    CombatLevelState state;
    state.level = player->level;
    state.experience = player->experience;
    uint32_t gained = combat_add_experience(&state, amount);
    player->experience = state.experience > 0xFFFFFFFFu
        ? 0xFFFFFFFFu : (uint32_t)state.experience;
    player->level = (uint16_t)(state.level > 0xFFFFu ? 0xFFFFu : state.level);
    player->level_percent = combat_level_percent(player->level,
                                                  player->experience);
    if (gained > 0) {
        unsigned health = player->max_health + gained * 5u;
        unsigned mana = player->max_mana + gained * 5u;
        player->max_health = (uint16_t)(health > 0xFFFFu ? 0xFFFFu : health);
        player->max_mana = (uint16_t)(mana > 0xFFFFu ? 0xFFFFu : mana);
        player->health = player->max_health;
        player->mana = player->max_mana;
    }
    send_stats(player);
}

static void apply_player_death_penalty(GameSession* player)
{
    CombatLevelState level;
    CombatSkillState skills[SKILL_COUNT];
    level.level = player->level;
    level.experience = player->experience;
    for (int i = 0; i < SKILL_COUNT; ++i) {
        skills[i].level = player->skills[i];
        skills[i].tries = player->skill_tries[i];
    }
    combat_apply_death_penalty(&level, skills, SKILL_COUNT,
                               PLAYER_DEATH_LOSS_PERCENT);

    player->experience = level.experience > 0xFFFFFFFFu
        ? 0xFFFFFFFFu : (uint32_t)level.experience;
    player->level = (uint16_t)(level.level > 0xFFFFu
        ? 0xFFFFu : level.level);
    player->level_percent = combat_level_percent(player->level,
                                                  player->experience);
    for (int i = 0; i < SKILL_COUNT; ++i) {
        player->skills[i] = (uint8_t)(skills[i].level > 255u
            ? 255u : skills[i].level);
        player->skill_tries[i] = skills[i].tries > 0xFFFFFFFFu
            ? 0xFFFFFFFFu : (uint32_t)skills[i].tries;
        player->skill_percents[i] = combat_skill_percent(
            (CombatSkill)i, player->skills[i], player->skill_tries[i]);
    }

    uint32_t levels_above_base = player->level > PLAYER_LEVEL
        ? (uint32_t)(player->level - PLAYER_LEVEL) : 0u;
    uint32_t maximum = PLAYER_HEALTH + levels_above_base * 5u;
    player->max_health = (uint16_t)(maximum > 0xFFFFu ? 0xFFFFu : maximum);
    maximum = PLAYER_MANA + levels_above_base * 5u;
    player->max_mana = (uint16_t)(maximum > 0xFFFFu ? 0xFFFFu : maximum);
    if (player->mana > player->max_mana) {
        player->mana = player->max_mana;
    }
}

static void clear_inventory_root(InventoryItem* item)
{
    memset(item, 0, sizeof(*item));
    item->container = INVENTORY_NO_CONTAINER;
}

static int create_player_corpse(GameSession* player, uint32_t now)
{
    GameWorld* world = player->world;
    if (world->floor_count >= FLOOR_ITEM_CAPACITY) {
        return 0;
    }

    InventoryItem dropped[INVENTORY_LAST_SLOT];
    uint8_t source_slots[INVENTORY_LAST_SLOT];
    uint8_t count = 0;
    for (uint8_t slot = INVENTORY_FIRST_SLOT;
         slot <= INVENTORY_LAST_SLOT; ++slot) {
        InventoryItem* item = &player->inventory.slots[slot];
        if (item->type == 0) {
            continue;
        }
        if (inventory_item_is_container(item) ||
            world_random(world) % 10u == 0u) {
            dropped[count] = *item;
            source_slots[count] = slot;
            ++count;
        }
    }

    InventoryItem corpse;
    if (!inventory_make_container(&world->inventory_store,
                                  world->player_male_corpse,
                                  dropped, count, &corpse)) {
        return 0;
    }
    inventory_start_decay(&corpse, now);
    if (!floor_add(world, player->x, player->y, player->z, corpse)) {
        /* The fixed floor preflight above makes this unreachable in the
         * single-threaded world. Keep the roots owned by the player if a
         * future floor implementation adds another rejection condition. */
        if (corpse.container < INVENTORY_CONTAINER_COUNT) {
            memset(&world->inventory_store.containers[corpse.container], 0,
                   sizeof(world->inventory_store.containers[corpse.container]));
        }
        return 0;
    }
    for (uint8_t i = 0; i < count; ++i) {
        clear_inventory_root(&player->inventory.slots[source_slots[i]]);
    }
    consider_item_decay(corpse.expires_at_ms, &world->next_item_decay_ms);
    return 1;
}

static void leave_game_world(GameSession* player, int persist)
{
    if (!player || !player->logged_in) {
        return;
    }
    int old_x = player->x;
    int old_y = player->y;
    int old_z = player->z;
    if (persist) {
        save_character_state(player);
    }
    player->logged_in = 0;
    for (int i = 0; i < player->world->session_count; ++i) {
        GameSession* other = &player->world->sessions[i];
        if (other != player &&
            other->attack_target_id == player->creature_id) {
            clear_target(other, other->active && other->logged_in);
        }
    }
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster* monster = &player->world->monsters[i];
        if (!monster->active) {
            continue;
        }
        monster->damage_by_slot[player->slot] = 0;
        if (monster->target_slot == player->slot) {
            monster->target_slot = 0xFF;
            monster->next_ai_ms = net_now_ms();
        }
    }
    player->attack_target_id = 0;
    player->walk_count = 0;
    broadcast_tile_refresh(player->world, old_x, old_y, old_z, player);
}

static void kill_player(GameSession* victim, unsigned damage, uint32_t now)
{
    if (!victim || !victim->logged_in || victim->health == 0) {
        return;
    }
    victim->health = 0;
    apply_player_death_penalty(victim);
    victim->world->characters[victim->player_index].respawn_pending = 1;
    create_player_corpse(victim, now);

    NetMsgWriter death;
    out_begin(&death);
    add_stats(&death, victim);
    add_skills(&death, victim);
    nmw_u8(&death, SERVER_TEXT_MESSAGE);
    nmw_u8(&death, MESSAGE_EVENT);
    nmw_string(&death, "You are dead.\n");
    out_send(victim, &death);
    if (!victim->active || !victim->logged_in) {
        return;
    }
    broadcast_health(victim);
    broadcast_animated_damage(victim->world, victim->x, victim->y,
                              victim->z, damage);
    if (!victim->active || !victim->logged_in) {
        return;
    }

    const int death_x = victim->x;
    const int death_y = victim->y;
    const int death_z = victim->z;
    leave_game_world(victim, 1);
    if (victim->active) {
        /* The original 7.7 server keeps the connection in its restricted
         * post-death state, but it still announces the corpse creation and
         * creature deletion to that connection.  Refresh the death tile after
         * removing the player from the world so the client does not retain a
         * live self sprite (and can see its corpse) while awaiting logout. */
        NetMsgWriter final_tile;
        out_begin(&final_tile);
        add_tile_refresh(&final_tile, victim, death_x, death_y, death_z);
        out_send(victim, &final_tile);
    }
    broadcast_world_container_windows(victim->world, victim);
    if (!victim->active) {
        return;
    }
    victim->dead = 1;
    victim->death_disconnect_ms = now + PLAYER_DEAD_TIMEOUT_MS;
    printf("[%s] %s dies at %u,%u,%u\n", victim->peer_ip, victim->name,
           (unsigned)victim->x, (unsigned)victim->y, (unsigned)victim->z);
}

static void apply_player_damage(GameSession* victim, uint32_t damage,
                                uint32_t now)
{
    if (!victim || !victim->logged_in || damage == 0) {
        return;
    }
    uint32_t applied = damage < victim->health ? damage : victim->health;
    if (applied >= victim->health) {
        kill_player(victim, (unsigned)applied, now);
        return;
    }
    victim->health = (uint16_t)(victim->health - applied);
    send_stats(victim);
    if (!victim->active || !victim->logged_in) {
        return;
    }
    broadcast_health(victim);
    broadcast_animated_damage(victim->world, victim->x, victim->y,
                              victim->z, (unsigned)applied);
}

static void schedule_monster_home_respawn(GameWorld* world,
                                          uint16_t home_index,
                                          uint32_t now)
{
    if (!world || home_index >= world->monster_home_count) {
        return;
    }
    MonsterHomeRuntime* runtime = &world->monster_homes[home_index];
    const MonsterHomeDefinition* home = monster_home_catalog_at(home_index);
    if (!home || !runtime->initialized || runtime->initial_spawns_pending ||
        runtime->active_monsters >= home->maximum ||
        runtime->next_spawn_ms != 0) {
        return;
    }
    uint32_t maximum = (uint32_t)home->regeneration_seconds * 1000u;
    uint32_t minimum = maximum / 2u;
    uint32_t span = maximum - minimum + 1u;
    runtime->next_spawn_ms = now + minimum + world_random(world) % span;
}

static void remove_dead_monster(GameWorld* world, int slot,
                                GameSession* killer, uint32_t now)
{
    Monster* monster = &world->monsters[slot];
    const MonsterDefinition* type = monster->definition
        ? monster->definition : monster_catalog_fallback();
    int stack = tile_stack_position(world, monster->x, monster->y, monster->z,
                                    TILE_THING_MONSTER, (uint8_t)slot);
    uint32_t id = monster->id;
    uint16_t x = monster->x;
    uint16_t y = monster->y;
    uint8_t z = monster->z;
    uint16_t home_index = monster->home_index;
    uint32_t experience = type->experience;
    InventoryItem corpse = monster->corpse;
    if (stack >= 0) {
        for (int i = 0; i < world->session_count; ++i) {
            GameSession* viewer = &world->sessions[i];
            if (!viewer->active || !position_visible(viewer, x, y, z)) {
                continue;
            }
            NetMsgWriter w;
            out_begin(&w);
            nmw_u8(&w, SERVER_TILE_THING_REMOVE);
            add_position(&w, x, y, z);
            nmw_u8(&w, (uint8_t)stack);
            out_send(viewer, &w);
        }
    }
    memset(monster, 0, sizeof(*monster));
    if (home_index < world->monster_home_count) {
        MonsterHomeRuntime* runtime = &world->monster_homes[home_index];
        if (runtime->active_monsters > 0) {
            --runtime->active_monsters;
        }
        schedule_monster_home_respawn(world, home_index, now);
    }
    if (corpse.type != 0) {
        inventory_start_decay(&corpse, now);
        if (!floor_add(world, x, y, z, corpse)) {
            inventory_release_item(&world->inventory_store, &corpse);
        } else {
            consider_item_decay(corpse.expires_at_ms,
                                &world->next_item_decay_ms);
        }
    }
    broadcast_tile_refresh(world, x, y, z, 0);
    broadcast_world_container_windows(world, 0);
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* player = &world->sessions[i];
        if (player->attack_target_id == id) {
            clear_target(player, player->active && player->logged_in);
        }
    }
    if (killer && killer->active && killer->logged_in) {
        award_experience(killer, experience);
    }
}

static void player_attack_target(GameSession* attacker, uint32_t now)
{
    if (!attacker->attack_target_id ||
        (int32_t)(now - attacker->next_attack_ms) < 0) {
        return;
    }
    InventoryCombatStats attack_stats = inventory_combat_stats(&attacker->inventory);
    uint8_t attack_range = attack_stats.range ? attack_stats.range : 1;
    GameSession* victim = player_by_creature_id(attacker->world,
                                                attacker->attack_target_id);
    if (victim) {
        if (victim == attacker ||
            !position_visible(attacker, victim->x, victim->y, victim->z)) {
            clear_target(attacker, 1);
            return;
        }
        if (secure_mode_blocks(attacker, victim, 1)) {
            return;
        }
        if (!positions_in_attack_range(attacker->x, attacker->y, attacker->z,
                                       victim->x, victim->y, victim->z,
                                       attack_range)) {
            attacker->next_attack_ms = now + COMBAT_RANGE_RETRY_MS;
            return;
        }
        attacker->next_attack_ms = now + COMBAT_INTERVAL_MS;
        InventoryCombatStats defense_stats = inventory_combat_stats(&victim->inventory);
        int can_defend = (int32_t)(now - victim->next_defense_ms) >= 0;
        CombatDamageResult result = combat_resolve_melee(
            attacker->skills[attack_stats.attack_skill], attack_stats.attack,
            (CombatFightMode)attacker->fight_mode,
            can_defend ? victim->skills[defense_stats.defense_skill] : 0,
            can_defend ? defense_stats.defense + 1u : 0,
            player_defense_mode(victim), defense_stats.armor, 1,
            combat_random_rolls(attacker->world));
        if (can_defend) {
            victim->next_defense_ms = now + COMBAT_INTERVAL_MS;
        }
        advance_player_skill(attacker, attack_stats.attack_skill, 1);
        if (can_defend && defense_stats.has_shield &&
            result.block_type == COMBAT_BLOCK_DEFENSE) {
            advance_player_skill(victim, COMBAT_SKILL_SHIELDING, 1);
        }
        if (result.damage > 0) {
            apply_player_damage(victim, result.damage, now);
        } else {
            broadcast_magic_effect(attacker, victim->x, victim->y, victim->z,
                                   EFFECT_PUFF);
        }
        return;
    }

    int monster_slot = -1;
    Monster* monster = monster_by_id(attacker->world,
                                     attacker->attack_target_id, &monster_slot);
    if (!monster) {
        clear_target(attacker, 1);
        return;
    }
    if (!position_visible(attacker, monster->x, monster->y, monster->z)) {
        clear_target(attacker, 1);
        return;
    }
    if (!positions_in_attack_range(attacker->x, attacker->y, attacker->z,
                                   monster->x, monster->y, monster->z,
                                   attack_range)) {
        attacker->next_attack_ms = now + COMBAT_RANGE_RETRY_MS;
        return;
    }
    attacker->next_attack_ms = now + COMBAT_INTERVAL_MS;
    const MonsterDefinition* type = monster->definition
        ? monster->definition : monster_catalog_fallback();
    uint32_t skill = type->fist_fighting > 0
        ? (uint32_t)type->fist_fighting : 0u;
    uint32_t defense = type->defend > 0 ? (uint32_t)type->defend : 0u;
    uint32_t armor = type->armor > 0 ? (uint32_t)type->armor : 0u;
    CombatDamageResult result = combat_resolve_melee(
        attacker->skills[attack_stats.attack_skill], attack_stats.attack,
        (CombatFightMode)attacker->fight_mode, skill, defense,
        COMBAT_FIGHT_BALANCED, armor, 0,
        combat_random_rolls(attacker->world));
    advance_player_skill(attacker, attack_stats.attack_skill, 1);
    if (result.damage > 0) {
        uint32_t damage = result.damage < monster->health
            ? result.damage : monster->health;
        uint32_t recorded = monster->damage_by_slot[attacker->slot];
        monster->damage_by_slot[attacker->slot] =
            damage > 0xFFFFFFFFu - recorded
            ? 0xFFFFFFFFu : recorded + damage;
        monster->next_ai_ms = now;
        monster->health -= damage;
        broadcast_monster_health(attacker->world, monster);
        broadcast_animated_damage(attacker->world, monster->x, monster->y,
                                  monster->z, damage);
        if (monster->health == 0) {
            remove_dead_monster(attacker->world, monster_slot, attacker, now);
        }
    } else {
        broadcast_magic_effect(attacker, monster->x, monster->y, monster->z,
                               EFFECT_PUFF);
    }
}

/* ---- dispatch -------------------------------------------------------------- */

static void handle_packet(GameSession* s, const uint8_t* in, int inlen, uint32_t now)
{
    NetMsgReader r;
    nmr_init(&r, in, inlen);

    uint8_t opcode = nmr_u8(&r);
    if (r.error) {
        return;
    }

    switch (opcode) {
    case CLIENT_LOGOUT:
        printf("[%s] %s logs out\n", s->peer_ip, s->name);
        game_session_close(s);
        return;

    case CLIENT_PING:
        break;                              /* answer to our ping */

    case CLIENT_AUTOWALK: {
        static const uint8_t raw_to_dir[9] = {
            0xFF, DIR_EAST, DIR_NORTHEAST, DIR_NORTH, DIR_NORTHWEST,
            DIR_WEST, DIR_SOUTHWEST, DIR_SOUTH, DIR_SOUTHEAST
        };
        int count = nmr_u8(&r);
        s->walk_count = 0;
        for (int i = 0; i < count; ++i) {
            uint8_t raw = nmr_u8(&r);
            if (!r.error && raw >= 1 && raw <= 8) {
                queue_step(s, raw_to_dir[raw]);
            }
        }
        printf("[%s] %s requests autowalk at %u,%u,%u (%d steps queued)\n",
               s->peer_ip, s->name, (unsigned)s->x, (unsigned)s->y,
               (unsigned)s->z, s->walk_count);
        break;
    }

    case CLIENT_WALK_NORTH:     queue_client_step(s, DIR_NORTH, now);     break;
    case CLIENT_WALK_EAST:      queue_client_step(s, DIR_EAST, now);      break;
    case CLIENT_WALK_SOUTH:     queue_client_step(s, DIR_SOUTH, now);     break;
    case CLIENT_WALK_WEST:      queue_client_step(s, DIR_WEST, now);      break;
    case CLIENT_WALK_NORTHEAST: queue_client_step(s, DIR_NORTHEAST, now); break;
    case CLIENT_WALK_SOUTHEAST: queue_client_step(s, DIR_SOUTHEAST, now); break;
    case CLIENT_WALK_SOUTHWEST: queue_client_step(s, DIR_SOUTHWEST, now); break;
    case CLIENT_WALK_NORTHWEST: queue_client_step(s, DIR_NORTHWEST, now); break;
    case CLIENT_STOP_WALK:
        printf("[%s] %s stops walking at %u,%u,%u (%d queued steps cleared)\n",
               s->peer_ip, s->name, (unsigned)s->x, (unsigned)s->y,
               (unsigned)s->z, s->walk_count);
        s->walk_count = 0;
        /* Nostalrius reaches Player::onWalkAborted after stopWalk(), which
         * answers with 0xB5. The original client keeps its pre-walk latch set
         * until this acknowledgement arrives. */
        send_cancel_walk(s);
        break;

    case CLIENT_TURN_NORTH:     do_turn(s, DIR_NORTH);        break;
    case CLIENT_TURN_EAST:      do_turn(s, DIR_EAST);         break;
    case CLIENT_TURN_SOUTH:     do_turn(s, DIR_SOUTH);        break;
    case CLIENT_TURN_WEST:      do_turn(s, DIR_WEST);         break;

    case CLIENT_MOVE_THING:
        handle_move_thing(s, &r);
        break;

    case CLIENT_USE_ITEM:
        handle_use_item(s, &r, now);
        break;

    case CLIENT_USE_ITEM_EX:
        /* Extended use (rope on a map target) is handled with the other map
         * interactions below. */
        handle_use_item_ex(s, &r, now);
        break;

    case CLIENT_CLOSE_CONTAINER:
        handle_close_container(s, &r);
        break;

    case CLIENT_UP_CONTAINER:
        handle_up_container(s, &r);
        break;

    case CLIENT_LOOK:
        handle_look(s, &r);
        break;

    case CLIENT_SAY:
        handle_say(s, &r);
        break;

    case CLIENT_FIGHT_MODES:
        handle_fight_modes(s, &r, now);
        break;

    case CLIENT_ATTACK:
        handle_attack(s, &r, now);
        break;

    case CLIENT_CANCEL_TARGET:
        s->walk_count = 0;
        clear_target(s, 1);
        break;

    case CLIENT_REFRESH_CONTAINER:
        handle_refresh_container(s, &r);
        break;

    default:
        printf("[%s] unhandled opcode 0x%02X (%d bytes), ignored\n", s->peer_ip, (unsigned)opcode, inlen);
        break;
    }

    if (s->active) {
        process_walk_queue(s, now);
    }
}

/* ---- public ----------------------------------------------------------------- */

void game_session_init(GameSession* s, GameWorld* world, uint8_t slot)
{
    memset(s, 0, sizeof(*s));
    s->world = world;
    s->slot = slot;
    s->sock = NET_INVALID_SOCK;
    s->max_health = PLAYER_HEALTH;
    s->health = PLAYER_HEALTH;
    s->max_mana = PLAYER_MANA;
    s->mana = PLAYER_MANA;
    s->level = PLAYER_LEVEL;
    s->speed = PLAYER_SPEED;
    s->fight_mode = COMBAT_FIGHT_BALANCED;
    s->secure_mode = 1;
    for (int i = 0; i < SKILL_COUNT; ++i) {
        s->skills[i] = 10;
    }
    make_empty_inventory_state(&s->inventory, &world->inventory_store);
    s->inventory_ready = 0;
}

int game_world_init(GameWorld* world, GameSession* sessions,
                    uint8_t session_count)
{
    memset(world, 0, sizeof(*world));
    inventory_store_init(&world->inventory_store);
    world->sessions = sessions;
    world->session_count = session_count < MAX_GAME_SESSIONS
        ? session_count : MAX_GAME_SESSIONS;
    world->next_monster_id = 0x40000001u;
    world->rng_state = 0x7A77C0DEu;
    if (!monster_home_catalog_ready() ||
        monster_home_catalog_count() > MONSTER_HOME_CATALOG_MAX_HOMES) {
        return 0;
    }
    world->monster_home_count = (uint16_t)monster_home_catalog_count();
    const MonsterDefinition* human = monster_catalog_find_race(1);
    if (!human) {
        return 0;
    }
    const MonsterSkillDefinition* carry =
        &human->skills[MONSTER_SKILL_CARRY_STRENGTH];
    if (!carry->present || carry->actual < 0 || carry->add_level < 0 ||
        human->attack < 0 || human->defend < 0 || human->armor < 0 ||
        human->male_corpse == 0 ||
        !world_map_item_is_container(human->male_corpse)) {
        return 0;
    }
    world->player_capacity_base = (uint32_t)carry->actual;
    world->player_capacity_per_level = (uint32_t)carry->add_level;
    world->player_male_corpse = human->male_corpse;
    unsigned race_attack = (unsigned)human->attack;
    unsigned race_defense = (unsigned)human->defend;
    unsigned race_armor = (unsigned)human->armor;
    inventory_set_race_combat(
        (uint8_t)(race_attack > 255u ? 255u : race_attack),
        (uint8_t)(race_defense > 255u ? 255u : race_defense),
        (uint8_t)(race_armor > 255u ? 255u : race_armor));

    if (!npc_catalog_ready() || npc_catalog_count() > MAX_NPCS) {
        return 0;
    }
    world->npc_count = (uint8_t)npc_catalog_count();
    for (uint8_t i = 0; i < world->npc_count; ++i) {
        const NpcDefinition* definition = npc_catalog_at(i);
        if (!definition ||
            !tile_can_show_creature(world, definition->home_x,
                                    definition->home_y,
                                    definition->home_z)) {
            fprintf(stderr, "NPC home is unavailable for %s at %u,%u,%u\n",
                    definition ? definition->name : "(unknown)",
                    definition ? (unsigned)definition->home_x : 0u,
                    definition ? (unsigned)definition->home_y : 0u,
                    definition ? (unsigned)definition->home_z : 0u);
            return 0;
        }
        Npc* npc = &world->npcs[i];
        npc->active = 1;
        npc->dir = DIR_SOUTH;
        npc->interlocutor_slot = 0xFF;
        npc->definition = definition;
        npc->id = 0x40010000u + (uint32_t)i;
        npc->x = definition->home_x;
        npc->y = definition->home_y;
        npc->z = definition->home_z;
    }
    for (uint8_t i = 0; i < world->session_count; ++i) {
        game_session_init(&sessions[i], world, i);
    }
    return 1;
}

void game_session_start(GameSession* s, net_sock sock, const char* peer_ip)
{
    if (s->active) {
        printf("[%s] replaced by a new game connection\n", s->peer_ip);
        game_session_close(s);
    }
    GameWorld* world = s->world;
    uint8_t slot = s->slot;
    uint16_t generation = (uint16_t)(s->generation + 1);
    if (s->inventory_ready) {
        inventory_state_clear(&s->inventory);
    }
    game_session_init(s, world, slot);
    s->generation = generation;
    s->sock = sock;
    s->active = 1;
    s->login_deadline_ms = net_now_ms() + CLIENT_TIMEOUT_MS;
    strncpy(s->peer_ip, peer_ip, sizeof(s->peer_ip) - 1);
    printf("[%s] game connection\n", s->peer_ip);
}

void game_session_close(GameSession* s)
{
    if (!s->active && !s->logged_in) {
        return;
    }
    if (s->logged_in) {
        leave_game_world(s, 1);
    }
    if (s->active) {
        net_close(s->sock);
        printf("[%s] game connection closed\n", s->peer_ip);
    }
    s->sock = NET_INVALID_SOCK;
    s->active = 0;
    s->logged_in = 0;
    s->dead = 0;
    ++s->generation;
}

static void process_incoming_frame(GameSession* s, uint8_t* body, int len)
{
    uint32_t now = net_now_ms();
    if (s->dead) {
        const uint8_t* payload;
        int n = frame_open(body, len, s->key, &payload);
        if (n < 1) {
            game_session_close(s);
            return;
        }
        if (payload[0] == CLIENT_LOGOUT) {
            game_session_close(s);
        } else if (payload[0] == CLIENT_PING) {
            s->last_activity_ms = now;
        }
        return;
    }
    if (!s->logged_in) {
        handle_game_login(s, body, len);
        return;
    }

    const uint8_t* payload;
    int n = frame_open(body, len, s->key, &payload);
    if (n < 0) {
        printf("[%s] undecryptable packet, closing\n", s->peer_ip);
        game_session_close(s);
        return;
    }
    s->last_activity_ms = now;
    handle_packet(s, payload, n, now);
}

void game_session_on_readable(GameSession* s)
{
    int capacity = (int)sizeof(s->recv_buffer) - (int)s->recv_used;
    int received = net_recv_some(s->sock, s->recv_buffer + s->recv_used,
                                 capacity);
    if (received <= 0) {
        printf("[%s] connection closed by client\n", s->peer_ip);
        game_session_close(s);
        return;
    }
    s->recv_used = (uint16_t)(s->recv_used + received);

    while (s->active) {
        if (s->recv_expected == 0) {
            if (s->recv_used < 2) {
                return;
            }
            int len = s->recv_buffer[0] | (s->recv_buffer[1] << 8);
            if (len < 1 || len > MAX_PACKET_IN) {
                printf("[%s] bad packet length %d, closing\n",
                       s->peer_ip, len);
                game_session_close(s);
                return;
            }
            s->recv_expected = (uint16_t)(len + 2);
        }
        if (s->recv_used < s->recv_expected) {
            return;
        }

        uint16_t frame_size = s->recv_expected;
        process_incoming_frame(s, s->recv_buffer + 2, frame_size - 2);
        if (!s->active) {
            return;
        }

        s->recv_used = (uint16_t)(s->recv_used - frame_size);
        if (s->recv_used != 0) {
            memmove(s->recv_buffer, s->recv_buffer + frame_size,
                    s->recv_used);
        }
        s->recv_expected = 0;
    }
}

static void process_food_regeneration(GameSession* s, uint32_t now)
{
    if (s->food_seconds == 0 ||
        (int32_t)(now - s->next_food_tick_ms) < 0) {
        return;
    }

    uint32_t elapsed = (uint32_t)(now - s->next_food_tick_ms) / 1000u + 1u;
    if (elapsed > s->food_seconds) {
        elapsed = s->food_seconds;
    }
    s->next_food_tick_ms += elapsed * 1000u;
    s->food_seconds = (uint16_t)(s->food_seconds - elapsed);

    uint32_t progress = (uint32_t)s->food_regen_progress + elapsed;
    uint32_t pulses = progress / FOOD_REGEN_SECONDS;
    s->food_regen_progress = (uint8_t)(progress % FOOD_REGEN_SECONDS);
    if (pulses == 0) {
        return;
    }

    uint16_t old_health = s->health;
    uint16_t old_mana = s->mana;
    uint32_t health = (uint32_t)s->health + pulses;
    uint32_t mana = (uint32_t)s->mana + pulses;
    s->health = (uint16_t)(health < s->max_health ? health : s->max_health);
    s->mana = (uint16_t)(mana < s->max_mana ? mana : s->max_mana);
    if (s->health != old_health || s->mana != old_mana) {
        send_stats(s);
        if (s->active && s->logged_in && s->health != old_health) {
            broadcast_health(s);
        }
    }
}

static void process_light_decay(GameSession* s, uint32_t now)
{
    if (s->spell_light_level == 0 || s->light_step_ms == 0 ||
        (int32_t)(now - s->next_light_tick_ms) < 0) {
        return;
    }

    uint32_t steps = (uint32_t)(now - s->next_light_tick_ms) /
                     s->light_step_ms + 1u;
    if (steps >= s->spell_light_level) {
        s->spell_light_level = 0;
        s->spell_light_color = 0;
        s->light_step_ms = 0;
        s->next_light_tick_ms = 0;
    } else {
        s->spell_light_level = (uint8_t)(s->spell_light_level - steps);
        s->next_light_tick_ms += steps * s->light_step_ms;
    }
    refresh_player_light(s);
}

static void broadcast_monster_move(GameWorld* world, int slot,
                                   int ox, int oy, int oz,
                                   int nx, int ny, int nz,
                                   uint8_t old_stack)
{
    Monster* monster = &world->monsters[slot];
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !viewer->logged_in) {
            continue;
        }
        int saw_old = position_visible(viewer, ox, oy, oz);
        int sees_new = position_visible(viewer, nx, ny, nz);
        if (!saw_old && !sees_new) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        if (saw_old && sees_new) {
            nmw_u8(&w, SERVER_CREATURE_MOVE);
            add_position(&w, ox, oy, oz);
            nmw_u8(&w, old_stack);
            add_position(&w, nx, ny, nz);
        } else if (saw_old) {
            nmw_u8(&w, SERVER_TILE_THING_REMOVE);
            add_position(&w, ox, oy, oz);
            nmw_u8(&w, old_stack);
        } else {
            nmw_u8(&w, SERVER_TILE_ITEM_ADD);
            add_position(&w, nx, ny, nz);
            add_monster(&w, viewer, monster, (uint8_t)slot);
        }
        out_send(viewer, &w);
    }
}

static void broadcast_monster_turn(GameWorld* world, int slot, uint8_t dir)
{
    Monster* monster = &world->monsters[slot];
    int stack = tile_stack_position(world, monster->x, monster->y, monster->z,
                                    TILE_THING_MONSTER, (uint8_t)slot);
    if (stack < 0) {
        return;
    }
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !viewer->logged_in ||
            !position_visible(viewer, monster->x, monster->y, monster->z)) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        nmw_u8(&w, SERVER_CREATURE_TURN);
        add_position(&w, monster->x, monster->y, monster->z);
        nmw_u8(&w, (uint8_t)stack);
        nmw_u16(&w, CREATURE_TURN_MARKER);
        nmw_u32(&w, monster->id);
        nmw_u8(&w, dir);
        out_send(viewer, &w);
    }
}

static void turn_monster_toward(GameWorld* world, int slot,
                                const GameSession* target)
{
    Monster* monster = &world->monsters[slot];
    uint8_t dir = calculate_dir_toward(monster->x, monster->y, target->x, target->y, monster->dir);
    if (monster->dir != dir) {
        monster->dir = dir;
        broadcast_monster_turn(world, slot, dir);
    }
}

#define MONSTER_HOME_TICK_MS 1000u
#define MONSTER_HOME_ACTIVATION_RANGE 18
#define MONSTER_HOME_UNLOAD_RANGE 30
#define MONSTER_HOME_RETRY_MS 1000u

static int monster_home_player_distance(const GameWorld* world,
                                        const MonsterHomeDefinition* home,
                                        int maximum)
{
    int best = maximum + 1;
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* player = &world->sessions[i];
        if (!player->active || !player->logged_in || player->dead ||
            player->z != home->z) {
            continue;
        }
        int dx = (int)player->x - (int)home->x;
        int dy = (int)player->y - (int)home->y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        int distance = dx > dy ? dx : dy;
        if (distance < best) {
            best = distance;
        }
    }
    return best;
}

static int tile_visible_to_any_player(const GameWorld* world,
                                      int x, int y, int z)
{
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* player = &world->sessions[i];
        if (player->active && player->logged_in && !player->dead &&
            position_visible(player, x, y, z)) {
            return 1;
        }
    }
    return 0;
}

static int find_home_spawn_point(GameWorld* world,
                                 const MonsterHomeDefinition* home,
                                 const MonsterHomeRuntime* runtime,
                                 int hide_from_players,
                                 uint16_t* result_x, uint16_t* result_y)
{
    int search_radius = runtime->active_monsters == 0
        ? (home->radius < 1 ? home->radius : 1)
        : (home->radius < 10 ? home->radius : 10);
    for (int radius = 0; radius <= search_radius; ++radius) {
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                int edge_x = dx < 0 ? -dx : dx;
                int edge_y = dy < 0 ? -dy : dy;
                if ((edge_x > edge_y ? edge_x : edge_y) != radius) {
                    continue;
                }
                int x = (int)home->x + dx;
                int y = (int)home->y + dy;
                if (!tile_is_walkable(world, x, y, home->z) ||
                    !tile_can_show_creature(world, x, y, home->z) ||
                    tile_has_creature(world, x, y, home->z) ||
                    (hide_from_players &&
                     tile_visible_to_any_player(world, x, y, home->z))) {
                    continue;
                }
                *result_x = (uint16_t)x;
                *result_y = (uint16_t)y;
                return 1;
            }
        }
    }
    return 0;
}

static int natural_monster_count(const GameWorld* world)
{
    int count = 0;
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        if (world->monsters[i].active &&
            world->monsters[i].home_index != MONSTER_HOME_NONE) {
            ++count;
        }
    }
    return count;
}

static int free_monster_slot(const GameWorld* world)
{
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        if (!world->monsters[i].active) {
            return i;
        }
    }
    return -1;
}

static void unload_natural_monster(GameWorld* world, int slot)
{
    Monster* monster = &world->monsters[slot];
    uint16_t home_index = monster->home_index;
    uint32_t id = monster->id;
    int x = monster->x;
    int y = monster->y;
    int z = monster->z;
    if (monster->corpse.type != 0) {
        inventory_release_item(&world->inventory_store, &monster->corpse);
    }
    memset(monster, 0, sizeof(*monster));
    if (home_index < world->monster_home_count) {
        MonsterHomeRuntime* runtime = &world->monster_homes[home_index];
        if (runtime->active_monsters > 0) {
            --runtime->active_monsters;
        }
        if (runtime->active_monsters == 0) {
            memset(runtime, 0, sizeof(*runtime));
        }
    }
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* player = &world->sessions[i];
        if (player->attack_target_id == id) {
            clear_target(player, player->active && player->logged_in);
        }
    }
    broadcast_tile_refresh(world, x, y, z, 0);
}

static void process_monster_homes(GameWorld* world, uint32_t now)
{
    if ((int32_t)(now - world->next_monster_home_tick_ms) < 0) {
        return;
    }
    world->next_monster_home_tick_ms = now + MONSTER_HOME_TICK_MS;

    /* Runtime creatures are streamed by home.  Once every player has left a
     * generous margin, release their rolled corpse trees and let the home be
     * initialized again on the next visit. */
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster* monster = &world->monsters[i];
        if (!monster->active || monster->home_index == MONSTER_HOME_NONE ||
            monster->home_index >= world->monster_home_count) {
            continue;
        }
        const MonsterHomeDefinition* home =
            monster_home_catalog_at(monster->home_index);
        if (!home || monster_home_player_distance(
                world, home, MONSTER_HOME_UNLOAD_RANGE) >
                MONSTER_HOME_UNLOAD_RANGE) {
            unload_natural_monster(world, i);
        }
    }

    for (uint16_t i = 0; i < world->monster_home_count; ++i) {
        const MonsterHomeDefinition* home = monster_home_catalog_at(i);
        MonsterHomeRuntime* runtime = &world->monster_homes[i];
        if (!home || monster_home_player_distance(
                world, home, MONSTER_HOME_ACTIVATION_RANGE) >
                MONSTER_HOME_ACTIVATION_RANGE) {
            continue;
        }
        if (!runtime->initialized) {
            runtime->initialized = 1;
            runtime->initial_spawns_pending = home->maximum;
            runtime->next_spawn_ms = now;
        }
    }

    while (natural_monster_count(world) < MAX_NATURAL_MONSTERS) {
        int slot = free_monster_slot(world);
        int best_home = -1;
        int best_distance = MONSTER_HOME_ACTIVATION_RANGE + 1;
        if (slot < 0) {
            break;
        }
        for (uint16_t i = 0; i < world->monster_home_count; ++i) {
            const MonsterHomeDefinition* home = monster_home_catalog_at(i);
            MonsterHomeRuntime* runtime = &world->monster_homes[i];
            if (!home || !runtime->initialized ||
                runtime->active_monsters >= home->maximum ||
                (runtime->initial_spawns_pending == 0 &&
                 runtime->next_spawn_ms == 0) ||
                (runtime->next_spawn_ms != 0 &&
                 (int32_t)(now - runtime->next_spawn_ms) < 0)) {
                continue;
            }
            int distance = monster_home_player_distance(
                world, home, MONSTER_HOME_ACTIVATION_RANGE);
            if (distance <= MONSTER_HOME_ACTIVATION_RANGE &&
                distance < best_distance) {
                best_home = i;
                best_distance = distance;
            }
        }
        if (best_home < 0) {
            break;
        }

        const MonsterHomeDefinition* home = monster_home_catalog_at(best_home);
        MonsterHomeRuntime* runtime = &world->monster_homes[best_home];
        int initial = runtime->initial_spawns_pending != 0;
        uint16_t x = 0;
        uint16_t y = 0;
        const MonsterDefinition* type =
            monster_catalog_find_race(home->race_number);
        if (!type || !find_home_spawn_point(world, home, runtime, !initial,
                                             &x, &y)) {
            if (initial) {
                runtime->next_spawn_ms = now + MONSTER_HOME_RETRY_MS;
            } else {
                runtime->next_spawn_ms = 0;
                schedule_monster_home_respawn(
                    world, (uint16_t)best_home, now);
            }
            break;
        }
        initialize_monster_at(world, (uint8_t)slot, type, x, y, home->z,
                              (uint16_t)best_home, now);
        ++runtime->active_monsters;
        if (initial) {
            --runtime->initial_spawns_pending;
            runtime->next_spawn_ms = runtime->initial_spawns_pending
                ? now : 0;
            if (runtime->initial_spawns_pending == 0) {
                schedule_monster_home_respawn(
                    world, (uint16_t)best_home, now);
            }
        } else {
            runtime->next_spawn_ms = 0;
            schedule_monster_home_respawn(world, (uint16_t)best_home, now);
        }
        printf("monster home %d spawns %s (%u) at %u,%u,%u\n",
               best_home, type->name,
               (unsigned)world->monsters[slot].id,
               (unsigned)x, (unsigned)y, (unsigned)home->z);
    }
}

#define MONSTER_AWARENESS_RANGE 10
#define MONSTER_AI_INTERVAL_MS 1000u

static int monster_can_target_player(const Monster* monster,
                                     const GameSession* player)
{
    if (!monster || !player || !player->active || !player->logged_in ||
        player->dead || monster->z != player->z) {
        return 0;
    }
    int dx = monster->x > player->x
        ? monster->x - player->x : player->x - monster->x;
    int dy = monster->y > player->y
        ? monster->y - player->y : player->y - monster->y;
    return dx <= MONSTER_AWARENESS_RANGE &&
           dy <= MONSTER_AWARENESS_RANGE;
}

static int monster_is_fleeing(const Monster* monster)
{
    const MonsterDefinition* type = monster && monster->definition
        ? monster->definition : monster_catalog_fallback();
    return type && type->flee_threshold > 0 &&
           monster->health <= (uint32_t)type->flee_threshold;
}

static uint8_t choose_monster_strategy(GameWorld* world,
                                       const MonsterDefinition* type)
{
    uint32_t total = 0;
    for (int i = 0; i < 4; ++i) {
        if (type->strategy[i] > 0) {
            total += (uint32_t)type->strategy[i];
        }
    }
    if (total == 0) {
        return 0;
    }
    uint32_t roll = world_random(world) % total;
    for (uint8_t i = 0; i < 4; ++i) {
        uint32_t weight = type->strategy[i] > 0
            ? (uint32_t)type->strategy[i] : 0u;
        if (roll < weight) {
            return i;
        }
        roll -= weight;
    }
    return 0;
}

static uint8_t acquire_monster_target(GameWorld* world,
                                      const Monster* monster)
{
    uint8_t best = 0xFF;
    const MonsterDefinition* type = monster && monster->definition
        ? monster->definition : monster_catalog_fallback();
    if (!world || !monster || !type) {
        return best;
    }
    uint8_t strategy = choose_monster_strategy(world, type);
    uint32_t best_value = strategy == 2 ? 0u : 0xFFFFFFFFu;
    uint32_t candidates = 0;
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* player = &world->sessions[i];
        if (!monster_can_target_player(monster, player)) {
            continue;
        }
        int dx = monster->x > player->x
            ? monster->x - player->x : player->x - monster->x;
        int dy = monster->y > player->y
            ? monster->y - player->y : player->y - monster->y;
        uint32_t value;
        if (strategy == 1) {
            value = player->health;
        } else if (strategy == 2) {
            value = monster->damage_by_slot[i];
        } else if (strategy == 3) {
            ++candidates;
            if (world_random(world) % candidates == 0) {
                best = (uint8_t)i;
            }
            continue;
        } else {
            value = (uint32_t)(dx + dy);
        }
        if (best == 0xFF ||
            (strategy == 2 ? value > best_value : value < best_value)) {
            best = (uint8_t)i;
            best_value = value;
        }
    }
    return best;
}

static void move_monster_for_target(GameWorld* world, int slot,
                                    GameSession* target, uint32_t now,
                                    int fleeing)
{
    Monster* monster = &world->monsters[slot];
    if ((int32_t)(now - monster->next_step_ms) < 0) {
        return;
    }
    monster->next_step_ms = now + MONSTER_STEP_MS;
    if (!fleeing &&
        positions_adjacent(monster->x, monster->y, monster->z,
                           target->x, target->y, target->z)) {
        turn_monster_toward(world, slot, target);
        return;
    }
    if (monster->z != target->z) {
        return;
    }

    static const int8_t candidates[4][2] = {
        {0, -1}, {1, 0}, {0, 1}, {-1, 0}
    };
    int current_x = monster->x > target->x
        ? monster->x - target->x : target->x - monster->x;
    int current_y = monster->y > target->y
        ? monster->y - target->y : target->y - monster->y;
    int current_distance = current_x > current_y ? current_x : current_y;
    int selected = -1;
    int selected_distance = fleeing ? current_distance : 0x7FFFFFFF;
    for (int i = 0; i < 4; ++i) {
        int nx = monster->x + candidates[i][0];
        int ny = monster->y + candidates[i][1];
        if (monster->home_index < world->monster_home_count) {
            const MonsterHomeDefinition* home =
                monster_home_catalog_at(monster->home_index);
            if (home) {
                int home_dx = nx - (int)home->x;
                int home_dy = ny - (int)home->y;
                if (home_dx < 0) home_dx = -home_dx;
                if (home_dy < 0) home_dy = -home_dy;
                if (home_dx > home->radius || home_dy > home->radius) {
                    continue;
                }
            }
        }
        if (!tile_is_walkable(world, nx, ny, monster->z) ||
            !tile_can_show_creature(world, nx, ny, monster->z) ||
            tile_has_creature(world, nx, ny, monster->z)) {
            continue;
        }
        int distance_x = nx > target->x ? nx - target->x : target->x - nx;
        int distance_y = ny > target->y ? ny - target->y : target->y - ny;
        int distance = distance_x > distance_y ? distance_x : distance_y;
        if ((!fleeing && distance < selected_distance) ||
            (fleeing && distance > selected_distance)) {
            selected = i;
            selected_distance = distance;
        }
    }
    if (selected < 0 ||
        (!fleeing && selected_distance >= current_distance)) {
        return;
    }

    int old_stack = tile_stack_position(world, monster->x, monster->y,
                                        monster->z, TILE_THING_MONSTER,
                                        (uint8_t)slot);
    if (old_stack < 0) {
        return;
    }
    int ox = monster->x;
    int oy = monster->y;
    int oz = monster->z;
    int nx = monster->x + candidates[selected][0];
    int ny = monster->y + candidates[selected][1];
    monster->x = (uint16_t)nx;
    monster->y = (uint16_t)ny;
    if (candidates[selected][0] > 0) monster->dir = DIR_EAST;
    else if (candidates[selected][0] < 0) monster->dir = DIR_WEST;
    else if (candidates[selected][1] > 0) monster->dir = DIR_SOUTH;
    else monster->dir = DIR_NORTH;
    broadcast_monster_move(world, slot, ox, oy, oz, nx, ny, oz,
                           (uint8_t)old_stack);
    if (!fleeing && positions_adjacent(nx, ny, oz, target->x, target->y, target->z)) {
        turn_monster_toward(world, slot, target);
    }
}

static void monster_attack_player(GameWorld* world, Monster* monster,
                                  GameSession* victim, uint32_t now)
{
    if ((int32_t)(now - monster->next_attack_ms) < 0) {
        return;
    }
    if (!positions_adjacent(monster->x, monster->y, monster->z,
                            victim->x, victim->y, victim->z)) {
        monster->next_attack_ms = now + MONSTER_STEP_MS;
        return;
    }
    int slot = (int)(monster - world->monsters);
    turn_monster_toward(world, slot, victim);
    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
    const MonsterDefinition* type = monster->definition
        ? monster->definition : monster_catalog_fallback();
    uint32_t skill = type->fist_fighting > 0
        ? (uint32_t)type->fist_fighting : 0u;
    uint32_t attack = type->attack > 0 ? (uint32_t)type->attack : 0u;
    InventoryCombatStats defense_stats = inventory_combat_stats(&victim->inventory);
    int can_defend = (int32_t)(now - victim->next_defense_ms) >= 0;
    CombatDamageResult result = combat_resolve_melee(
        skill, attack, COMBAT_FIGHT_BALANCED,
        can_defend ? victim->skills[defense_stats.defense_skill] : 0,
        can_defend ? defense_stats.defense + 1u : 0,
        player_defense_mode(victim), defense_stats.armor, 0,
        combat_random_rolls(world));
    if (can_defend) {
        victim->next_defense_ms = now + COMBAT_INTERVAL_MS;
    }
    if (can_defend && defense_stats.has_shield &&
        result.block_type == COMBAT_BLOCK_DEFENSE) {
        advance_player_skill(victim, COMBAT_SKILL_SHIELDING, 1);
    }
    if (result.damage > 0) {
        apply_player_damage(victim, result.damage, now);
    } else {
        broadcast_magic_effect(victim, victim->x, victim->y, victim->z,
                               EFFECT_PUFF);
    }
}

void game_world_tick(GameWorld* world, uint32_t now)
{
    if (!world) {
        return;
    }
    release_stale_npc_focus(world, now);
    process_item_decay(world, now);
    for (int i = 0; i < WORLD_ITEM_CHANGE_CAPACITY; ++i) {
        WorldItemChange* change = &world->item_changes[i];
        if (!change->active || change->expires_at_ms == 0 ||
            (int32_t)(now - change->expires_at_ms) < 0) {
            continue;
        }
        uint16_t target = world_map_expire_target(change->current_id);
        int x = change->x;
        int y = change->y;
        int z = change->z;
        if (!target || target == change->original_id) {
            memset(change, 0, sizeof(*change));
        } else {
            change->current_id = target;
            change->expires_at_ms = world_item_change_deadline(
                now, world_map_total_expire_time(target));
        }
        broadcast_tile_refresh(world, x, y, z, 0);
    }
    process_monster_homes(world, now);
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster* monster = &world->monsters[i];
        if (!monster->active) {
            continue;
        }
        if (monster->target_slot >= world->session_count ||
            !monster_can_target_player(
                monster, &world->sessions[monster->target_slot])) {
            monster->target_slot = 0xFF;
        }
        if ((int32_t)(now - monster->next_ai_ms) >= 0) {
            const MonsterDefinition* type = monster->definition
                ? monster->definition : monster_catalog_fallback();
            monster->next_ai_ms = now + MONSTER_AI_INTERVAL_MS;
            if (monster->target_slot != 0xFF && type->lose_target > 0 &&
                world_random(world) % 100u < (uint32_t)type->lose_target) {
                monster->target_slot = 0xFF;
            }
            if (monster->target_slot == 0xFF) {
                monster->target_slot = acquire_monster_target(world, monster);
            }
        }
        if (monster->target_slot == 0xFF) {
            continue;
        }
        GameSession* target = &world->sessions[monster->target_slot];
        int fleeing = monster_is_fleeing(monster);
        move_monster_for_target(world, i, target, now, fleeing);
        const MonsterDefinition* type = monster->definition
            ? monster->definition : monster_catalog_fallback();
        if (monster->active && !fleeing && type->fist_fighting > 0) {
            monster_attack_player(world, monster, target, now);
        }
    }
}

int game_world_timeout_ms(const GameWorld* world, uint32_t now)
{
    int wait = 1000;
    if (!world) {
        return wait;
    }
    if (world->next_monster_home_tick_ms != 0) {
        int32_t homes = (int32_t)(world->next_monster_home_tick_ms - now);
        if (homes < wait) wait = homes;
    }
    if (world->next_item_decay_ms != 0) {
        int32_t decay = (int32_t)(world->next_item_decay_ms - now);
        if (decay < wait) wait = decay;
    }
    for (int i = 0; i < WORLD_ITEM_CHANGE_CAPACITY; ++i) {
        const WorldItemChange* change = &world->item_changes[i];
        if (change->active && change->expires_at_ms != 0) {
            int32_t expire = (int32_t)(change->expires_at_ms - now);
            if (expire < wait) wait = expire;
        }
    }
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        const Monster* monster = &world->monsters[i];
        if (!monster->active) {
            continue;
        }
        int32_t ai = (int32_t)(monster->next_ai_ms - now);
        if (ai < wait) wait = ai;
        if (monster->target_slot >= world->session_count) {
            continue;
        }
        int32_t step = (int32_t)(monster->next_step_ms - now);
        if (step < wait) wait = step;
        const MonsterDefinition* type = monster->definition
            ? monster->definition : monster_catalog_fallback();
        if (!monster_is_fleeing(monster) && type->fist_fighting > 0) {
            int32_t attack = (int32_t)(monster->next_attack_ms - now);
            if (attack < wait) wait = attack;
        }
    }
    return wait < 0 ? 0 : wait;
}

void game_session_tick(GameSession* s, uint32_t now)
{
    if (!s->active) {
        return;
    }
    if (s->dead) {
        if ((int32_t)(now - s->death_disconnect_ms) >= 0) {
            game_session_close(s);
        }
        return;
    }
    if (!s->logged_in) {
        if ((int32_t)(now - s->login_deadline_ms) >= 0) {
            printf("[%s] game login timed out\n", s->peer_ip);
            game_session_close(s);
        }
        return;
    }
    if ((int32_t)(now - s->last_activity_ms) >= PLAYER_IDLE_TIMEOUT_MS) {
        printf("[%s] %s timed out waiting for client traffic\n",
               s->peer_ip, s->name);
        game_session_close(s);
        return;
    }
    process_walk_queue(s, now);
    if (!s->active || !s->logged_in) {
        return;
    }
    process_chase(s, now);
    if (!s->active || !s->logged_in) {
        return;
    }
    process_food_regeneration(s, now);
    if (!s->active || !s->logged_in) {
        return;
    }
    process_light_decay(s, now);
    if (!s->active || !s->logged_in) {
        return;
    }
    player_attack_target(s, now);
    if (!s->active || !s->logged_in) {
        return;
    }
    if (s->active && (int32_t)(now - s->next_ping_ms) >= 0) {
        NetMsgWriter w;
        out_begin(&w);
        nmw_u8(&w, SERVER_PING);
        out_send(s, &w);
        s->next_ping_ms = now + PING_INTERVAL_MS;
    }
}

int game_session_timeout_ms(const GameSession* s, uint32_t now)
{
    if (!s->active) {
        return 1000;
    }
    if (s->dead) {
        int32_t dead = (int32_t)(s->death_disconnect_ms - now);
        if (dead < 0) {
            return 0;
        }
        return dead < 1000 ? (int)dead : 1000;
    }
    if (!s->logged_in) {
        int32_t login = (int32_t)(s->login_deadline_ms - now);
        if (login < 0) {
            return 0;
        }
        return login < 1000 ? (int)login : 1000;
    }
    int32_t wait = (int32_t)(s->next_ping_ms - now);
    int32_t idle = (int32_t)(s->last_activity_ms + PLAYER_IDLE_TIMEOUT_MS - now);
    if (idle < wait) {
        wait = idle;
    }
    if (s->walk_count > 0 ||
        (s->chase_mode && s->attack_target_id != 0)) {
        int32_t step = (int32_t)(s->next_step_ms - now);
        if (step < wait) {
            wait = step;
        }
    }
    if (s->attack_target_id != 0) {
        int32_t attack = (int32_t)(s->next_attack_ms - now);
        if (attack < wait) {
            wait = attack;
        }
    }
    if (s->food_seconds > 0) {
        int32_t food = (int32_t)(s->next_food_tick_ms - now);
        if (food < wait) {
            wait = food;
        }
    }
    if (s->spell_light_level > 0 && s->light_step_ms > 0) {
        int32_t light = (int32_t)(s->next_light_tick_ms - now);
        if (light < wait) {
            wait = light;
        }
    }
    if (wait < 0) {
        wait = 0;
    }
    if (wait > 1000) {
        wait = 1000;
    }
    return (int)wait;
}
