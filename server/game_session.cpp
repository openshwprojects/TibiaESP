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
#include "perf.h"
#include "rsa.h"
#include "spells.h"
#include "world_map.h"

#include <stdarg.h>
#include "player_store.h"
#include "houses.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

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
#define CLIENT_TRADE_REQUEST    0x7D
#define CLIENT_TRADE_LOOK       0x7E
#define CLIENT_TRADE_ACCEPT     0x7F
#define CLIENT_TRADE_CANCEL     0x80
#define CLIENT_USE_ITEM         0x82
#define CLIENT_USE_ITEM_EX      0x83
#define CLIENT_USE_ON_CREATURE  0x84    /* CUseOnCreature (battle list) */
#define CLIENT_ROTATE_ITEM      0x85    /* CTurnObject */
#define CLIENT_CLOSE_CONTAINER  0x87
#define CLIENT_UP_CONTAINER     0x88
#define CLIENT_EDIT_TEXT        0x89
#define CLIENT_EDIT_LIST        0x8A    /* CEditList: u8 type, u32 id, text */
#define CLIENT_LOOK             0x8C
#define CLIENT_SAY              0x96
#define CLIENT_CHANNELS_REQUEST 0x97    /* CipSoft CGetChannels */
#define CLIENT_OPEN_CHANNEL     0x98    /* CJoinChannel: u16 id */
#define CLIENT_CLOSE_CHANNEL    0x99    /* CLeaveChannel: u16 id */
#define CLIENT_OPEN_PRIVATELOG  0x9A    /* CPrivateChannel: string name */
#define CLIENT_CREATE_CHANNEL   0xAA    /* COpenChannel: own private channel */
#define CLIENT_CHANNEL_INVITE   0xAB    /* CInviteToChannel: string name */
#define CLIENT_CHANNEL_EXCLUDE  0xAC    /* CExcludeFromChannel: string name */
#define CLIENT_PROCESS_REPORT   0x9B    /* GM: CProcessRequest */
#define CLIENT_REMOVE_REPORT    0x9C    /* GM: CRemoveRequest */
#define CLIENT_CANCEL_REPORT    0x9D    /* CCancelRequest */
#define CLIENT_FIGHT_MODES      0xA0
#define CLIENT_ATTACK           0xA1
#define CLIENT_FOLLOW           0xA2
#define CLIENT_INVITE_PARTY     0xA3
#define CLIENT_JOIN_PARTY       0xA4
#define CLIENT_REVOKE_PARTY     0xA5
#define CLIENT_PASS_PARTY       0xA6
#define CLIENT_LEAVE_PARTY      0xA7
#define CLIENT_SHARED_EXP       0xA8
#define CLIENT_CANCEL_TARGET    0xBE
#define CLIENT_REFRESH_TILE     0xC9    /* CRefreshField: position */
#define CLIENT_REFRESH_CONTAINER 0xCA
#define CLIENT_REQUEST_OUTFIT   0xD2
#define CLIENT_SET_OUTFIT       0xD3
#define CLIENT_VIP_ADD          0xDC
#define CLIENT_VIP_REMOVE       0xDD
#define CLIENT_BUG_REPORT       0xE6    /* CBugReport: text */
#define CLIENT_RULE_VIOLATION   0xE7    /* CRuleViolation (GM report dialog) */
#define CLIENT_DEBUG_ASSERT     0xE8    /* CErrorFileEntry: 4 strings */

/* server -> client */
#define SERVER_INIT             0x0A
#define SERVER_LOGIN_ERROR      0x14
#define SERVER_WAITING_LIST     0x16    /* string, u8 seconds until retry */
#define WAITING_LIST_RETRY_SECONDS 15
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
#define SERVER_TRADE_OWN        0x7D
#define SERVER_TRADE_COUNTERPART 0x7E
#define SERVER_TRADE_CLOSE      0x7F
#define SERVER_WORLD_LIGHT      0x82
#define SERVER_MAGIC_EFFECT     0x83
#define SERVER_ANIMATED_TEXT    0x84
#define SERVER_DISTANCE_SHOOT   0x85
#define SERVER_CREATURE_HEALTH  0x8C
#define SERVER_CREATURE_LIGHT   0x8D
#define SERVER_CREATURE_OUTFIT  0x8E
#define SERVER_CREATURE_SPEED   0x8F
#define SERVER_CREATURE_SKULL   0x90
#define SERVER_CREATURE_SHIELD  0x91
#define SERVER_TEXT_WINDOW      0x96
#define SERVER_EDIT_LIST        0x97    /* CipSoft SendEditList: house lists */
#define SERVER_STATS            0xA0
#define SERVER_SKILLS           0xA1
#define SERVER_ICONS            0xA2
#define SERVER_CANCEL_TARGET    0xA3

#define ICON_POISON             0x0001
#define ICON_BURN               0x0002
#define ICON_ENERGY             0x0004
#define ICON_DRUNK              0x0008
#define ICON_MANASHIELD         0x0010
#define ICON_PARALYZE           0x0020
#define ICON_HASTE              0x0040
#define ICON_SWORDS             0x0080
#define ICON_PZ                 0x2000
#define ICON_PZBLOCK            0x4000
#define SERVER_CREATURE_SPEAK   0xAA
#define SERVER_CHANNELS_LIST    0xAB
#define SERVER_OPEN_CHANNEL     0xAC
#define SERVER_OPEN_PRIVATELOG  0xAD
#define SERVER_OPEN_OWN_CHANNEL 0xB2
#define SERVER_CLOSE_CHANNEL    0xB3

/* Channel ids exactly as CipSoft's GetChannelName() numbers them. */
#define CHANNEL_GUILD           0
#define CHANNEL_GAMEMASTER      1
#define CHANNEL_TUTOR           2
#define CHANNEL_RULE_VIOLATIONS 3
#define CHANNEL_GAME_CHAT       4
#define CHANNEL_TRADE           5
#define CHANNEL_RL_CHAT         6
#define CHANNEL_HELP            7
#define CHANNEL_FIRST_PRIVATE   8       /* 8 + owner session slot */
#define CHANNEL_CREATE_PRIVATE  0xFFFF  /* "Private Chat Channel" dialog row */

static int channel_joined(const GameSession* s, uint16_t id);
#define SERVER_TEXT_MESSAGE     0xB4
#define SERVER_CANCEL_WALK      0xB5
#define SERVER_OPEN_OUTFIT_DIALOG 0xC8
#define SERVER_VIP_ENTRY        0xD2
#define SERVER_VIP_LOGIN        0xD3
#define SERVER_VIP_LOGOUT       0xD4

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
#define TALKTYPE_MONSTER_YELL   0x11

/* Internal 7.72 effect ids. The protocol sends each value plus one. */
#define EFFECT_BLOOD            0x00
#define EFFECT_PUFF             0x02
#define EFFECT_EXPLOSION_AREA   0x04
#define EFFECT_FIRE_AREA        0x06
#define EFFECT_YELLOW_RINGS     0x07
#define EFFECT_TELEPORT         0x0A
#define EFFECT_MAGIC_ENERGY     0x0C
#define EFFECT_COUNT            25

#define MISSILE_SPEAR           1
#define MISSILE_BOLT            2
#define MISSILE_ARROW           3
#define MISSILE_FIRE            4
#define MISSILE_ENERGY          5
#define MISSILE_POISON_ARROW    6
#define MISSILE_BURST_ARROW     7
#define MISSILE_THROWING_STAR   8
#define MISSILE_THROWING_KNIFE  9
#define MISSILE_SMALL_STONE     10
#define MISSILE_SUDDEN_DEATH    11
#define MISSILE_LARGE_ROCK      12
#define MISSILE_SNOWBALL        13
#define MISSILE_POWER_BOLT      14
#define MISSILE_POISON          15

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
static void cancel_trade(GameSession* s);
static uint32_t world_random(GameWorld* world);
static void apply_player_damage(GameSession* victim, uint32_t damage,
                                uint32_t now);
static void apply_player_damage_from(GameSession* victim, GameSession* attacker,
                                     uint32_t damage, uint32_t now);
static void broadcast_magic_effect(GameSession* source, int x, int y, int z,
                                   uint8_t effect);
static void broadcast_magic_effect_world(GameWorld* world, int x, int y, int z,
                                         uint8_t effect);
static int transform_world_item(GameWorld* world, int x, int y, int z,
                                uint8_t item_index, uint16_t from_id,
                                uint16_t to_id, uint32_t now);
static void remove_dead_monster(GameWorld* world, int slot, GameSession* killer, uint32_t now);
static void broadcast_monster_health(GameWorld* world, const Monster* monster);
static void broadcast_animated_damage(GameWorld* world, int x, int y, int z, uint32_t damage);
static Monster* monster_by_id(GameWorld* world, uint32_t id, int* slot_out);
static GameSession* player_by_creature_id(GameWorld* world, uint32_t creature_id);
static int is_player_online_by_creature_id(GameWorld* world, uint32_t creature_id);
static GameSession* find_player_at(GameWorld* world, int x, int y, int z);
static Monster* find_monster_at(GameWorld* world, int x, int y, int z, int* slot_out);
static void apply_combat_damage_at(GameSession* attacker, int x, int y, int z, uint32_t damage, uint32_t now);
static void floor_remove_world(GameWorld* world, int index);

/* ---- logging ------------------------------------------------------------ */

/* Per-action trace lines (every step, spell, container, spawn). On the
 * ESP32 every console line costs real time, so they are off there by
 * default; "verbose" on the serial console or TIBIAESP_TRACE=0/1 on a PC
 * switches them. */
static int g_trace_enabled = LOG_TRACE_DEFAULT;

void game_set_trace_logging(int enabled)
{
    g_trace_enabled = enabled ? 1 : 0;
}

int game_trace_logging(void)
{
    return g_trace_enabled;
}

static void trace(const char* format, ...)
{
    if (!g_trace_enabled) {
        return;
    }
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

/* ---- outgoing packets --------------------------------------------------- */

static void out_begin(NetMsgWriter* w)
{
    nmw_init(w, g_out + FRAME_HEADER_BYTES,
             MAX_GAME_PACKET_OUT - FRAME_HEADER_BYTES - FRAME_PADDING_BYTES);
}

static int flush_session_output(GameSession* s)
{
    if (s->out_pending_len == 0) {
        return 1;
    }
    int len = s->out_pending_len;
    s->out_pending_len = 0;
    if (!s->active) {
        return 0;
    }
    uint32_t t0 = perf_now_us();
    int n = frame_seal(s->out_pending, len, s->key);
    int sent = net_send_all(s->sock, s->out_pending, n, CLIENT_SEND_TIMEOUT_MS);
    perf_add(PERF_FLUSH, perf_now_us() - t0);
    perf_add_bytes((uint32_t)n, 1);
    if (!sent) {
        printf("[%s] send failed, closing\n", s->peer_ip);
        game_session_close(s);
        return 0;
    }
    return 1;
}

/* Queue one finished message for s. It joins the player's pending frame,
 * which game_world_flush() seals and sends once per main-loop round. */
static int out_send(GameSession* s, NetMsgWriter* w)
{
    if (w->error) {
        printf("[%s] outgoing packet too large, closing\n", s->peer_ip);
        game_session_close(s);
        return 0;
    }
    if (!s->active) {
        return 0;
    }
    if (s->out_pending_len + w->len > GAME_OUT_COALESCE_BYTES &&
        !flush_session_output(s)) {
        return 0;
    }
    if (w->len > GAME_OUT_COALESCE_BYTES) {
        /* A message larger than the buffer goes out on its own. */
        int n = frame_seal(g_out, w->len, s->key);
        if (!net_send_all(s->sock, g_out, n, CLIENT_SEND_TIMEOUT_MS)) {
            printf("[%s] send failed, closing\n", s->peer_ip);
            game_session_close(s);
            return 0;
        }
        return 1;
    }
    memcpy(s->out_pending + FRAME_HEADER_BYTES + s->out_pending_len,
           w->buf, (size_t)w->len);
    s->out_pending_len = (uint16_t)(s->out_pending_len + w->len);
    return 1;
}

static void add_position(NetMsgWriter* w, int x, int y, int z)
{
    nmw_u16(w, (uint16_t)x);
    nmw_u16(w, (uint16_t)y);
    nmw_u8(w, (uint8_t)z);
}

/* ---- the world ----------------------------------------------------------- */

static inline uint64_t spatial_tile_bit(int x, int y)
{
    return static_cast<uint64_t>(1) << (((x * 37) ^ y) & 63);
}

static void recalc_floor_masks(GameWorld* world)
{
    if (!world) return;
    uint16_t z_mask = 0;
    uint64_t h_mask = 0;
    for (int i = 0; i < world->floor_count; ++i) {
        const FloorItem* fi = &world->floor_items[i];
        if (fi->z < 16) {
            z_mask |= (uint16_t)(1u << fi->z);
            h_mask |= spatial_tile_bit(fi->x, fi->y);
        }
    }
    world->floor_z_mask = z_mask;
    world->floor_hash_mask = h_mask;
}

static int get_tile(const GameWorld* world, int x, int y, int z,
                    WorldMapTile* tile)
{
    if (world_map_enabled()) {
        if (!world_map_get_tile(x, y, z, tile)) {
            return 0;
        }
        if (world && world->item_change_limit > 0 && z >= 0 && z < 16 &&
            (world->item_change_z_mask & (1u << z)) &&
            (world->item_change_hash_mask & spatial_tile_bit(x, y))) {
            for (int i = 0; i < (int)world->item_change_limit; ++i) {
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
    if (world && world->floor_count > 0 && z >= 0 && z < 16 &&
        (world->floor_z_mask & (1u << z)) &&
        (world->floor_hash_mask & spatial_tile_bit(x, y))) {
        for (int i = 0; i < world->floor_count; ++i) {
            const FloorItem* fi = &world->floor_items[i];
            if (fi->x == x && fi->y == y && fi->z == z) {
                uint16_t ft = fi->item.type;
                if (ft != 3497 && ft != 2593 && ft != 3981 &&
                    (world_map_item_type_flags(ft) & WORLD_MAP_ITEM_BLOCKS)) {
                    return 0;
                }
            }
        }
    }
    return 1;
}

static int tile_walkable_for_creature(const GameWorld* world, int x, int y, int z)
{
    WorldMapTile tile;
    if (!get_tile(world, x, y, z, &tile)) {
        return 0;
    }
    int before_count = 0;
    for (int i = 0; i < tile.count; ++i) {
        uint8_t flags = tile.items[i].flags;
        if (flags & WORLD_MAP_ITEM_BLOCKS) {
            return 0;
        }
        if (flags & WORLD_MAP_ITEM_BEFORE_CREATURE) {
            ++before_count;
        }
    }
    if (before_count >= WORLD_MAP_TILE_ITEMS) {
        return 0;
    }
    if (world && world->floor_count > 0 && z >= 0 && z < 16 &&
        (world->floor_z_mask & (1u << z)) &&
        (world->floor_hash_mask & spatial_tile_bit(x, y))) {
        for (int i = 0; i < world->floor_count; ++i) {
            const FloorItem* fi = &world->floor_items[i];
            if (fi->x == x && fi->y == y && fi->z == z) {
                uint16_t ft = fi->item.type;
                if (ft != 3497 && ft != 2593 && ft != 3981 &&
                    (world_map_item_type_flags(ft) & WORLD_MAP_ITEM_BLOCKS)) {
                    return 0;
                }
            }
        }
    }
    return 1;
}

static int tile_is_protection_zone(const GameWorld* world, int x, int y, int z)
{
    (void)world;
    if (z != 7 && z != 8) return 0;
    if (z == 7) {
        if (x >= 32095 && x <= 32105 && y >= 32200 && y <= 32208) return 1; /* Rookgaard temple */
        if (x >= 32365 && x <= 32375 && y >= 32235 && y <= 32245) return 1; /* Thais temple */
        if (x >= 32340 && x <= 32355 && y >= 32220 && y <= 32235) return 1; /* Thais depot */
        if (x >= 32356 && x <= 32365 && y >= 31780 && y <= 31788) return 1; /* Carlin temple */
        if (x >= 32335 && x <= 32348 && y >= 31775 && y <= 31788) return 1; /* Carlin depot */
        if (x >= 32950 && x <= 32960 && y >= 32070 && y <= 32080) return 1; /* Venore temple */
        if (x >= 33210 && x <= 33220 && y >= 31810 && y <= 31820) return 1; /* Edron temple */
    } else {
        if (x >= 32645 && x <= 32655 && y >= 31910 && y <= 31920) return 1; /* Kazordoon temple */
    }
    return 0;
}

static int pvp_combat_allowed(const GameSession* a, const GameSession* b)
{
    if (!a || !b || !a->world || !b->world) return 0;
    if (tile_is_protection_zone(a->world, a->x, a->y, a->z)) return 0;
    if (tile_is_protection_zone(b->world, b->x, b->y, b->z)) return 0;
    return 1;
}

static int is_player_pz_locked(const GameSession* s, uint32_t now)
{
    if (!s) return 0;
    return (s->skull != SKULL_NONE || (int32_t)(s->infight_deadline_ms - now) > 0);
}

int player_is_invisible(const GameSession* s)
{
    if (!s || !s->active || !s->logged_in || s->dead) return 0;
    if (s->inventory.slots[9].type == ITEM_STEALTH_RING_ACTIVE) return 1;
    if (s->invisible_until_ms && (int32_t)(s->invisible_until_ms - net_now_ms()) > 0) return 1;
    return 0;
}

int player_has_magic_shield(const GameSession* s)
{
    if (!s || !s->active || !s->logged_in || s->dead) return 0;
    if (s->inventory.slots[9].type == ITEM_ENERGY_RING_ACTIVE) return 1;
    if (s->magic_shield_until_ms && (int32_t)(s->magic_shield_until_ms - net_now_ms()) > 0) return 1;
    return 0;
}

int player_is_paralyzed(const GameSession* s)
{
    if (!s || !s->active || !s->logged_in || s->dead) return 0;
    return (s->paralyze_until_ms && (int32_t)(s->paralyze_until_ms - net_now_ms()) > 0);
}

int player_is_drunk(const GameSession* s)
{
    if (!s || !s->active || !s->logged_in || s->dead) return 0;
    if (s->inventory.slots[9].type == ITEM_DWARVEN_RING_ACTIVE) return 0;
    return (s->drunk_until_ms && (int32_t)(s->drunk_until_ms - net_now_ms()) > 0);
}

static uint8_t calculate_player_icons(const GameSession* s, uint32_t now)
{
    if (!s) return 0;
    uint8_t icons = 0;
    if (s->poison_ticks > 0) icons |= ICON_POISON;
    if (s->burn_ticks > 0)   icons |= ICON_BURN;
    if (s->energy_ticks > 0) icons |= ICON_ENERGY;
    if (player_is_drunk(s))  icons |= ICON_DRUNK;
    if (player_has_magic_shield(s)) icons |= ICON_MANASHIELD;
    if (player_is_paralyzed(s)) icons |= ICON_PARALYZE;
    if (s->haste_until_ms && (int32_t)(s->haste_until_ms - now) > 0) icons |= ICON_HASTE;
    if ((s->infight_deadline_ms && (int32_t)(s->infight_deadline_ms - now) > 0) ||
        is_player_pz_locked(s, now)) {
        icons |= ICON_SWORDS;
    }
    return icons;
}

/* Conditions call this whenever they might have changed an icon; only an
 * actual change costs a packet. */
static void send_icons(GameSession* s)
{
    if (!s || !s->active || !s->logged_in) return;
    uint8_t icons = calculate_player_icons(s, net_now_ms());
    if (s->icons_sent_valid && s->icons_sent == icons) {
        return;
    }
    s->icons_sent = icons;
    s->icons_sent_valid = 1;
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_ICONS);
    nmw_u8(&w, icons);
    out_send(s, &w);
}

static inline uint64_t slot_bit(uint8_t idx)
{
    return static_cast<uint64_t>(1) << (idx & 63u);
}

static uint8_t get_player_skull_for(const GameSession* viewer, const GameSession* subject)
{
    if (!subject) return SKULL_NONE;
    if (subject->skull == SKULL_RED) return SKULL_RED;
    if (subject->skull == SKULL_WHITE) return SKULL_WHITE;

    if (viewer && viewer != subject) {
        if (viewer->attacked_by_players_mask & slot_bit(subject->slot)) {
            return SKULL_YELLOW;
        }
    }
    return SKULL_NONE;
}

static int party_joined_member_count(const GameWorld* world, uint8_t leader_slot)
{
    if (!world || leader_slot >= world->session_count) return 0;
    int count = 0;
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* other = &world->sessions[i];
        if (other->active && other->logged_in && other->slot != leader_slot &&
            other->party_leader_slot == leader_slot) {
            count++;
        }
    }
    return count;
}

static uint8_t get_player_shield_for(const GameSession* viewer, const GameSession* subject)
{
    if (!viewer || !subject) return SHIELD_NONE;

    if (viewer->party_leader_slot != 0xFF &&
        viewer->party_leader_slot == subject->party_leader_slot &&
        viewer->world) {
        int joined = party_joined_member_count(viewer->world, viewer->party_leader_slot);
        if (joined > 0) {
            const GameSession* leader = &viewer->world->sessions[viewer->party_leader_slot];
            uint8_t shared = (leader && leader->active && leader->party_shared_exp) ? 1 : 0;
            if (subject->slot == subject->party_leader_slot) {
                return shared ? SHIELD_YELLOW_SHAREDEXP : SHIELD_YELLOW;
            } else {
                return shared ? SHIELD_BLUE_SHAREDEXP : SHIELD_BLUE;
            }
        } else {
            if (subject->slot == subject->party_leader_slot) {
                return SHIELD_WHITEYELLOW;
            }
        }
    }

    if (viewer->party_invites_mask & slot_bit(subject->slot)) {
        return SHIELD_WHITEYELLOW;
    }
    if (subject->party_invites_mask & slot_bit(viewer->slot)) {
        return SHIELD_WHITEBLUE;
    }

    return SHIELD_NONE;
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

static void write_outfit_bytes(NetMsgWriter* w, uint16_t look_type,
                               uint8_t head, uint8_t body, uint8_t legs,
                               uint8_t feet, uint16_t look_item)
{
    nmw_u16(w, look_type);
    if (look_type != 0) {
        nmw_u8(w, head);
        nmw_u8(w, body);
        nmw_u8(w, legs);
        nmw_u8(w, feet);
    } else {
        nmw_u16(w, look_item);
    }
}

static void write_player_outfit(NetMsgWriter* w, const GameSession* subject)
{
    if (player_is_invisible(subject)) {
        write_outfit_bytes(w, 0, 0, 0, 0, 0, 0);
    } else if (subject->illusion_until_ms != 0 &&
               (int32_t)(subject->illusion_until_ms - net_now_ms()) > 0) {
        write_outfit_bytes(w, subject->illusion_looktype,
                           subject->illusion_colors[0],
                           subject->illusion_colors[1],
                           subject->illusion_colors[2],
                           subject->illusion_colors[3],
                           subject->illusion_lookitem);
    } else {
        write_outfit_bytes(w, subject->looktype ? subject->looktype : PLAYER_LOOKTYPE,
                           subject->look_head, subject->look_body,
                           subject->look_legs, subject->look_feet, 0);
    }
}

static void add_creature(NetMsgWriter* w, GameSession* viewer,
                         const GameSession* subject)
{
    uint64_t mask = slot_bit(subject->player_index);
    if (viewer->known_players & mask) {
        nmw_u16(w, CREATURE_KNOWN);
        nmw_u32(w, subject->creature_id);
    } else {
        nmw_u16(w, CREATURE_UNKNOWN);
        nmw_u32(w, 0);                      /* no creature to forget */
        nmw_u32(w, subject->creature_id);
        nmw_string(w, subject->name);
        viewer->known_players |= mask;
    }
    nmw_u8(w, health_percent(subject));
    nmw_u8(w, subject->dir);
    write_player_outfit(w, subject);
    nmw_u8(w, subject->light_level);
    nmw_u8(w, subject->light_color);
    nmw_u16(w, subject->speed ? subject->speed : PLAYER_SPEED);
    nmw_u8(w, get_player_skull_for(viewer, subject));   /* skull */
    nmw_u8(w, get_player_shield_for(viewer, subject));  /* party shield */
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
    write_outfit_bytes(w, type->outfit.look_type,
                       type->outfit.colors[0], type->outfit.colors[1],
                       type->outfit.colors[2], type->outfit.colors[3],
                       type->outfit.look_item);
    nmw_u8(w, 0);                           /* light level */
    nmw_u8(w, 0);                           /* light color */
    uint32_t speed = type->speed > 0 ? (uint32_t)type->speed : 1u;
    nmw_u16(w, (uint16_t)(speed > 0xFFFFu ? 0xFFFFu : speed));
    nmw_u8(w, 0);                           /* skull */
    nmw_u8(w, 0);                           /* party shield */
}

static void add_npc(NetMsgWriter* w, GameSession* viewer,
                    const Npc* npc, uint16_t npc_slot)
{
    const NpcDefinition* type = npc->definition;
    uint64_t mask = static_cast<uint64_t>(1) << (npc_slot & 63);
    if (viewer->known_npcs[npc_slot >> 6] & mask) {
        nmw_u16(w, CREATURE_KNOWN);
        nmw_u32(w, npc->id);
    } else {
        nmw_u16(w, CREATURE_UNKNOWN);
        nmw_u32(w, 0);                      /* stable NPC slot forgets nobody */
        nmw_u32(w, npc->id);
        nmw_string(w, type->name);
        viewer->known_npcs[npc_slot >> 6] |= mask;
    }
    nmw_u8(w, 100);                         /* NPCs are not combat targets */
    nmw_u8(w, npc->dir);
    write_outfit_bytes(w, type->outfit.look_type,
                       type->outfit.colors[0], type->outfit.colors[1],
                       type->outfit.colors[2], type->outfit.colors[3],
                       type->outfit.look_item);
    nmw_u8(w, 0);                           /* light level */
    nmw_u8(w, 0);                           /* light color */
    nmw_u16(w, type->speed ? type->speed : 1);
    nmw_u8(w, 0);                           /* skull */
    nmw_u8(w, 0);                           /* party shield */
}

static void add_world_item(NetMsgWriter* w, const WorldMapItem* item)
{
    nmw_u16(w, world_map_item_disguise_target(item->id));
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
    uint16_t index;
};

static void get_npc_x_range(const GameWorld* world, int z,
                            int min_x, int max_x,
                            int* out_start, int* out_end)
{
    if (!world || world->npc_count == 0 || z < 0 || z >= 16) {
        *out_start = 0;
        *out_end = 0;
        return;
    }
    if (world->npc_moved) {
        *out_start = 0;
        *out_end = (int)world->npc_count;
        return;
    }
    int lo = (int)world->npc_z_start[z];
    int hi = (int)world->npc_z_end[z];
    int left = lo, right = hi;
    while (left < right) {
        int mid = (left + right) >> 1;
        if ((int)world->npcs[mid].x < min_x) {
            left = mid + 1;
        } else {
            right = mid;
        }
    }
    int s_idx = left;
    right = hi;
    while (left < right) {
        int mid = (left + right) >> 1;
        if ((int)world->npcs[mid].x <= max_x) {
            left = mid + 1;
        } else {
            right = mid;
        }
    }
    *out_start = s_idx;
    *out_end = left;
}

static int compose_tile(const GameWorld* world, int x, int y, int z,
                        const WorldMapTile* tile, TileThing things[WORLD_MAP_TILE_ITEMS])
{
    int count = 0;
    for (int i = 0; i < tile->count && count < WORLD_MAP_TILE_ITEMS; ++i) {
        if (tile->items[i].id != 0 &&
            (tile->items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE)) {
            things[count].kind = TILE_THING_WORLD;
            things[count++].index = (uint16_t)i;
        }
    }
    uint64_t tile_bit = spatial_tile_bit(x, y);
    if (world->fast_floor_active && world->fast_floor_z == z) {
        if (world->fast_floor_p_hash & tile_bit) {
            for (int k = 0; k < world->fast_floor_p_count && count < WORLD_MAP_TILE_ITEMS; ++k) {
                uint8_t idx = world->fast_floor_players[k];
                const GameSession* player = &world->sessions[idx];
                if (player->x == x && player->y == y) {
                    things[count].kind = TILE_THING_PLAYER;
                    things[count++].index = idx;
                }
            }
        }
    } else {
        for (int i = 0; i < world->session_count && count < WORLD_MAP_TILE_ITEMS; ++i) {
            const GameSession* player = &world->sessions[i];
            if (player->logged_in && player->x == x && player->y == y && player->z == z) {
                things[count].kind = TILE_THING_PLAYER;
                things[count++].index = (uint16_t)i;
            }
        }
    }
    int npc_start = 0, npc_end = 0;
    get_npc_x_range(world, z, x, x, &npc_start, &npc_end);
    for (int i = npc_start; i < npc_end && count < WORLD_MAP_TILE_ITEMS; ++i) {
        const Npc* npc = &world->npcs[i];
        if (npc->active && npc->x == x && npc->y == y && npc->z == z) {
            things[count].kind = TILE_THING_NPC;
            things[count++].index = (uint16_t)i;
        }
    }
    if (world->fast_floor_active && world->fast_floor_z == z) {
        if (world->fast_floor_m_hash & tile_bit) {
            for (int k = 0; k < world->fast_floor_m_count && count < WORLD_MAP_TILE_ITEMS; ++k) {
                uint8_t idx = world->fast_floor_monsters[k];
                const Monster* monster = &world->monsters[idx];
                if (monster->x == x && monster->y == y) {
                    things[count].kind = TILE_THING_MONSTER;
                    things[count++].index = idx;
                }
            }
        }
    } else {
        for (int i = 0; i < MAX_MONSTERS && count < WORLD_MAP_TILE_ITEMS; ++i) {
            const Monster* monster = &world->monsters[i];
            if (monster->active && monster->x == x && monster->y == y &&
                monster->z == z) {
                things[count].kind = TILE_THING_MONSTER;
                things[count++].index = (uint16_t)i;
            }
        }
    }
    if (world->floor_count > 0 && z >= 0 && z < 16 &&
        (world->floor_z_mask & (1u << z)) &&
        (world->floor_hash_mask & tile_bit)) {
        for (int i = world->floor_count - 1;
             i >= 0 && count < WORLD_MAP_TILE_ITEMS; --i) {
            if (floor_item_at(&world->floor_items[i], x, y, z)) {
                things[count].kind = TILE_THING_FLOOR;
                things[count++].index = (uint16_t)i;
            }
        }
    }
    for (int i = 0; i < tile->count && count < WORLD_MAP_TILE_ITEMS; ++i) {
        if (tile->items[i].id != 0 &&
            !(tile->items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE)) {
            things[count].kind = TILE_THING_WORLD;
            things[count++].index = (uint16_t)i;
        }
    }
    return count;
}

static void write_composed_tile(NetMsgWriter* w, GameSession* viewer,
                                const WorldMapTile* tile,
                                const TileThing* things, int count)
{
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
                        (uint8_t)thing->index);
        } else {
            inventory_write_item(w, &viewer->world->floor_items[thing->index].item);
        }
    }
}

static void add_tile(NetMsgWriter* w, GameSession* viewer, int x, int y, int z,
                     const WorldMapTile* tile)
{
    TileThing things[WORLD_MAP_TILE_ITEMS];
    int count = compose_tile(viewer->world, x, y, z, tile, things);
    write_composed_tile(w, viewer, tile, things, count);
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
    WorldMapTile tile;
    TileThing things[WORLD_MAP_TILE_ITEMS];
    int count = 0;
    int cached = 0;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !position_visible(viewer, x, y, z) ||
            viewer == exclude) {
            continue;
        }
        if (!cached) {
            if (!get_tile(world, x, y, z, &tile)) {
                return;
            }
            count = compose_tile(world, x, y, z, &tile, things);
            cached = 1;
        }
        NetMsgWriter w;
        out_begin(&w);
        nmw_u8(&w, SERVER_TILE_REFRESH);
        add_position(&w, x, y, z);
        write_composed_tile(&w, viewer, &tile, things, count);
        nmw_u8(&w, 0);
        nmw_u8(&w, 0xFF);
        if (!out_send(viewer, &w)) {
            cached = 0;
        }
    }
}

static int tile_stack_position(const GameWorld* world, int x, int y, int z,
                               uint8_t kind, uint16_t index)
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
    GameWorld* world = s->world;
    int min_x = x + offset;
    int max_x = min_x + width - 1;
    int min_y = y + offset;
    int max_y = min_y + height - 1;
    uint64_t p_hash = 0;
    uint64_t m_hash = 0;
    uint8_t p_count = 0;
    uint16_t m_count = 0;
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* p = &world->sessions[i];
        if (p->logged_in && p->z == z &&
            p->x >= min_x && p->x <= max_x &&
            p->y >= min_y && p->y <= max_y) {
            p_hash |= spatial_tile_bit(p->x, p->y);
            world->fast_floor_players[p_count++] = (uint8_t)i;
        }
    }
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        const Monster* m = &world->monsters[i];
        if (m->active && m->z == z &&
            m->x >= min_x && m->x <= max_x &&
            m->y >= min_y && m->y <= max_y) {
            m_hash |= spatial_tile_bit(m->x, m->y);
            world->fast_floor_monsters[m_count++] = (uint8_t)i;
        }
    }
    world->fast_floor_active = 1;
    world->fast_floor_z = (uint8_t)z;
    world->fast_floor_p_count = p_count;
    world->fast_floor_m_count = m_count;
    world->fast_floor_p_hash = p_hash;
    world->fast_floor_m_hash = m_hash;

    for (int nx = 0; nx < width; ++nx) {
        for (int ny = 0; ny < height; ++ny) {
            int tx = x + nx + offset;
            int ty = y + ny + offset;
            WorldMapTile tile;
            if (get_tile(world, tx, ty, z, &tile)) {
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
    world->fast_floor_active = 0;
}

/* Map description of a width x height area whose top-left tile is x, y on
 * the floor z, including the floors the client can see above/below it. */
static void add_map_impl(NetMsgWriter* w, GameSession* s, int x, int y, int z, int width, int height);

static void add_map(NetMsgWriter* w, GameSession* s, int x, int y, int z, int width, int height)
{
    uint32_t t0 = perf_now_us();
    add_map_impl(w, s, x, y, z, width, height);
    perf_add(PERF_MAP_DESCRIPTION, perf_now_us() - t0);
}

static void add_map_impl(NetMsgWriter* w, GameSession* s, int x, int y, int z, int width, int height)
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

static uint8_t get_player_effective_skill(const GameSession* s, uint8_t skill_idx)
{
    if (!s || skill_idx >= SKILL_COUNT) return 10;
    uint32_t skill = s->skills[skill_idx];
    if (s->inventory.slots[9].type != 0) {
        const RingDefinition* def = ring_definition_by_active(s->inventory.slots[9].type);
        if (def) {
            if (def->effect_kind == RING_EFFECT_SKILL_FIST && skill_idx == 0) {
                skill += (uint32_t)def->skill_bonus;
            } else if (def->effect_kind == RING_EFFECT_SKILL_CLUB && skill_idx == 1) {
                skill += (uint32_t)def->skill_bonus;
            } else if (def->effect_kind == RING_EFFECT_SKILL_SWORD && skill_idx == 2) {
                skill += (uint32_t)def->skill_bonus;
            } else if (def->effect_kind == RING_EFFECT_SKILL_AXE && skill_idx == 3) {
                skill += (uint32_t)def->skill_bonus;
            }
        }
    }
    return (uint8_t)(skill > 255u ? 255u : skill);
}

static void add_skills(NetMsgWriter* w, const GameSession* s)
{
    nmw_u8(w, SERVER_SKILLS);
    for (int i = 0; i < SKILL_COUNT; ++i) {
        nmw_u8(w, get_player_effective_skill(s, (uint8_t)i));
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

static void broadcast_outfit(GameSession* subject)
{
    subject->outfit_invisible_shown = (uint8_t)(player_is_invisible(subject) ? 1 : 0);
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < subject->world->session_count; ++i) {
            GameSession* viewer = &subject->world->sessions[i];
            if ((viewer == subject) != (pass == 1) || !viewer->active ||
                !position_visible(viewer, subject->x, subject->y, subject->z)) {
                continue;
            }
            NetMsgWriter w;
            out_begin(&w);
            nmw_u8(&w, SERVER_CREATURE_OUTFIT);
            nmw_u32(&w, subject->creature_id);
            write_player_outfit(&w, subject);
            out_send(viewer, &w);
        }
    }
}

static uint16_t calculate_player_speed(const GameSession* s)
{
    if (!s) return PLAYER_SPEED;
    if (player_is_paralyzed(s)) {
        return 40;
    }
    uint32_t speed = (uint32_t)PLAYER_SPEED + 2u * (s->level > 1 ? (uint32_t)(s->level - 1) : 0u);
    if (s->haste_until_ms && (int32_t)(s->haste_until_ms - net_now_ms()) > 0) {
        speed += s->haste_speed_bonus;
    }
    if (s->inventory.slots[9].type == ITEM_TIME_RING_ACTIVE) {
        speed += 30u;
    }
    return (uint16_t)(speed > 0xFFFFu ? 0xFFFFu : speed);
}

static void refresh_player_equipment_modifiers(GameSession* s)
{
    if (!s || !s->inventory_ready) return;
    uint32_t now = net_now_ms();
    int ring_mutated = 0;

    /* 1. Ring slot (Slot 9) */
    InventoryItem* ring = &s->inventory.slots[9];
    if (ring->type != 0) {
        const RingDefinition* inact = ring_definition_by_inactive(ring->type);
        if (inact) {
            ring->type = inact->active_id;
            if (ring->expires_at_ms == 0) {
                ring->expires_at_ms = now + inact->duration_sec * 1000u;
            } else {
                ring->expires_at_ms = now + ring->expires_at_ms;
            }
            ring_mutated = 1;
        }
    }

    /* 2. Deactivate any active ring in slots 1..8, 10 */
    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        if (slot == 9) continue;
        InventoryItem* it = &s->inventory.slots[slot];
        if (it->type != 0) {
            const RingDefinition* act = ring_definition_by_active(it->type);
            if (act) {
                it->type = act->inactive_id;
                int32_t rem = (int32_t)(it->expires_at_ms - now);
                it->expires_at_ms = rem > 0 ? (uint32_t)rem : 0;
                ring_mutated = 1;
            }
        }
    }

    /* 3. Deactivate any active ring in carried containers */
    if (s->inventory.store) {
        for (int c = 0; c < INVENTORY_CONTAINER_COUNT; ++c) {
            InventoryContainer* cnt = &s->inventory.store->containers[c];
            if (!cnt->used) continue;
            for (uint8_t i = 0; i < cnt->size; ++i) {
                const RingDefinition* act = ring_definition_by_active(cnt->items[i].type);
                if (act) {
                    cnt->items[i].type = act->inactive_id;
                    int32_t rem = (int32_t)(cnt->items[i].expires_at_ms - now);
                    cnt->items[i].expires_at_ms = rem > 0 ? (uint32_t)rem : 0;
                    ring_mutated = 1;
                }
            }
        }
    }

    /* 4. Speed modifier (Time Ring) */
    uint16_t new_speed = calculate_player_speed(s);
    if (new_speed != s->speed) {
        s->speed = new_speed;
        if (s->active && s->logged_in) {
            broadcast_speed(s);
        }
    }

    /* 5. Invisibility modifier (Stealth Ring): spectators only need a new
     * outfit when the equipment change toggled invisibility. */
    if (s->active && s->logged_in &&
        s->outfit_invisible_shown != (player_is_invisible(s) ? 1 : 0)) {
        broadcast_outfit(s);
    }

    /* 6. Dwarven ring immunity */
    if (s->inventory.slots[9].type == ITEM_DWARVEN_RING_ACTIVE) {
        s->drunk_until_ms = 0;
    }
    if (s->active && s->logged_in) {
        if (ring_mutated) {
            send_skills(s);
        }
        send_icons(s);
    }
}

static void process_active_rings(GameSession* s, uint32_t now)
{
    if (!s || !s->active || !s->logged_in || s->dead) {
        return;
    }
    InventoryItem* ring = &s->inventory.slots[9];
    if (ring->type == 0) {
        return;
    }
    const RingDefinition* def = ring_definition_by_active(ring->type);
    if (!def) {
        return;
    }

    /* Check expiration */
    if (ring->expires_at_ms != 0 && (int32_t)(now - ring->expires_at_ms) >= 0) {
        memset(ring, 0, sizeof(*ring));
        refresh_player_equipment_modifiers(s);
        NetMsgWriter w;
        out_begin(&w);
        inventory_write_state(&s->inventory, &w);
        add_stats(&w, s);
        nmw_u8(&w, SERVER_TEXT_MESSAGE);
        nmw_u8(&w, MESSAGE_EVENT_DEFAULT);
        nmw_string(&w, "The ring lost its magic and disappeared.");
        out_send(s, &w);
        return;
    }

    /* RoH & Life ring active regeneration */
    if (def->effect_kind == RING_EFFECT_REGEN_ROH) {
        /* 1 HP every 1s, 1 Mana every 1s */
        if ((int32_t)(now - s->next_ring_hp_tick_ms) >= 0) {
            s->next_ring_hp_tick_ms = now + 1000u;
            if (s->health < s->max_health) {
                s->health++;
                send_stats(s);
                broadcast_health(s);
            }
        }
        if ((int32_t)(now - s->next_ring_mana_tick_ms) >= 0) {
            s->next_ring_mana_tick_ms = now + 1000u;
            if (s->mana < s->max_mana) {
                s->mana++;
                send_stats(s);
            }
        }
    } else if (def->effect_kind == RING_EFFECT_REGEN_LIFE) {
        /* 1 HP every 6s, 1 Mana every 3s */
        if ((int32_t)(now - s->next_ring_hp_tick_ms) >= 0) {
            s->next_ring_hp_tick_ms = now + 6000u;
            if (s->health < s->max_health) {
                s->health++;
                send_stats(s);
                broadcast_health(s);
            }
        }
        if ((int32_t)(now - s->next_ring_mana_tick_ms) >= 0) {
            s->next_ring_mana_tick_ms = now + 3000u;
            if (s->mana < s->max_mana) {
                s->mana++;
                send_stats(s);
            }
        }
    }
}

static void send_creature_skull(GameSession* viewer, uint32_t creature_id, uint8_t skull)
{
    if (!viewer || !viewer->active || !viewer->logged_in) return;
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_CREATURE_SKULL);
    nmw_u32(&w, creature_id);
    nmw_u8(&w, skull);
    out_send(viewer, &w);
}

static void broadcast_creature_skull(GameSession* subject)
{
    if (!subject || !subject->world) return;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < subject->world->session_count; ++i) {
            GameSession* viewer = &subject->world->sessions[i];
            if ((viewer == subject) != (pass == 1) || !viewer->active || !viewer->logged_in ||
                !position_visible(viewer, subject->x, subject->y, subject->z)) {
                continue;
            }
            uint8_t skull = get_player_skull_for(viewer, subject);
            send_creature_skull(viewer, subject->creature_id, skull);
        }
    }
}

static void send_creature_shield(GameSession* viewer, uint32_t creature_id, uint8_t shield)
{
    if (!viewer || !viewer->active || !viewer->logged_in) return;
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_CREATURE_SHIELD);
    nmw_u32(&w, creature_id);
    nmw_u8(&w, shield);
    out_send(viewer, &w);
}

static void broadcast_creature_shield(GameSession* subject)
{
    if (!subject || !subject->world) return;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < subject->world->session_count; ++i) {
            GameSession* viewer = &subject->world->sessions[i];
            if ((viewer == subject) != (pass == 1) || !viewer->active || !viewer->logged_in ||
                !position_visible(viewer, subject->x, subject->y, subject->z)) {
                continue;
            }
            uint8_t shield = get_player_shield_for(viewer, subject);
            send_creature_shield(viewer, subject->creature_id, shield);
        }
    }
}

static void broadcast_party_shields(GameWorld* world)
{
    if (!world) return;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* s = &world->sessions[i];
        if (s->active && s->logged_in) {
            broadcast_creature_shield(s);
        }
    }
}

static void send_vip_entry(GameSession* s, uint32_t creature_id, const char* name, uint8_t is_online)
{
    if (!s || !s->active || !s->logged_in) return;
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_VIP_ENTRY);
    nmw_u32(&w, creature_id);
    nmw_string(&w, name);
    nmw_u8(&w, is_online);
    out_send(s, &w);
}

static void send_vip_status(GameSession* s, uint32_t creature_id, int is_login)
{
    if (!s || !s->active || !s->logged_in) return;
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, is_login ? SERVER_VIP_LOGIN : SERVER_VIP_LOGOUT);
    nmw_u32(&w, creature_id);
    out_send(s, &w);
}

static void broadcast_vip_status(GameSession* s, int is_login)
{
    if (!s || !s->world) return;
    for (int i = 0; i < s->world->session_count; ++i) {
        GameSession* other = &s->world->sessions[i];
        if (other != s && other->active && other->logged_in) {
            for (uint8_t v = 0; v < other->vip_count; ++v) {
                if (other->vip_entries[v].creature_id == s->creature_id) {
                    send_vip_status(other, s->creature_id, is_login);
                    break;
                }
            }
        }
    }
}

static void broadcast_vip_login(GameSession* s)
{
    broadcast_vip_status(s, 1);
}

static void broadcast_vip_logout(GameSession* s)
{
    broadcast_vip_status(s, 0);
}

static void send_outfit_dialog(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_OPEN_OUTFIT_DIALOG);
    nmw_u16(&w, s->looktype ? s->looktype : PLAYER_LOOKTYPE);
    nmw_u8(&w, s->look_head);
    nmw_u8(&w, s->look_body);
    nmw_u8(&w, s->look_legs);
    nmw_u8(&w, s->look_feet);
    if (s->looktype >= 136 && s->looktype <= 142) {
        nmw_u16(&w, 136);
        nmw_u16(&w, 139);
    } else {
        nmw_u16(&w, 128);
        nmw_u16(&w, 131);
    }
    out_send(s, &w);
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
    int npc_start = 0, npc_end = 0;
    get_npc_x_range(world, z, x, x, &npc_start, &npc_end);
    for (int i = npc_start; i < npc_end; ++i) {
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
    int base_x = START_X;
    int base_y = START_Y;
    int base_z = GROUND_FLOOR;
    if (s->player_index < ACCOUNT_COUNT && s->world->characters[s->player_index].initialized) {
        CharacterRuntimeState* ch = &s->world->characters[s->player_index];
        if (ch->respawn_pending) {
            base_x = ch->temple_x ? ch->temple_x : START_X;
            base_y = ch->temple_y ? ch->temple_y : START_Y;
            base_z = ch->temple_z ? ch->temple_z : GROUND_FLOOR;
        } else if (ch->x != 0 && ch->y != 0) {
            base_x = ch->x;
            base_y = ch->y;
            base_z = ch->z;
        }
    }
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        int x = base_x + offsets[i][0];
        int y = base_y + offsets[i][1];
        if (tile_walkable_for_creature(s->world, x, y, (uint8_t)base_z) &&
            !tile_has_creature(s->world, x, y, (uint8_t)base_z)) {
            s->x = (uint16_t)x;
            s->y = (uint16_t)y;
            s->z = (uint8_t)base_z;
            return 1;
        }
    }
    /* Expanding ring search for crowded spawns (50+ players in same temple) */
    for (int r = 2; r <= 7; ++r) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (dx > -r && dx < r && dy > -r && dy < r) {
                    continue;
                }
                int x = base_x + dx;
                int y = base_y + dy;
                if (tile_walkable_for_creature(s->world, x, y, (uint8_t)base_z) &&
                    !tile_has_creature(s->world, x, y, (uint8_t)base_z)) {
                    s->x = (uint16_t)x;
                    s->y = (uint16_t)y;
                    s->z = (uint8_t)base_z;
                    return 1;
                }
            }
        }
    }
    /* Fallback: allow stacking on a walkable spawn tile if area is 100% full */
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        int x = base_x + offsets[i][0];
        int y = base_y + offsets[i][1];
        if (tile_walkable_for_creature(s->world, x, y, (uint8_t)base_z)) {
            s->x = (uint16_t)x;
            s->y = (uint16_t)y;
            s->z = (uint8_t)base_z;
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

int initialize_character(GameWorld* world, uint8_t player_index)
{
    if (!world || player_index >= ACCOUNT_COUNT) {
        return 0;
    }
    CharacterRuntimeState* character = &world->characters[player_index];
    if (character->initialized) {
        return character->inventory_ready;
    }

    if (player_store_load(world, player_index)) {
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
    character->looktype = PLAYER_LOOKTYPE;
    character->temple_x = START_X;
    character->temple_y = START_Y;
    character->temple_z = GROUND_FLOOR;
    character->inventory_ready = (uint8_t)inventory_state_init(
        &character->inventory, &world->inventory_store);
    if (!character->inventory_ready) {
        return 0;
    }
    InventoryItem depot_chest;
    if (inventory_make_container(&world->inventory_store, 3502, 0, 0, &depot_chest)) {
        character->depot_container_id = depot_chest.container;
        InventoryItem locker;
        if (inventory_make_container(&world->inventory_store, 3497, &depot_chest, 1, &locker)) {
            character->locker_container_id = locker.container;
        }
    }
    character->skull = SKULL_NONE;
    character->skull_deadline_ms = 0;
    character->unjustified_kills = 0;
    character->vip_count = 0;
    character->blessings = BLESSING_NONE;
    character->bank_balance = 0;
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
    s->looktype = character->looktype ? character->looktype : PLAYER_LOOKTYPE;
    s->dir = character->dir;
    s->vocation = character->vocation;
    s->temple_x = character->temple_x ? character->temple_x : START_X;
    s->temple_y = character->temple_y ? character->temple_y : START_Y;
    s->temple_z = character->temple_z ? character->temple_z : GROUND_FLOOR;
    memcpy(s->quests_completed, character->quests_completed, sizeof(s->quests_completed));
    memcpy(s->quest_stage_ids, character->quest_stage_ids, sizeof(s->quest_stage_ids));
    memcpy(s->quest_stage_vals, character->quest_stage_vals, sizeof(s->quest_stage_vals));
    memcpy(s->spells_known, character->spells_known, sizeof(s->spells_known));
    s->depot_container_id = character->depot_container_id;
    s->locker_container_id = character->locker_container_id;
    s->trade_partner_slot = 0xFF;
    s->trade_state = 0;
    s->trade_count = 0;
    s->icons_sent_valid = 0;
    s->outfit_invisible_shown = 0;
    s->joined_channels_mask = 0;
    s->owns_private_channel = 0;
    s->private_invited_mask = 0;
    s->private_joined_mask = 0;
    s->skull = character->skull;
    s->skull_deadline_ms = character->skull_deadline_ms;
    s->unjustified_kills = character->unjustified_kills;
    s->infight_deadline_ms = 0;
    s->attacked_by_players_mask = 0;
    s->party_leader_slot = 0xFF;
    s->party_invites_mask = 0;
    s->party_invited_by_mask = 0;
    s->party_shared_exp = 0;
    s->vip_count = character->vip_count > MAX_VIP_ENTRIES ? MAX_VIP_ENTRIES : character->vip_count;
    memcpy(s->vip_entries, character->vip_entries, sizeof(s->vip_entries));
    s->blessings = character->blessings;
    s->bank_balance = character->bank_balance;
    memcpy(s->guild_name, character->guild_name, sizeof(s->guild_name));
    memcpy(s->guild_rank, character->guild_rank, sizeof(s->guild_rank));
    memcpy(s->guild_nick, character->guild_nick, sizeof(s->guild_nick));
    memcpy(s->guild_invited_to, character->guild_invited_to, sizeof(s->guild_invited_to));
    if (character->respawn_pending) {
        s->health = s->max_health;
        s->mana = s->max_mana;
        s->food_seconds = 0;
        s->food_regen_progress = 0;
        character->respawn_pending = 0;
    }

    s->inventory = character->inventory;
    s->inventory_ready = 1;
    s->speed = calculate_player_speed(s);
    s->next_ring_hp_tick_ms = 0;
    s->next_ring_mana_tick_ms = 0;
    refresh_player_equipment_modifiers(s);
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

    character->x = s->x;
    character->y = s->y;
    character->z = s->z;
    character->dir = s->dir;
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
    character->looktype = s->looktype;
    character->vocation = s->vocation;
    character->temple_x = s->temple_x;
    character->temple_y = s->temple_y;
    character->temple_z = s->temple_z;
    memcpy(character->quests_completed, s->quests_completed, sizeof(character->quests_completed));
    memcpy(character->quest_stage_ids, s->quest_stage_ids, sizeof(character->quest_stage_ids));
    memcpy(character->quest_stage_vals, s->quest_stage_vals, sizeof(character->quest_stage_vals));
    memcpy(character->spells_known, s->spells_known, sizeof(character->spells_known));
    character->depot_container_id = s->depot_container_id;
    character->locker_container_id = s->locker_container_id;
    character->skull = s->skull;
    character->skull_deadline_ms = s->skull_deadline_ms;
    character->unjustified_kills = s->unjustified_kills;
    character->vip_count = s->vip_count;
    memcpy(character->vip_entries, s->vip_entries, sizeof(character->vip_entries));
    character->blessings = s->blessings;
    character->bank_balance = s->bank_balance;
    memcpy(character->guild_name, s->guild_name, sizeof(character->guild_name));
    memcpy(character->guild_rank, s->guild_rank, sizeof(character->guild_rank));
    memcpy(character->guild_nick, s->guild_nick, sizeof(character->guild_nick));
    memcpy(character->guild_invited_to, s->guild_invited_to, sizeof(character->guild_invited_to));

    if (s->inventory_ready) {
        character->inventory = s->inventory;
        if (character->inventory.slots[9].type != 0) {
            const RingDefinition* act = ring_definition_by_active(character->inventory.slots[9].type);
            if (act) {
                uint32_t now = net_now_ms();
                int32_t rem = (int32_t)(character->inventory.slots[9].expires_at_ms - now);
                character->inventory.slots[9].expires_at_ms = rem > 0 ? (uint32_t)rem : 0;
                character->inventory.slots[9].type = act->inactive_id;
            }
        }
        for (int window = 0; window < INVENTORY_WINDOW_COUNT; ++window) {
            character->inventory.open[window] = INVENTORY_NO_CONTAINER;
            character->inventory.open_anchor[window] = INVENTORY_NO_CONTAINER;
        }
        character->inventory_ready = 1;
    }
    player_store_save(s->world, s->player_index);
    player_store_save_house_items(s->world);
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

    if (block[0] != 0) {
        printf("[%s] RSA block does not start with 0x00, closing\n", s->peer_ip);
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
    uint32_t login_now = net_now_ms();
    const char* blocked = login_guard_check(s->peer_ip, account, login_now);
    if (blocked) {
        printf("[%s] -> rejected: %s\n", s->peer_ip, blocked);
        send_login_error(s, blocked);
        game_session_close(s);
        return;
    }
    const AccountRecord* record =
        account_authenticate_character(account, password, name);
    if (!record) {
        login_guard_result(s->peer_ip, account, 0, login_now);
        printf("[%s] -> rejected: wrong account, password or character\n", s->peer_ip);
        send_login_error(s, "Accountnumber or password is not correct.");
        game_session_close(s);
        return;
    }
    login_guard_result(s->peer_ip, account, 1, login_now);
    for (int i = 0; i < s->world->session_count; ++i) {
        GameSession* other = &s->world->sessions[i];
        if (other == s || !other->logged_in) {
            continue;
        }
        if (other->player_index == record->player_index) {
            printf("[%s] -> rejected: character already online\n", s->peer_ip);
            send_login_error(s, "This character is already logged in.");
            game_session_close(s);
            return;
        }
        if (ONE_CHARACTER_PER_ACCOUNT && other->account_number == record->number) {
            /* CipSoft: one character per account in the world at a time */
            printf("[%s] -> rejected: another character of account %u is online\n",
                   s->peer_ip, (unsigned)record->number);
            send_login_error(s, "You may only login with one character\nof your account at the same time.");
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
    if (!initialize_character(s->world, record->player_index)) {
        printf("[%s] -> rejected: world container pool exhausted\n", s->peer_ip);
        send_login_error(s, "The game world cannot initialize that character.");
        game_session_close(s);
        return;
    }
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
        for (uint8_t v = 0; v < s->vip_count; ++v) {
            uint8_t online = is_player_online_by_creature_id(s->world, s->vip_entries[v].creature_id) ? 1 : 0;
            send_vip_entry(s, s->vip_entries[v].creature_id, s->vip_entries[v].name, online);
        }
        broadcast_vip_login(s);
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
    trace("[%s] %s requests %s at %u,%u,%u (queue %d, wait %d ms)\n",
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
static void advance_player_skill(GameSession* player, uint8_t skill, uint32_t tries);
static void register_pvp_combat(GameSession* attacker, GameSession* victim, uint32_t now);
static int execute_moveuse_coord_rules(GameSession* s, int x, int y, int z,
                                       uint16_t item_id, uint8_t trigger, uint32_t now);

struct TeleportPortalDef {
    uint16_t src_x, src_y;
    uint8_t src_z;
    uint16_t dest_x, dest_y;
    uint8_t dest_z;
};

static const TeleportPortalDef g_teleport_portals[] = {
    {32233, 32276, 9, 32225, 32275, 10}, /* Rookgaard tomb exit / entrance */
    {32225, 32276, 10, 32232, 32276, 9},
    {32089, 32171, 9, 32081, 32172, 9},  /* Academy basement */
    {32082, 32171, 9, 32090, 32172, 9},
    {33236, 31659, 13, 33212, 31671, 13} /* The Annihilator exit */
};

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

static int apply_tile_hazard(GameSession* s, uint16_t tid, int nx, int ny, int z, uint32_t now)
{
    /* Fire field (2118..2120, 1487..1495) */
    if ((tid >= 2118 && tid <= 2120) || (tid >= 1487 && tid <= 1495)) {
        apply_player_damage(s, 20, now);
        broadcast_magic_effect(s, nx, ny, z, 15);
        s->burn_ticks = 5;
        s->burn_damage = 10;
        s->next_burn_ms = now + 3000;
        return 1;
    }
    /* Poison field (2123..2125, 1496..1504) */
    if ((tid >= 2123 && tid <= 2125) || (tid >= 1496 && tid <= 1504)) {
        apply_player_damage(s, 20, now);
        broadcast_magic_effect(s, nx, ny, z, 14);
        s->poison_ticks = 8;
        s->poison_damage = 5;
        s->next_poison_ms = now + 4000;
        return 1;
    }
    /* Energy field (2127, 1505..1510) */
    if (tid == 2127 || (tid >= 1505 && tid <= 1510)) {
        apply_player_damage(s, 30, now);
        broadcast_magic_effect(s, nx, ny, z, 11);
        s->energy_ticks = 4;
        s->energy_damage = 25;
        s->next_energy_ms = now + 2500;
        return 1;
    }
    return 0;
}

/* Move one tile and send the creature move plus the newly visible map
 * row/column, exactly the way the client expects it. */
static void do_step(GameSession* s, uint8_t dir, uint32_t now)
{
    if (s->trade_partner_slot != 0xFF) {
        cancel_trade(s);
    }
    if (player_is_drunk(s) && ((rand() % 4) == 0)) {
        static const uint8_t drunk_dirs[4] = { DIR_NORTH, DIR_EAST, DIR_SOUTH, DIR_WEST };
        dir = drunk_dirs[rand() % 4];
    }
    int dx, dy;
    direction_delta(dir, &dx, &dy);

    int ox = s->x, oy = s->y, z = s->z;
    int nx = ox + dx, ny = oy + dy;
    if (!tile_walkable_for_creature(s->world, nx, ny, z) ||
        tile_has_creature(s->world, nx, ny, z)) {
        s->walk_count = 0;
        trace("[%s] %s cannot walk to %d,%d,%d (blocked)\n",
               s->peer_ip, s->name, nx, ny, z);
        send_cancel_walk(s);
        return;
    }
    if (is_player_pz_locked(s, now) && tile_is_protection_zone(s->world, nx, ny, z)) {
        s->walk_count = 0;
        send_cancel_walk(s);
        send_text(s, MESSAGE_FAILURE, "You cannot enter a protection zone while skulled or in fight.");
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
    trace("[%s] %s walks %d,%d,%d -> %d,%d,%d (stack %u, ground %u)\n",
           s->peer_ip, s->name, ox, oy, z, nx, ny, z,
           (unsigned)old_stackpos, (unsigned)ground_speed);
    sync_container_windows(s, 0);

    /* Execute Separation rules on the old tile (ox, oy, z) */
    execute_moveuse_coord_rules(s, ox, oy, z, 0, MOVEUSE_TRIGGER_SEPARATION, now);

    /* Execute Collision rules on the new tile (nx, ny, z). A matching rule
     * (even a NOP such as the Rookgaard bridge's level check) is the final
     * word; the portal fast path below must not override it. */
    int collision_rule_matched =
        execute_moveuse_coord_rules(s, nx, ny, z, 0, MOVEUSE_TRIGGER_COLLISION, now);
    if (collision_rule_matched) {
        if (s->x != nx || s->y != ny || s->z != z) {
            return;
        }
    }

    /* Hazard tiles, bear traps, fields, and bridge barriers */
    WorldMapTile dest_tile;
    if (get_tile(s->world, nx, ny, z, &dest_tile)) {
        for (int i = 0; i < dest_tile.count; ++i) {
            uint16_t tid = dest_tile.items[i].id;
            if (tid == 3482) {
                transform_world_item(s->world, nx, ny, z, (uint8_t)i, 3482, 3481, now);
                broadcast_magic_effect(s, nx, ny, z, EFFECT_PUFF);
                broadcast_tile_refresh(s->world, nx, ny, z, 0);
                apply_player_damage(s, 30, now);
                send_text(s, MESSAGE_EVENT_DEFAULT, "Ouch! You stepped on a trap.");
                break;
            }
            if (apply_tile_hazard(s, tid, nx, ny, z, now)) {
                break;
            }
            /* Magic Forcefield / Teleporter (1949, 1387, 452, 430) */
            if (!collision_rule_matched &&
                (tid == 1949 || tid == 1387 || tid == 452 || tid == 430)) {
                uint16_t pdx = 0, pdy = 0;
                uint8_t pdz = 0, pset_start = 0;
                if (world_map_find_portal(nx, ny, z, &pdx, &pdy, &pdz, &pset_start)) {
                    if (pset_start) {
                        s->temple_x = pdx;
                        s->temple_y = pdy;
                        s->temple_z = pdz;
                    }
                    broadcast_magic_effect(s, nx, ny, z, 11);
                    teleport_player(s, pdx, pdy, pdz);
                    broadcast_magic_effect(s, pdx, pdy, pdz, 11);
                    return;
                }
                for (size_t tp = 0; tp < sizeof(g_teleport_portals)/sizeof(g_teleport_portals[0]); ++tp) {
                    if (g_teleport_portals[tp].src_x == nx &&
                        g_teleport_portals[tp].src_y == ny &&
                        g_teleport_portals[tp].src_z == z) {
                        uint16_t dx = g_teleport_portals[tp].dest_x;
                        uint16_t dy = g_teleport_portals[tp].dest_y;
                        uint8_t dz = g_teleport_portals[tp].dest_z;
                        broadcast_magic_effect(s, nx, ny, z, 11);
                        teleport_player(s, dx, dy, dz);
                        broadcast_magic_effect(s, dx, dy, dz, 11);
                        return;
                    }
                }
            }
        }
    }

    for (int fi = 0; fi < s->world->floor_count; ++fi) {
        if (floor_item_at(&s->world->floor_items[fi], nx, ny, z)) {
            uint16_t tid = s->world->floor_items[fi].item.type;
            if (tid == 3482) {
                s->world->floor_items[fi].item.type = 3481;
                broadcast_magic_effect(s, nx, ny, z, EFFECT_PUFF);
                broadcast_tile_refresh(s->world, nx, ny, z, 0);
                apply_player_damage(s, 30, now);
                send_text(s, MESSAGE_EVENT_DEFAULT, "Ouch! You stepped on a trap.");
                break;
            }
            if (apply_tile_hazard(s, tid, nx, ny, z, now)) {
                break;
            }
        }
    }


    /* The Rookgaard level-2 bridge is moveuse.dat's own Collision rule
     * (HasLevel >= 2, else MoveTop to [x,32176,07]), run above. */
    /* Rookgaard premium bridge barrier */
    if (nx == 32057 && (ny == 32192 || ny == 32193) && z == 7) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You need a premium account to cross this bridge.");
        teleport_player(s, 32060, ny, 7);
        broadcast_magic_effect(s, 32060, ny, 7, 13);
        return;
    }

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
    uint8_t raw_pkt[512];
    NetMsgWriter rw;
    nmw_init(&rw, raw_pkt, sizeof(raw_pkt));
    add_spatial_speech(&rw, s, statement_id, type, text);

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
            NetMsgWriter w;
            out_begin(&w);
            if (type == TALKTYPE_WHISPER && (dx > 1 || dy > 1)) {
                add_spatial_speech(&w, s, statement_id, type, "pspsps");
            } else if (!rw.error) {
                memcpy(w.buf, raw_pkt, (size_t)rw.len);
                w.len = rw.len;
            } else {
                add_spatial_speech(&w, s, statement_id, type, text);
            }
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
        if (!viewer->active || !position_visible(viewer, npc->x, npc->y, npc->z)) {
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
                                    TILE_THING_NPC, (uint16_t)slot);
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

static void player_give_or_drop_item_with_action(GameSession* s, uint16_t item_type, uint32_t amount, uint16_t action_id)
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
    probe.action_id = action_id;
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
            item.action_id = action_id;
            if (!inventory_give_item(&s->inventory, item)) {
                floor_add(world, s->x, s->y, s->z, item);
                floor_dropped = 1;
            }
        }
    } else {
        uint8_t default_sub = 0;
        if (item_type >= 3148 && item_type <= 3200) {
            default_sub = (action_id > 0) ? (uint8_t)action_id : ((item_type == ITEM_PARALYZE_RUNE) ? 1 : 5);
        } else if (action_id > 0) {
            default_sub = (uint8_t)action_id;
        }
        while (amount > 0) {
            --amount;
            InventoryItem item;
            if (!make_loot_item(world, item_type, default_sub, &item)) {
                break;
            }
            item.action_id = action_id;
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

static void player_give_or_drop_item(GameSession* s, uint16_t item_type, uint32_t amount)
{
    player_give_or_drop_item_with_action(s, item_type, amount, 0);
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

static uint32_t player_get_quest_value(const GameSession* s, uint16_t quest_id)
{
    if (!s) return 0;
    if (quest_id == 101) return (s->blessings & BLESSING_WISDOM_OF_SOLITUDE) ? 1 : 0;
    if (quest_id == 102) return (s->blessings & BLESSING_SPARK_OF_PHOENIX) ? 1 : 0;
    if (quest_id == 103) return (s->blessings & BLESSING_FIRE_OF_SUNS) ? 1 : 0;
    if (quest_id == 104) return (s->blessings & BLESSING_SPIRITUAL_SHIELD) ? 1 : 0;
    if (quest_id == 105) return (s->blessings & BLESSING_EMBRACE_OF_TIBIA) ? 1 : 0;
    for (int i = 0; i < 8; ++i) {
        if (s->quest_stage_ids[i] == quest_id && quest_id != 0) {
            return s->quest_stage_vals[i];
        }
    }
    if (quest_id < 512) {
        uint8_t byte_idx = (uint8_t)(quest_id / 8);
        uint8_t bit_mask = (uint8_t)(1u << (quest_id % 8));
        return (s->quests_completed[byte_idx] & bit_mask) ? 1 : 0;
    }
    return 0;
}

static void player_set_quest_value(GameSession* s, uint16_t qid, uint16_t qval)
{
    if (!s || qid == 0) return;
    if (qid == 101 && qval > 0) s->blessings |= BLESSING_WISDOM_OF_SOLITUDE;
    else if (qid == 102 && qval > 0) s->blessings |= BLESSING_SPARK_OF_PHOENIX;
    else if (qid == 103 && qval > 0) s->blessings |= BLESSING_FIRE_OF_SUNS;
    else if (qid == 104 && qval > 0) s->blessings |= BLESSING_SPIRITUAL_SHIELD;
    else if (qid == 105 && qval > 0) s->blessings |= BLESSING_EMBRACE_OF_TIBIA;

    int stage_slot = -1;
    for (int i = 0; i < 8; ++i) {
        if (s->quest_stage_ids[i] == qid) {
            stage_slot = i;
            break;
        }
        if (stage_slot < 0 && s->quest_stage_ids[i] == 0) {
            stage_slot = i;
        }
    }
    if (qval > 1 || qid >= 512 || (stage_slot >= 0 && s->quest_stage_ids[stage_slot] == qid)) {
        if (stage_slot >= 0) {
            s->quest_stage_ids[stage_slot] = qval > 0 ? qid : 0;
            s->quest_stage_vals[stage_slot] = (uint8_t)(qval > 255 ? 255 : qval);
        }
    }
    if (qid < 512) {
        uint8_t byte_idx = (uint8_t)(qid / 8);
        uint8_t bit_mask = (uint8_t)(1u << (qid % 8));
        if (qval > 0) {
            s->quests_completed[byte_idx] |= bit_mask;
        } else {
            s->quests_completed[byte_idx] &= ~bit_mask;
        }
    }
    if (s->player_index < ACCOUNT_COUNT && s->world &&
        s->world->characters[s->player_index].initialized) {
        CharacterRuntimeState* ch = &s->world->characters[s->player_index];
        ch->blessings = s->blessings;
        memcpy(ch->quests_completed, s->quests_completed, sizeof(ch->quests_completed));
        memcpy(ch->quest_stage_ids, s->quest_stage_ids, sizeof(ch->quest_stage_ids));
        memcpy(ch->quest_stage_vals, s->quest_stage_vals, sizeof(ch->quest_stage_vals));
    }
}

static int player_knows_spell(const GameSession* s, uint8_t spell_id)
{
    if (!s || spell_id >= 128) return 0;
    return (s->spells_known[spell_id >> 3] & (1u << (spell_id & 7))) ? 1 : 0;
}

static void player_learn_spell(GameSession* s, uint8_t spell_id)
{
    if (!s || spell_id == 0 || spell_id >= 128) return;
    s->spells_known[spell_id >> 3] |= (uint8_t)(1u << (spell_id & 7));
    if (s->player_index < ACCOUNT_COUNT && s->world &&
        s->world->characters[s->player_index].initialized) {
        memcpy(s->world->characters[s->player_index].spells_known,
               s->spells_known, sizeof(s->spells_known));
    }
}

static uint32_t npc_get_quest_cb(void* user_data, uint16_t quest_id)
{
    return player_get_quest_value((const GameSession*)user_data, quest_id);
}

static int npc_spell_known_cb(void* user_data, uint16_t spell_id)
{
    if (spell_id >= 128) return 0;
    return player_knows_spell((const GameSession*)user_data, (uint8_t)spell_id);
}

static int is_banker_npc(const char* name)
{
    if (!name) return 0;
    return strcasecmp(name, "Suzy") == 0 ||
           strcasecmp(name, "Eva") == 0 ||
           strcasecmp(name, "Naji") == 0 ||
           strcasecmp(name, "Rokyn") == 0 ||
           strcasecmp(name, "Briasol") == 0 ||
           strcasecmp(name, "Ebenizer") == 0 ||
           strcasecmp(name, "Paulie") == 0;
}

static void sync_player_bank_to_character(GameSession* s)
{
    if (!s || s->player_index >= ACCOUNT_COUNT) return;
    if (s->world && s->world->characters[s->player_index].initialized) {
        s->world->characters[s->player_index].bank_balance = s->bank_balance;
    }
}

static void send_inventory_and_stats(GameSession* s, int refresh_windows)
{
    if (!s || !s->active || !s->logged_in) return;
    NetMsgWriter inv_w;
    out_begin(&inv_w);
    append_container_window_sync(s, &inv_w, refresh_windows);
    inventory_write_state(&s->inventory, &inv_w);
    add_stats(&inv_w, s);
    out_send(s, &inv_w);
}

static void handle_npc_speech(GameSession* speaker, const char* text,
                              uint32_t now)
{
    GameWorld* world = speaker->world;
    release_stale_npc_focus(world, now);
    int npc_start = 0, npc_end = 0;
    get_npc_x_range(world, speaker->z, (int)speaker->x - 3, (int)speaker->x + 3,
                    &npc_start, &npc_end);
    for (int i = npc_start; i < npc_end; ++i) {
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

        if (situation != NPC_SITUATION_BUSY && npc->definition &&
            (npc->definition->is_banker || is_banker_npc(npc->definition->name))) {
            int handled_bank = 0;
            char bank_reply[256];
            bank_reply[0] = 0;
            unsigned amt = 0;
            if (strcasecmp(text, "balance") == 0) {
                snprintf(bank_reply, sizeof(bank_reply),
                         "Your account balance is %u gold.",
                         (unsigned)speaker->bank_balance);
                handled_bank = 1;
            } else if (strcasecmp(text, "deposit all") == 0) {
                uint32_t carried = inventory_count_money(&speaker->inventory);
                if (carried == 0) {
                    snprintf(bank_reply, sizeof(bank_reply),
                             "You do not have any gold with you.");
                } else if (inventory_delete_money(&speaker->inventory, carried)) {
                    speaker->bank_balance += carried;
                    sync_player_bank_to_character(speaker);
                    send_inventory_and_stats(speaker, 1);
                    snprintf(bank_reply, sizeof(bank_reply),
                             "You have deposited %u gold. Your account balance is now %u gold.",
                             (unsigned)carried, (unsigned)speaker->bank_balance);
                }
                handled_bank = 1;
            } else if (sscanf(text, "deposit %u", &amt) == 1 && amt > 0) {
                if (inventory_count_money(&speaker->inventory) < amt ||
                    !inventory_delete_money(&speaker->inventory, amt)) {
                    snprintf(bank_reply, sizeof(bank_reply),
                             "You do not have enough gold.");
                } else {
                    speaker->bank_balance += amt;
                    sync_player_bank_to_character(speaker);
                    send_inventory_and_stats(speaker, 1);
                    snprintf(bank_reply, sizeof(bank_reply),
                             "You have deposited %u gold. Your account balance is now %u gold.",
                             amt, (unsigned)speaker->bank_balance);
                }
                handled_bank = 1;
            } else if (sscanf(text, "withdraw %u", &amt) == 1 && amt > 0) {
                if (speaker->bank_balance < amt) {
                    snprintf(bank_reply, sizeof(bank_reply),
                             "There is not enough gold on your account.");
                } else {
                    speaker->bank_balance -= amt;
                    sync_player_bank_to_character(speaker);
                    player_give_or_drop_money(speaker, amt);
                    send_inventory_and_stats(speaker, 1);
                    snprintf(bank_reply, sizeof(bank_reply),
                             "Here is your %u gold. Your account balance is now %u gold.",
                             amt, (unsigned)speaker->bank_balance);
                }
                handled_bank = 1;
            } else if (strcasecmp(text, "change gold") == 0) {
                if (inventory_count_item(&speaker->inventory, 3031) >= 100 &&
                    inventory_delete_item(&speaker->inventory, 3031, 100)) {
                    player_give_or_drop_item(speaker, 3035, 1);
                    send_inventory_and_stats(speaker, 1);
                    snprintf(bank_reply, sizeof(bank_reply),
                             "Here is 1 platinum coin for your 100 gold coins.");
                    handled_bank = 1;
                }
            }
            if (handled_bank) {
                npc->interlocutor_slot = speaker->slot;
                npc->interlocutor_generation = speaker->generation;
                npc->last_talk_ms = now;
                turn_npc_toward(world, i, speaker->x, speaker->y);
                broadcast_npc_speech(world, npc, bank_reply);
                continue;
            }
        }

        if (situation == NPC_SITUATION_ADDRESS) {
            npc->topic = 0;
            npc->data = 0;
            npc->trade_type = 0;
            npc->trade_amount = 0;
            npc->trade_price = 0;
        }

        NpcReplyContext context;
        context.player_name = speaker->name;
        context.level = speaker->level;
        context.sex = NPC_SEX_MALE;         /* current test characters use look 128 */
        context.vocation = speaker->vocation;
        context.premium = 1;
        context.pz_block = is_player_pz_locked(speaker, now) ? 1 : 0;
        context.topic = npc->topic;
        context.data = npc->data;
        context.trade_type = npc->trade_type;
        context.trade_amount = npc->trade_amount;
        context.trade_price = npc->trade_price;
        context.player_money = inventory_count_money(&speaker->inventory);
        context.item_count = npc->trade_type ? inventory_count_item(&speaker->inventory, npc->trade_type) : 0;
        context.count_item_callback = npc_count_item_cb;
        context.get_quest_callback = npc_get_quest_cb;
        context.spell_known_callback = npc_spell_known_cb;
        context.blessings = speaker->blessings;
        context.hp = speaker->health;
        context.burning = speaker->burn_ticks;
        context.poison = speaker->poison_ticks;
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

        if (situation != NPC_SITUATION_BUSY) {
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
                if (result.action_flags & NPC_ACTION_PROFESSION) {
                    if (result.profession == 10) {
                        if (speaker->vocation >= 1 && speaker->vocation <= 4) {
                            speaker->vocation = (uint8_t)(speaker->vocation + 4);
                        }
                    } else {
                        speaker->vocation = (uint8_t)result.profession;
                    }
                    if (speaker->player_index < ACCOUNT_COUNT &&
                        speaker->world->characters[speaker->player_index].initialized) {
                        speaker->world->characters[speaker->player_index].vocation = speaker->vocation;
                    }
                    broadcast_magic_effect(speaker, speaker->x, speaker->y, speaker->z, EFFECT_MAGIC_ENERGY);
                }
                if (result.action_flags & NPC_ACTION_TEACH_SPELL) {
                    uint8_t sid = result.spell_id ? result.spell_id : (uint8_t)c_type;
                    player_learn_spell(speaker, sid);
                    broadcast_magic_effect(speaker, speaker->x, speaker->y, speaker->z, EFFECT_MAGIC_ENERGY);
                }
                if (result.action_flags & NPC_ACTION_START_POS) {
                    speaker->temple_x = result.start_x;
                    speaker->temple_y = result.start_y;
                    speaker->temple_z = result.start_z;
                    if (speaker->player_index < ACCOUNT_COUNT &&
                        speaker->world->characters[speaker->player_index].initialized) {
                        speaker->world->characters[speaker->player_index].temple_x = result.start_x;
                        speaker->world->characters[speaker->player_index].temple_y = result.start_y;
                        speaker->world->characters[speaker->player_index].temple_z = result.start_z;
                    }
                }
                if (result.action_flags & NPC_ACTION_SET_HP) {
                    if (speaker->health < result.target_hp) {
                        speaker->health = result.target_hp > speaker->max_health
                            ? speaker->max_health : result.target_hp;
                        broadcast_health(speaker);
                        send_stats(speaker);
                    }
                }
                if (result.action_flags & NPC_ACTION_CURE_BURNING) {
                    speaker->burn_ticks = 0;
                    send_icons(speaker);
                }
                if (result.action_flags & NPC_ACTION_CURE_POISON) {
                    speaker->poison_ticks = 0;
                    speaker->poison_damage = 0;
                    send_icons(speaker);
                }
                if (result.action_flags & NPC_ACTION_EFFECT_OPP) {
                    uint8_t eff = result.effect_opp > 0 ? (uint8_t)(result.effect_opp - 1) : EFFECT_TELEPORT;
                    broadcast_magic_effect(speaker, speaker->x, speaker->y, speaker->z, eff);
                }
                if (response[0] && (result.action_flags & NPC_ACTION_TELEPORT)) {
                    trace("[NPC] %s says to %s: %s\n", npc->definition->name,
                           speaker->name, response);
                    broadcast_npc_speech(world, npc, response);
                    response[0] = 0;
                }
                if (result.action_flags & NPC_ACTION_TELEPORT) {
                    teleport_player(speaker, result.teleport_x, result.teleport_y, result.teleport_z);
                    if (result.action_flags & NPC_ACTION_EFFECT_OPP) {
                        uint8_t eff = result.effect_opp > 0 ? (uint8_t)(result.effect_opp - 1) : EFFECT_TELEPORT;
                        broadcast_magic_effect(speaker, speaker->x, speaker->y, speaker->z, eff);
                    }
                }
                if (result.action_flags & NPC_ACTION_SET_QUEST) {
                    player_set_quest_value(speaker, result.quest_id, result.quest_value);
                }
                if (inventory_mutated) {
                    send_inventory_and_stats(speaker, 0);
                }
            }

            if (idle) {
                npc_release_focus(npc);
                npc->topic = 0;
                npc->data = 0;
                npc->trade_type = 0;
                npc->trade_amount = 0;
                npc->trade_price = 0;
            } else {
                if (result.set_type) {
                    npc->trade_type = result.trade_type;
                }
                if (result.set_amount) {
                    npc->trade_amount = result.trade_amount;
                }
                if (result.set_price) {
                    npc->trade_price = result.trade_price;
                }
                if (result.set_data) {
                    npc->data = result.data;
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
        }

        turn_npc_toward(world, i, speaker->x, speaker->y);

        if (response[0]) {
            trace("[NPC] %s says to %s: %s\n", npc->definition->name,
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
    if (!source || !source->world) return;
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

static void broadcast_magic_effect_world(GameWorld* world, int x, int y, int z,
                                         uint8_t effect)
{
    if (!world) return;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !viewer->logged_in) continue;
        if (position_visible(viewer, x, y, z)) {
            NetMsgWriter w;
            out_begin(&w);
            add_magic_effect(&w, x, y, z, effect);
            out_send(viewer, &w);
        }
    }
}

static void broadcast_distance_shoot(GameSession* source,
                                     uint16_t fx, uint16_t fy, uint8_t fz,
                                     uint16_t tx, uint16_t ty, uint8_t tz,
                                     uint8_t missile_type)
{
    if (!source || !source->world) return;
    for (int i = 0; i < source->world->session_count; ++i) {
        GameSession* viewer = &source->world->sessions[i];
        if (!viewer->active || !viewer->logged_in) continue;
        if (position_visible(viewer, fx, fy, fz) || position_visible(viewer, tx, ty, tz)) {
            NetMsgWriter w;
            out_begin(&w);
            nmw_u8(&w, SERVER_DISTANCE_SHOOT);
            add_position(&w, fx, fy, fz);
            add_position(&w, tx, ty, tz);
            nmw_u8(&w, missile_type);
            out_send(viewer, &w);
        }
    }
}

static void broadcast_distance_shoot_world(GameWorld* world,
                                           uint16_t fx, uint16_t fy, uint8_t fz,
                                           uint16_t tx, uint16_t ty, uint8_t tz,
                                           uint8_t missile_type)
{
    if (!world) return;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !viewer->logged_in) continue;
        if (position_visible(viewer, fx, fy, fz) || position_visible(viewer, tx, ty, tz)) {
            NetMsgWriter w;
            out_begin(&w);
            nmw_u8(&w, SERVER_DISTANCE_SHOOT);
            add_position(&w, fx, fy, fz);
            add_position(&w, tx, ty, tz);
            nmw_u8(&w, missile_type);
            out_send(viewer, &w);
        }
    }
}

static void broadcast_monster_speech(GameWorld* world, const Monster* monster,
                                     const char* text, int is_yell)
{
    if (!world || !monster || !text || !text[0]) return;
    const MonsterDefinition* type = monster->definition ? monster->definition : monster_catalog_fallback();
    uint8_t talk_type = is_yell ? TALKTYPE_MONSTER_YELL : TALKTYPE_MONSTER_SAY;
    uint32_t statement_id = ++g_statement_id;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* viewer = &world->sessions[i];
        if (!viewer->active || !viewer->logged_in || viewer->z != monster->z) {
            continue;
        }
        int dx = viewer->x > monster->x ? viewer->x - monster->x : monster->x - viewer->x;
        int dy = viewer->y > monster->y ? viewer->y - monster->y : monster->y - viewer->y;
        int in_range = is_yell ? (dx <= 30 && dy <= 30) : (dx <= 8 && dy <= 6);
        if (!in_range) {
            continue;
        }
        NetMsgWriter w;
        out_begin(&w);
        nmw_u8(&w, SERVER_CREATURE_SPEAK);
        nmw_u32(&w, statement_id);
        nmw_string(&w, type->name);
        nmw_u8(&w, talk_type);
        add_position(&w, monster->x, monster->y, monster->z);
        nmw_string(&w, text);
        out_send(viewer, &w);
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

#define MONSTER_SPAWN_RADIUS 5
#define MAX_COMMAND_MONSTERS 16

static int append_monster_spawn_point(
    const GameSession* s, int x, int y,
    MonsterSpawnPoint points[MAX_MONSTERS], uint8_t* count)
{
    if (x < 0 || x > 65535 || y < 0 || y > 65535 ||
        *count >= MAX_MONSTERS ||
        !tile_walkable_for_creature(s->world, x, y, s->z) ||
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
    monster->master_slot = 0xFF;
    monster->master_monster_slot = 0xFF;
    monster->summon_target_id = 0;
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
    monster->next_yell_ms = now + 1000u + (world_random(world) % 1500u);
    broadcast_tile_refresh(world, x, y, z, 0);
}

static void initialize_monster(GameSession* s, uint8_t slot,
                               const MonsterDefinition* type,
                               const MonsterSpawnPoint* point, uint32_t now)
{
    initialize_monster_at(s->world, slot, type, point->x, point->y, s->z,
                          MONSTER_HOME_NONE, now);
    trace("[%s] %s spawns %s (%u) at %d,%d,%u\n", s->peer_ip,
           s->name, type->name,
           (unsigned)s->world->monsters[slot].id,
           (int)point->x, (int)point->y, (unsigned)s->z);
}

static int spawn_monsters_ext(GameSession* s, const MonsterDefinition* type,
                              uint8_t requested, uint8_t* spawned_count, uint32_t now,
                              uint8_t master_slot)
{
    uint8_t free_slots[MAX_MONSTERS];
    uint8_t free_count = 0;
    uint8_t command_count = 0;
    MonsterSpawnPoint points[MAX_MONSTERS];
    if (spawned_count) {
        *spawned_count = 0;
    }
    if (!type || requested == 0 || requested > MAX_COMMAND_MONSTERS) {
        return 0;
    }
    for (uint8_t i = 0; i < MAX_MONSTERS; ++i) {
        if (!s->world->monsters[i].active) {
            free_slots[free_count++] = i;
        } else if (s->world->monsters[i].home_index == MONSTER_HOME_NONE &&
                   s->world->monsters[i].master_slot == 0xFF) {
            ++command_count;
        }
    }
    uint8_t available = requested;
    if (master_slot == 0xFF) {
        uint8_t max_command = command_count < MAX_COMMAND_MONSTERS
            ? (uint8_t)(MAX_COMMAND_MONSTERS - command_count) : 0;
        if (available > max_command) {
            available = max_command;
        }
    } else {
        uint8_t master_summons = 0;
        for (uint8_t i = 0; i < MAX_MONSTERS; ++i) {
            if (s->world->monsters[i].active && s->world->monsters[i].master_slot == master_slot) {
                ++master_summons;
            }
        }
        if (master_summons >= 4) {
            return 0;
        }
        if (available > 4 - master_summons) {
            available = (uint8_t)(4 - master_summons);
        }
    }
    if (available > free_count) {
        available = free_count;
    }
    if (available == 0) {
        return 0;
    }

    uint8_t found_points = find_monster_spawn_points(s, available, points);
    if (found_points == 0) {
        return 0;
    }
    if (available > found_points) {
        available = found_points;
    }

    for (uint8_t i = 0; i < available; ++i) {
        initialize_monster(s, free_slots[i], type, &points[i], now);
        s->world->monsters[free_slots[i]].master_slot = master_slot;
        if (master_slot != 0xFF) {
            broadcast_magic_effect(s, points[i].x, points[i].y, s->z, EFFECT_PUFF);
        }
    }
    if (spawned_count) {
        *spawned_count = available;
    }
    return 1;
}

static int spawn_monsters(GameSession* s, const MonsterDefinition* type,
                          uint8_t requested, uint8_t* spawned_count, uint32_t now)
{
    return spawn_monsters_ext(s, type, requested, spawned_count, now, 0xFF);
}

static int summon_monsters(GameSession* s, const MonsterDefinition* type,
                           uint8_t requested, uint8_t* spawned_count, uint32_t now)
{
    return spawn_monsters_ext(s, type, requested, spawned_count, now, s->slot);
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
        !tile_walkable_for_creature(s->world, nx, ny, nz) ||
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

    if (s->trade_partner_slot != 0xFF) {
        cancel_trade(s);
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

static int ci_contains(const char* haystack, const char* needle)
{
    if (!haystack || !needle) return 0;
    size_t hlen = strlen(haystack);
    size_t nlen = strlen(needle);
    if (nlen > hlen) return 0;
    for (size_t i = 0; i <= hlen - nlen; ++i) {
        if (strncasecmp(haystack + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int find_adjacent_walkable(GameWorld* world, int x, int y, int z, uint16_t* out_x, uint16_t* out_y)
{
    static const int8_t deltas[24][2] = {
        {0, 1}, {1, 0}, {0, -1}, {-1, 0},
        {1, 1}, {1, -1}, {-1, 1}, {-1, -1},
        {0, 2}, {2, 0}, {0, -2}, {-2, 0},
        {1, 2}, {2, 1}, {-1, 2}, {2, -1},
        {1, -2}, {-2, 1}, {-1, -2}, {-2, -1},
        {2, 2}, {2, -2}, {-2, 2}, {-2, -2}
    };
    for (int i = 0; i < 24; ++i) {
        int nx = x + deltas[i][0];
        int ny = y + deltas[i][1];
        if (nx >= 0 && nx <= 65535 && ny >= 0 && ny <= 65535 &&
            tile_walkable_for_creature(world, nx, ny, z) &&
            !tile_has_creature(world, nx, ny, z)) {
            *out_x = (uint16_t)nx;
            *out_y = (uint16_t)ny;
            return 1;
        }
    }
    *out_x = (uint16_t)x;
    *out_y = (uint16_t)y;
    return 0;
}

static int teleport_monster(GameWorld* world, int slot, int nx, int ny, int nz)
{
    if (slot < 0 || slot >= MAX_MONSTERS || !world->monsters[slot].active) {
        return 0;
    }
    Monster* monster = &world->monsters[slot];
    if (nx < 0 || nx > 65535 || ny < 0 || ny > 65535 || nz < 0 || nz > 15 ||
        !tile_walkable_for_creature(world, nx, ny, nz) ||
        tile_has_creature(world, nx, ny, nz)) {
        return 0;
    }
    int old_stack = tile_stack_position(world, monster->x, monster->y, monster->z,
                                        TILE_THING_MONSTER, (uint8_t)slot);
    uint16_t ox = monster->x, oy = monster->y, oz = monster->z;
    if (old_stack >= 0) {
        for (int i = 0; i < world->session_count; ++i) {
            GameSession* viewer = &world->sessions[i];
            if (viewer->active && position_visible(viewer, ox, oy, oz)) {
                NetMsgWriter w;
                out_begin(&w);
                nmw_u8(&w, SERVER_TILE_THING_REMOVE);
                add_position(&w, ox, oy, oz);
                nmw_u8(&w, (uint8_t)old_stack);
                out_send(viewer, &w);
            }
        }
    }
    broadcast_magic_effect_world(world, ox, oy, oz, EFFECT_PUFF);
    broadcast_tile_refresh(world, ox, oy, oz, 0);

    monster->x = (uint16_t)nx;
    monster->y = (uint16_t)ny;
    monster->z = (uint8_t)nz;

    broadcast_magic_effect_world(world, nx, ny, nz, EFFECT_PUFF);
    broadcast_tile_refresh(world, nx, ny, nz, 0);
    return 1;
}

static int teleport_npc(GameWorld* world, int slot, int nx, int ny, int nz)
{
    if (slot < 0 || slot >= world->npc_count || !world->npcs[slot].active) {
        return 0;
    }
    Npc* npc = &world->npcs[slot];
    if (nx < 0 || nx > 65535 || ny < 0 || ny > 65535 || nz < 0 || nz > 15 ||
        !tile_walkable_for_creature(world, nx, ny, nz) ||
        tile_has_creature(world, nx, ny, nz)) {
        return 0;
    }
    int old_stack = tile_stack_position(world, npc->x, npc->y, npc->z,
                                        TILE_THING_NPC, (uint16_t)slot);
    uint16_t ox = npc->x, oy = npc->y, oz = npc->z;
    if (old_stack >= 0) {
        for (int i = 0; i < world->session_count; ++i) {
            GameSession* viewer = &world->sessions[i];
            if (viewer->active && position_visible(viewer, ox, oy, oz)) {
                NetMsgWriter w;
                out_begin(&w);
                nmw_u8(&w, SERVER_TILE_THING_REMOVE);
                add_position(&w, ox, oy, oz);
                nmw_u8(&w, (uint8_t)old_stack);
                out_send(viewer, &w);
            }
        }
    }
    broadcast_magic_effect_world(world, ox, oy, oz, EFFECT_PUFF);
    broadcast_tile_refresh(world, ox, oy, oz, 0);

    npc->x = (uint16_t)nx;
    npc->y = (uint16_t)ny;
    npc->z = (uint8_t)nz;
    world->npc_moved = 1;

    broadcast_magic_effect_world(world, nx, ny, nz, EFFECT_PUFF);
    broadcast_tile_refresh(world, nx, ny, nz, 0);
    return 1;
}

#define MAX_ITEM_TEXTS 64
#define ITEM_TEXT_MAX_LEN 256

struct ItemTextEntry {
    uint8_t used;
    char text[ITEM_TEXT_MAX_LEN];
};

static ItemTextEntry g_item_texts[MAX_ITEM_TEXTS];

static uint16_t item_text_set(const char* text)
{
    if (!text) text = "";
    size_t len = strlen(text);
    if (len >= ITEM_TEXT_MAX_LEN) len = ITEM_TEXT_MAX_LEN - 1;
    for (uint16_t i = 1; i < MAX_ITEM_TEXTS; ++i) {
        if (!g_item_texts[i].used) {
            g_item_texts[i].used = 1;
            memcpy(g_item_texts[i].text, text, len);
            g_item_texts[i].text[len] = 0;
            return i;
        }
    }
    static uint16_t g_text_ring = 1;
    uint16_t idx = g_text_ring++;
    if (g_text_ring >= MAX_ITEM_TEXTS) g_text_ring = 1;
    g_item_texts[idx].used = 1;
    memcpy(g_item_texts[idx].text, text, len);
    g_item_texts[idx].text[len] = 0;
    return idx;
}

static void item_text_update(uint16_t text_id, const char* text)
{
    if (text_id == 0 || text_id >= MAX_ITEM_TEXTS) return;
    if (!text) text = "";
    size_t len = strlen(text);
    if (len >= ITEM_TEXT_MAX_LEN) len = ITEM_TEXT_MAX_LEN - 1;
    g_item_texts[text_id].used = 1;
    memcpy(g_item_texts[text_id].text, text, len);
    g_item_texts[text_id].text[len] = 0;
}

static const char* item_text_get(uint16_t text_id)
{
    if (text_id == 0 || text_id >= MAX_ITEM_TEXTS || !g_item_texts[text_id].used) {
        return NULL;
    }
    return g_item_texts[text_id].text;
}

static int is_spellbook_item(uint16_t id)
{
    return id == 3059 || id == 3201 || id == 3058;
}

static void send_spellbook_text_window(GameSession* s, uint16_t item_id)
{
    if (!s) return;
    static char buf[1536];
    size_t used = 0;
    buf[0] = 0;
    int any = 0;
    for (uint16_t sid = 1; sid < 120; ++sid) {
        if (!player_knows_spell(s, (uint8_t)sid)) continue;
        const char* sname = npc_spell_name(sid);
        const char* swords = npc_spell_words(sid);
        uint16_t slevel = npc_spell_min_level(sid);
        if (!sname) continue;
        if (!any) {
            int n = snprintf(buf + used, sizeof(buf) - used, "Spells learned:\n");
            if (n > 0 && used + (size_t)n < sizeof(buf)) used += (size_t)n;
            any = 1;
        }
        int n = snprintf(buf + used, sizeof(buf) - used,
                         "  %s - %s : Level %u\n",
                         swords && swords[0] ? swords : "?",
                         sname, (unsigned)slevel);
        if (n > 0 && used + (size_t)n < sizeof(buf)) {
            used += (size_t)n;
        }
    }
    if (!any) {
        snprintf(buf, sizeof(buf), "You have not learned any spells yet.");
    }
    uint32_t wid = ++g_text_window_id;
    s->active_text_window_id = 0;
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_TEXT_WINDOW);
    nmw_u32(&w, wid);
    nmw_u16(&w, item_id);
    nmw_u16(&w, (uint16_t)strlen(buf));
    nmw_string(&w, buf);
    nmw_string(&w, "");
    out_send(s, &w);
}

static int is_writable_book_or_scroll(uint16_t id)
{
    if (is_spellbook_item(id)) return 0;
    return world_map_item_is_writable(id) ||
           id == 2815 || (id >= 2821 && id <= 2834) ||
           id == 2697 || id == ITEM_LETTER_UNSTAMPED ||
           id == ITEM_LETTER_STAMPED || id == ITEM_LABEL;
}

static void send_writable_item_text_window(GameSession* s, InventoryItem* item)
{
    if (!s || !item) return;
    if (item->action_id == 0 || item->action_id >= MAX_ITEM_TEXTS) {
        item->action_id = item_text_set("");
    } else if (!g_item_texts[item->action_id].used) {
        item_text_update(item->action_id, "");
    }
    const char* cur = item_text_get(item->action_id);
    uint32_t wid = ++g_text_window_id;
    s->active_text_window_id = wid;
    s->text_window_house_id = 0;
    s->text_window_list_type = 4;
    s->text_window_item_action_id = item->action_id;

    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_TEXT_WINDOW);
    nmw_u32(&w, wid);
    nmw_u16(&w, item->type);
    nmw_u16(&w, ITEM_TEXT_MAX_LEN - 1);
    nmw_string(&w, cur ? cur : "");
    nmw_string(&w, s->name);
    out_send(s, &w);
}

static InventoryItem* find_inventory_item_to_label(InventoryState* state)
{
    if (!state || !state->store) return NULL;
    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        InventoryItem* item = &state->slots[slot];
        if (item->type == ITEM_LABEL || item->type == ITEM_LETTER_UNSTAMPED ||
            item->type == ITEM_LETTER_STAMPED || item->type == ITEM_PARCEL_STAMPED ||
            item->type == ITEM_PARCEL_UNSTAMPED) {
            return item;
        }
    }
    for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
        InventoryItem* item = &state->slots[slot];
        if (inventory_item_is_container(item) && item->container < INVENTORY_CONTAINER_COUNT &&
            state->store->containers[item->container].used) {
            InventoryContainer* c = &state->store->containers[item->container];
            for (uint8_t i = 0; i < c->size; ++i) {
                if (c->items[i].type == ITEM_LABEL ||
                    c->items[i].type == ITEM_LETTER_UNSTAMPED ||
                    c->items[i].type == ITEM_LETTER_STAMPED ||
                    c->items[i].type == ITEM_PARCEL_STAMPED ||
                    c->items[i].type == ITEM_PARCEL_UNSTAMPED) {
                    return &c->items[i];
                }
            }
        }
    }
    return NULL;
}

static void send_house_text_window(GameSession* s, House* h, uint8_t list_type, int door_idx)
{
    if (!s || !h) return;
    char buf[MAX_DOOR_TEXT_LEN];
    buf[0] = '\0';
    if (list_type == 1) {
        house_get_guests_string(h, buf, sizeof(buf));
    } else if (list_type == 2) {
        house_get_subowners_string(h, buf, sizeof(buf));
    } else if (list_type == 3) {
        house_get_door_string(h, door_idx, buf, sizeof(buf));
    }

    uint32_t wid = ++g_text_window_id;
    s->active_text_window_id = wid;
    s->text_window_house_id = h->id;
    s->text_window_list_type = list_type;
    s->text_window_door_idx = (uint8_t)door_idx;
    s->text_window_item_action_id = 0;

    /* CipSoft SendEditList(): u8 type, u32 id, text. The client echoes type
     * and id back in 0x8A; the list kind itself is tracked server-side. */
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_EDIT_LIST);
    nmw_u8(&w, 0);
    nmw_u32(&w, wid);
    nmw_string(&w, buf);
    out_send(s, &w);
}

/* DRY helper to extract quoted ("arg") or unquoted argument after a prefix */
static int extract_spell_or_cmd_arg(const char* text, size_t prefix_len,
                                    char* out, size_t out_cap)
{
    if (!text || !out || out_cap == 0) return 0;
    out[0] = '\0';
    if (strlen(text) <= prefix_len) return 0;
    const char* p = text + prefix_len;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p == '"') {
        ++p;
        size_t len = 0;
        while (*p && *p != '"' && len + 1 < out_cap) {
            out[len++] = *p++;
        }
        out[len] = '\0';
    } else {
        size_t len = 0;
        while (*p && *p != '\r' && *p != '\n' && len + 1 < out_cap) {
            out[len++] = *p++;
        }
        while (len > 0 && (out[len - 1] == ' ' || out[len - 1] == '\t')) {
            --len;
        }
        out[len] = '\0';
    }
    return out[0] != '\0';
}

static void force_move_player_to(GameSession* p, int nx, int ny, int nz);

static int handle_house_command(GameSession* s, const char* text)
{
    if (!s || !text || !text[0]) return 0;

    /* 1. Buy House: alana res / /house buy / !buyhouse */
    if (strcasecmp(text, "alana res") == 0 ||
        strcasecmp(text, "/house buy") == 0 ||
        strcasecmp(text, "!buyhouse") == 0) {
        House* h = house_find_facing(s->x, s->y, s->z, s->dir);
        if (!h) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You have to be looking at the door of an empty house.");
            return 1;
        }
        if (h->owner[0] != '\0') {
            send_text(s, MESSAGE_EVENT_DEFAULT, "This house already has an owner.");
            return 1;
        }
        for (int i = 0; i < houses_count(); ++i) {
            House* other = house_get_by_index(i);
            if (other && house_is_owner(other, s->name)) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You already own a house.");
                return 1;
            }
        }
        if (inventory_count_money(&s->inventory) < h->price ||
            !inventory_delete_money(&s->inventory, h->price)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You do not have enough money.");
            return 1;
        }
        house_buy(h, s->name);
        send_inventory_and_stats(s, 1);
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_MAGIC_ENERGY);
        char msg[128];
        snprintf(msg, sizeof(msg), "You have successfully bought %s for %u gold.", h->name, (unsigned)h->price);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }

    /* 2. Transfer / Sell House: alana sio "target" / /house sell target / !sellhouse target */
    if (strncasecmp(text, "alana sio", 9) == 0 ||
        strncasecmp(text, "/house sell", 11) == 0 ||
        strncasecmp(text, "!sellhouse", 10) == 0) {
        House* h = house_find_facing(s->x, s->y, s->z, s->dir);
        if (!h) h = house_find_by_tile(s->x, s->y, s->z);
        if (!h || !house_is_owner(h, s->name)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You are not the owner of this house.");
            return 1;
        }
        char target_name[MAX_HOUSE_OWNER_LEN];
        size_t prefix_len = (strncasecmp(text, "alana sio", 9) == 0) ? 9
                          : (strncasecmp(text, "!sellhouse", 10) == 0) ? 10 : 11;
        if (!extract_spell_or_cmd_arg(text, prefix_len, target_name, sizeof(target_name))) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Invalid player name.");
            return 1;
        }
        house_transfer(h, s->name, target_name);
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_MAGIC_ENERGY);
        char msg[128];
        snprintf(msg, sizeof(msg), "You have transferred %s to %s.", h->name, target_name);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }

    /* 3. Kick from House: alana grav [target] / /house kick [target] */
    if (strncasecmp(text, "alana grav", 10) == 0 || strncasecmp(text, "/house kick", 11) == 0) {
        House* h = house_find_by_tile(s->x, s->y, s->z);
        if (!h) h = house_find_facing(s->x, s->y, s->z, s->dir);
        if (!h || (!house_is_owner(h, s->name) && !house_is_subowner(h, s->name))) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You are not the owner or subowner of this house.");
            return 1;
        }
        char target_name[MAX_HOUSE_OWNER_LEN];
        size_t prefix_len = (strncasecmp(text, "alana grav", 10) == 0) ? 10 : 11;
        extract_spell_or_cmd_arg(text, prefix_len, target_name, sizeof(target_name));
        if (!target_name[0] || strcasecmp(target_name, s->name) == 0) {
            force_move_player_to(s, h->exit_x, h->exit_y, h->exit_z);
            broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_TELEPORT);
            send_text(s, MESSAGE_EVENT_DEFAULT, "You left the house.");
            return 1;
        }
        GameSession* target_sess = 0;
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* p = &s->world->sessions[i];
            if (p->active && p->logged_in && !p->dead &&
                strcasecmp(p->name, target_name) == 0 &&
                house_find_by_tile(p->x, p->y, p->z) == h) {
                target_sess = p;
                break;
            }
        }
        if (!target_sess) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Player not found inside the house.");
            return 1;
        }
        force_move_player_to(target_sess, h->exit_x, h->exit_y, h->exit_z);
        broadcast_magic_effect(target_sess, target_sess->x, target_sess->y, target_sess->z, EFFECT_TELEPORT);
        send_text(target_sess, MESSAGE_EVENT_DEFAULT, "You have been kicked out of the house.");
        char msg[128];
        snprintf(msg, sizeof(msg), "%s has been kicked out of the house.", target_sess->name);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }

    /* 4. Guest List: aleta sio / /house guests */
    if (strcasecmp(text, "aleta sio") == 0 || strcasecmp(text, "/house guests") == 0) {
        House* h = house_find_facing(s->x, s->y, s->z, s->dir);
        if (!h) h = house_find_by_tile(s->x, s->y, s->z);
        if (!h || (!house_is_owner(h, s->name) && !house_is_subowner(h, s->name))) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You are not the owner or subowner of this house.");
            return 1;
        }
        send_house_text_window(s, h, 1, 0);
        return 1;
    }

    /* 5. Subowner List: aleta som / /house subowners */
    if (strcasecmp(text, "aleta som") == 0 || strcasecmp(text, "/house subowners") == 0) {
        House* h = house_find_facing(s->x, s->y, s->z, s->dir);
        if (!h) h = house_find_by_tile(s->x, s->y, s->z);
        if (!h || !house_is_owner(h, s->name)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You are not the owner of this house.");
            return 1;
        }
        send_house_text_window(s, h, 2, 0);
        return 1;
    }

    /* 6. Door Permissions: aleta grav / aleta gom / /house door */
    if (strcasecmp(text, "aleta grav") == 0 ||
        strcasecmp(text, "aleta gom") == 0 ||
        strcasecmp(text, "/house door") == 0) {
        int dx = 0, dy = 0;
        direction_delta(s->dir, &dx, &dy);
        int door_idx = -1;
        House* h = house_find_by_door(s->x + dx, s->y + dy, s->z, &door_idx);
        if (!h) {
            h = house_find_by_door(s->x, s->y, s->z, &door_idx);
        }
        if (!h || door_idx < 0) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You must be facing a house door.");
            return 1;
        }
        if (!house_is_owner(h, s->name) && !house_is_subowner(h, s->name)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You cannot edit door permissions for this house.");
            return 1;
        }
        send_house_text_window(s, h, 3, door_idx);
        return 1;
    }

    /* 7. Leave House: /house leave / !leavehouse */
    if (strcasecmp(text, "/house leave") == 0 || strcasecmp(text, "!leavehouse") == 0) {
        House* h = house_find_facing(s->x, s->y, s->z, s->dir);
        if (!h) h = house_find_by_tile(s->x, s->y, s->z);
        if (!h || !house_is_owner(h, s->name)) {
            h = 0;
            for (int i = 0; i < houses_count(); ++i) {
                House* cand = house_get_by_index(i);
                if (cand && house_is_owner(cand, s->name)) {
                    h = cand;
                    break;
                }
            }
        }
        if (!h) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You do not own this house.");
            return 1;
        }
        house_leave(h, s->name);
        send_text(s, MESSAGE_EVENT_DEFAULT, "You have left the house.");
        return 1;
    }

    /* 8. House List: /house list (bounded to 10 entries to avoid TCP flood) */
    if (strcasecmp(text, "/house list") == 0) {
        char buf[128];
        int shown = 0;
        int total = houses_count();
        for (int i = 0; i < total && shown < 10; ++i) {
            House* cur = house_get_by_index(i);
            if (cur && (i < 3 || cur->owner[0] != '\0')) {
                snprintf(buf, sizeof(buf), "#%u: '%s' (%s)", (unsigned)cur->id, cur->name, cur->owner[0] ? cur->owner : "Nobody");
                send_text(s, MESSAGE_EVENT_DEFAULT, buf);
                ++shown;
            }
        }
        snprintf(buf, sizeof(buf), "Showing %d of %d houses.", shown, total);
        send_text(s, MESSAGE_EVENT_DEFAULT, buf);
        return 1;
    }

    if (strcasecmp(text, "/house") == 0 || strcasecmp(text, "/house help") == 0) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "House commands: buy, sell <name>, kick [name], leave, guests, subowners, door, list");
        return 1;
    }

    return 0;
}

static uint8_t count_blessings(uint8_t blessings)
{
    uint8_t count = 0;
    if (blessings & BLESSING_SPIRITUAL_SHIELD) count++;
    if (blessings & BLESSING_EMBRACE_OF_TIBIA) count++;
    if (blessings & BLESSING_FIRE_OF_SUNS) count++;
    if (blessings & BLESSING_WISDOM_OF_SOLITUDE) count++;
    if (blessings & BLESSING_SPARK_OF_PHOENIX) count++;
    return count;
}

static const char* vocation_name(uint8_t voc)
{
    static const char* const kVocNames[9] = {
        "None", "Knight", "Paladin", "Sorcerer", "Druid",
        "Elite Knight", "Royal Paladin", "Master Sorcerer", "Elder Druid"
    };
    return voc <= 8 ? kVocNames[voc] : "Unknown";
}

static Npc* find_matching_npc(GameWorld* world, const char* target_name,
                              int allow_contains, int* slot_out)
{
    if (slot_out) *slot_out = -1;
    if (!world || !target_name || !*target_name) return 0;
    for (int pass = 0; pass < (allow_contains ? 2 : 1); ++pass) {
        for (int i = 0; i < world->npc_count; ++i) {
            Npc* npc = &world->npcs[i];
            if (!npc->active || !npc->definition) continue;
            int match = (pass == 0)
                ? (strcasecmp(npc->definition->name, target_name) == 0)
                : ci_contains(npc->definition->name, target_name);
            if (match) {
                if (slot_out) *slot_out = i;
                return npc;
            }
        }
    }
    return 0;
}

static int find_nearest_matching_monster(GameWorld* world, int x, int y, int z,
                                         const char* target_name, int allow_contains)
{
    if (!world || !target_name || !*target_name) return -1;
    int best_dist = 0x7FFFFFFF;
    int best_slot = -1;
    int any_monster = allow_contains && (strcasecmp(target_name, "monster") == 0);
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        const Monster* m = &world->monsters[i];
        if (!m->active || !m->definition) continue;
        if (any_monster || strcasecmp(m->definition->name, target_name) == 0 ||
            (allow_contains && ci_contains(m->definition->name, target_name))) {
            int dx = abs((int)m->x - x);
            int dy = abs((int)m->y - y);
            int dz = abs((int)m->z - z);
            int dist = dx + dy + dz * 50;
            if (dist < best_dist) {
                best_dist = dist;
                best_slot = i;
            }
        }
    }
    return best_slot;
}

enum WarpTargetKind { WARP_NONE, WARP_PLAYER, WARP_NPC, WARP_MONSTER };

/* /warpto and /warptome: an exact player, NPC or monster name always wins
 * over a substring match (with 337 NPCs loaded, "rat" would otherwise pick
 * the first NPC whose name happens to contain it). */
static int resolve_warp_target(GameSession* s, const char* name,
                               GameSession** player, int* slot)
{
    for (int allow_contains = 0; allow_contains < 2; ++allow_contains) {
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* other = &s->world->sessions[i];
            if (other != s && other->active && other->logged_in && !other->dead &&
                (strcasecmp(other->name, name) == 0 ||
                 (allow_contains && ci_contains(other->name, name)))) {
                *player = other;
                return WARP_PLAYER;
            }
        }
        if (find_matching_npc(s->world, name, allow_contains, slot)) {
            return WARP_NPC;
        }
        *slot = find_nearest_matching_monster(s->world, s->x, s->y, s->z, name,
                                              allow_contains);
        if (*slot >= 0) {
            return WARP_MONSTER;
        }
    }
    return WARP_NONE;
}

static uint16_t resolve_give_item_alias(const char* name_buf, unsigned* io_action_id)
{
    struct ItemAlias {
        const char* alias;
        uint16_t id;
        uint8_t liquid;
    };
    static const ItemAlias kAliases[] = {
        { "gold", 3031, 0 }, { "platinum", 3035, 0 }, { "crystal", 3043, 0 },
        { "rope", 3003, 0 }, { "shovel", 3457, 0 }, { "pick", 3456, 0 },
        { "rod", 3483, 0 }, { "fishingrod", 3483, 0 },
        { "worm", 3492, 0 }, { "worms", 3492, 0 }, { "fish", 3578, 0 },
        { "scythe", 3453, 0 }, { "sickle", 3296, 0 }, { "machete", 3308, 0 },
        { "key", 2969, 0 }, { "torch", 2856, 0 }, { "rapier", 3272, 0 },
        { "sword", 3264, 0 }, { "shield", 3412, 0 },
        { "meat", 3577, 0 }, { "cheese", 3607, 0 },
        { "backpack", 2854, 0 }, { "bag", 2853, 0 },
        { "rune", 3147, 0 }, { "blank", 3147, 0 }, { "trap", 3481, 0 },
        { "wheat", 3605, 0 }, { "flour", 3603, 0 }, { "dough", 3604, 0 }, { "bread", 3600, 0 },
        { "vial", 2874, 0 }, { "bucket", 2873, 0 }, { "pot", 3465, 0 },
        { "jug", 2882, 0 }, { "mug", 2880, 0 }, { "waterskin", 2901, 0 },
        { "bow", 3350, 0 }, { "arrow", 3447, 0 }, { "arrows", 3447, 0 },
        { "crossbow", 3349, 0 }, { "bolt", 3446, 0 }, { "bolts", 3446, 0 },
        { "spear", 3277, 0 }, { "spears", 3277, 0 },
        { "uh", 3160, 0 }, { "hmm", 3198, 0 }, { "sd", 3155, 0 }, { "gfb", 3191, 0 },
        { "explo", 3200, 0 }, { "explosion", 3200, 0 },
        { "destroyfield", 3148, 0 }, { "df", 3148, 0 },
        { "lmm", 3174, 0 }, { "fireball", 3189, 0 },
        { "mwall", 3180, 0 }, { "magicwall", 3180, 0 },
        { "wild", 3156, 0 }, { "wildgrowth", 3156, 0 },
        { "firebomb", 3192, 0 }, { "poisonbomb", 3173, 0 }, { "energybomb", 3149, 0 },
        { "firefield", 3188, 0 }, { "poisonfield", 3172, 0 }, { "energyfield", 3164, 0 },
        { "parcel", ITEM_PARCEL_STAMPED, 0 }, { "label", ITEM_LABEL, 0 },
        { "letter", ITEM_LETTER_STAMPED, 0 }, { "mailbox", ITEM_MAILBOX_BLUE, 0 },
        { "stealth", ITEM_STEALTH_RING, 0 }, { "power", ITEM_POWER_RING, 0 },
        { "energy", ITEM_ENERGY_RING, 0 }, { "life", ITEM_LIFE_RING, 0 },
        { "time", ITEM_TIME_RING, 0 }, { "swordring", ITEM_SWORD_RING, 0 },
        { "axering", ITEM_AXE_RING, 0 }, { "clubring", ITEM_CLUB_RING, 0 },
        { "dwarven", ITEM_DWARVEN_RING, 0 }, { "roh", ITEM_RING_OF_HEALING, 0 },
        { "aol", ITEM_AMULET_OF_LOSS, 0 },
        { "paralyze", ITEM_PARALYZE_RUNE, 0 }, { "para", ITEM_PARALYZE_RUNE, 0 },
        { "ih", ITEM_INTENSE_HEALING_RUNE, 0 }, { "antidoterune", ITEM_ANTIDOTE_RUNE, 0 },
        { "chameleon", 3178, 0 }, { "convince", 3177, 0 },
        { "scroll", 2821, 0 }, { "book", 2815, 0 }, { "spellbook", 3059, 0 },
        { "lute", 2950, 0 }, { "lyre", 2953, 0 }, { "bed", 2489, 0 },
        { "beer", ITEM_MUG, LIQUID_BEER }, { "wine", ITEM_MUG, LIQUID_WINE },
    };
    for (size_t i = 0; i < sizeof(kAliases) / sizeof(kAliases[0]); ++i) {
        if (strcasecmp(name_buf, kAliases[i].alias) == 0) {
            if (kAliases[i].liquid && io_action_id && *io_action_id == 0) {
                *io_action_id = kAliases[i].liquid;
            }
            return kAliases[i].id;
        }
    }
    uint16_t found_id = 0;
    char found_name[32];
    if (world_map_search_items(name_buf, &found_id, &found_name, 1) > 0) {
        return found_id;
    }
    return 0;
}

static void clear_negative_conditions(GameSession* s)
{
    s->paralyze_until_ms = 0;
    s->drunk_until_ms = 0;
    s->poison_ticks = 0;
    s->poison_damage = 0;
    s->burn_ticks = 0;
    s->energy_ticks = 0;
    s->speed = calculate_player_speed(s);
    broadcast_speed(s);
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
    if (strcmp(text, "/locker") == 0) {
        InventoryItem locker;
        inventory_make_item(3497, 0, &locker);
        floor_add(s->world, s->x, s->y, s->z, locker);
        broadcast_tile_refresh(s->world, s->x, s->y, s->z, 0);
        send_text(s, MESSAGE_EVENT_DEFAULT, "A locker has been placed.");
        return 1;
    }
    if (strcmp(text, "/mailbox") == 0) {
        InventoryItem mb;
        inventory_make_item(ITEM_MAILBOX_BLUE, 0, &mb);
        floor_add(s->world, s->x, s->y, s->z, mb);
        broadcast_tile_refresh(s->world, s->x, s->y, s->z, 0);
        send_text(s, MESSAGE_EVENT_DEFAULT, "A mailbox has been placed.");
        return 1;
    }
    if (strcmp(text, "/clearfight") == 0 || strcmp(text, "/unskull") == 0 || strcmp(text, "/pk clear") == 0) {
        s->skull = SKULL_NONE;
        s->infight_deadline_ms = 0;
        s->attacked_by_players_mask = 0;
        send_icons(s);
        broadcast_creature_skull(s);
        send_text(s, MESSAGE_EVENT_DEFAULT, "Combat status and skulls cleared.");
        return 1;
    }
    if (strcmp(text, "/bless") == 0 || strcmp(text, "/bless all") == 0) {
        s->blessings = BLESSING_ALL;
        if (s->player_index < ACCOUNT_COUNT &&
            s->world->characters[s->player_index].initialized) {
            s->world->characters[s->player_index].blessings = BLESSING_ALL;
        }
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_YELLOW_RINGS);
        send_text(s, MESSAGE_EVENT_DEFAULT, "You have been blessed with all 5 sacred blessings.");
        return 1;
    }
    if (strcmp(text, "/unbless") == 0 || strcmp(text, "/bless remove") == 0) {
        s->blessings = BLESSING_NONE;
        if (s->player_index < ACCOUNT_COUNT &&
            s->world->characters[s->player_index].initialized) {
            s->world->characters[s->player_index].blessings = BLESSING_NONE;
        }
        send_text(s, MESSAGE_EVENT_DEFAULT, "All blessings removed.");
        return 1;
    }
    if (strcmp(text, "/bless check") == 0 || strcmp(text, "/bless info") == 0 || strcmp(text, "/blessings") == 0) {
        char buf[160];
        uint8_t count = count_blessings(s->blessings);
        snprintf(buf, sizeof(buf), "Blessings: %u/5 [Shield:%c, Embrace:%c, Suns:%c, Solitude:%c, Phoenix:%c]",
                 (unsigned)count,
                 (s->blessings & BLESSING_SPIRITUAL_SHIELD) ? 'Y' : 'N',
                 (s->blessings & BLESSING_EMBRACE_OF_TIBIA) ? 'Y' : 'N',
                 (s->blessings & BLESSING_FIRE_OF_SUNS) ? 'Y' : 'N',
                 (s->blessings & BLESSING_WISDOM_OF_SOLITUDE) ? 'Y' : 'N',
                 (s->blessings & BLESSING_SPARK_OF_PHOENIX) ? 'Y' : 'N');
        buf[sizeof(buf) - 1] = 0;
        send_text(s, MESSAGE_EVENT_DEFAULT, buf);
        return 1;
    }
    if (strncmp(text, "/raid", 5) == 0 &&
        (text[5] == 0 || text[5] == ' ' || text[5] == '\t')) {
        const char* rname = text + 5;
        while (*rname == ' ' || *rname == '\t') rname++;
        if (!*rname || strcmp(rname, "list") == 0 || strcmp(rname, "help") == 0) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Available raids: rats, orcs, undead, demodras, orshabaal (or 'random')");
            return 1;
        }
        if (trigger_world_raid(s->world, rname, net_now_ms())) {
            char buf[96];
            snprintf(buf, sizeof(buf), "Raid '%.48s' triggered successfully!", rname);
            buf[sizeof(buf) - 1] = 0;
            send_text(s, MESSAGE_EVENT_DEFAULT, buf);
        } else {
            send_text(s, MESSAGE_FAILURE, "Failed to trigger raid (unknown raid name or no room).");
        }
        return 1;
    }
    if (strncmp(text, "/label", 6) == 0 &&
        (text[6] == 0 || text[6] == ' ' || text[6] == '\t')) {
        const char* label_str = text + 6;
        while (*label_str == ' ' || *label_str == '\t') label_str++;
        if (!*label_str) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: /label <recipient\\ntown> or /label <recipient>");
            return 1;
        }
        InventoryItem* target_item = find_inventory_item_to_label(&s->inventory);
        if (!target_item) {
            send_text(s, MESSAGE_FAILURE, "You do not have a label, letter, or parcel in your inventory.");
            return 1;
        }
        uint16_t text_id = item_text_set(label_str);
        target_item->action_id = text_id;
        char msg[128];
        snprintf(msg, sizeof(msg), "Labeled with: %.96s", label_str);
        msg[sizeof(msg) - 1] = 0;
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strcmp(text, "/stamp") == 0) {
        int stamped = 0;
        for (uint8_t slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
            InventoryItem* it = &s->inventory.slots[slot];
            if (it->type == ITEM_PARCEL_UNSTAMPED) {
                it->type = ITEM_PARCEL_STAMPED;
                stamped++;
            } else if (it->type == ITEM_LETTER_UNSTAMPED) {
                it->type = ITEM_LETTER_STAMPED;
                stamped++;
            }
            if (s->inventory.store && inventory_item_is_container(it) &&
                it->container < INVENTORY_CONTAINER_COUNT &&
                s->inventory.store->containers[it->container].used) {
                InventoryContainer* c = &s->inventory.store->containers[it->container];
                for (uint8_t i = 0; i < c->size; ++i) {
                    if (c->items[i].type == ITEM_PARCEL_UNSTAMPED) {
                        c->items[i].type = ITEM_PARCEL_STAMPED;
                        stamped++;
                    } else if (c->items[i].type == ITEM_LETTER_UNSTAMPED) {
                        c->items[i].type = ITEM_LETTER_STAMPED;
                        stamped++;
                    }
                }
            }
        }
        if (stamped) {
            NetMsgWriter cw;
            out_begin(&cw);
            append_container_window_sync(s, &cw, 1);
            inventory_write_state(&s->inventory, &cw);
            out_send(s, &cw);
            send_text(s, MESSAGE_EVENT_DEFAULT, "You stamped your parcel/letter.");
        } else {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You do not have any unstamped parcels or letters in your inventory.");
        }
        return 1;
    }
    if (((strncmp(text, "/spawn", 6) == 0 && (text[6] == 0 || text[6] == ' ' || text[6] == '\t'))) ||
        ((strncmp(text, "/m", 2) == 0 && (text[2] == 0 || text[2] == ' ' || text[2] == '\t')))) {
        const char* args = (text[1] == 'm') ? text + 2 : text + 6;
        char name[64];
        uint8_t count = 1;
        if (!parse_spawn_arguments(args, name, sizeof(name), &count)) {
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
        } else {
            uint8_t spawned = 0;
            if (!spawn_monsters(s, type, count, &spawned, net_now_ms())) {
                send_text(s, MESSAGE_EVENT_DEFAULT,
                          "There is not enough room to spawn all requested monsters.");
            } else if (spawned < count) {
                char msg[80];
                snprintf(msg, sizeof(msg), "Spawned %u of %u requested %s.",
                         (unsigned)spawned, (unsigned)count, type->name);
                msg[sizeof(msg) - 1] = 0;
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            }
        }
        return 1;
    }
    if (strncmp(text, "/summon", 7) == 0 &&
        (text[7] == 0 || text[7] == ' ' || text[7] == '\t')) {
        char name[64];
        uint8_t count = 1;
        if (!parse_spawn_arguments(text + 7, name, sizeof(name), &count)) {
            send_text(s, MESSAGE_EVENT_DEFAULT,
                      "Usage: /summon monster name [1-4]");
            return 1;
        }
        if (count > 4) count = 4;
        const MonsterDefinition* type = monster_catalog_find_name(name);
        if (!type && (strcmp(name, "rat") == 0 || strcmp(name, "Rat") == 0)) {
            type = monster_catalog_fallback();
        }
        if (!type) {
            char error[192];
            snprintf(error, sizeof(error), "Cannot summon monster: %s",
                     monster_catalog_last_error());
            error[sizeof(error) - 1] = 0;
            send_text(s, MESSAGE_EVENT_DEFAULT, error);
        } else {
            uint8_t spawned = 0;
            if (!summon_monsters(s, type, count, &spawned, net_now_ms())) {
                send_text(s, MESSAGE_EVENT_DEFAULT,
                          "There is not enough room to summon requested monster.");
            } else {
                char msg[80];
                snprintf(msg, sizeof(msg), "Summoned %u %s.",
                         (unsigned)spawned, type->name);
                msg[sizeof(msg) - 1] = 0;
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            }
        }
        return 1;
    }
    if (strncmp(text, "/warpto", 7) == 0 &&
        (text[7] == 0 || text[7] == ' ' || text[7] == '\t')) {
        const char* target_name = text + 7;
        while (*target_name == ' ' || *target_name == '\t') target_name++;
        if (!*target_name) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: /warpto <player|npc|monster>");
            return 1;
        }
        int found = 1;
        int tx = -1, ty = -1, tz = -1;
        const char* found_label = 0;
        GameSession* target_player = 0;
        int target_slot = -1;
        switch (resolve_warp_target(s, target_name, &target_player, &target_slot)) {
        case WARP_PLAYER:
            tx = target_player->x; ty = target_player->y; tz = target_player->z;
            found_label = target_player->name;
            break;
        case WARP_NPC: {
            const Npc* npc = &s->world->npcs[target_slot];
            tx = npc->x; ty = npc->y; tz = npc->z;
            found_label = npc->definition->name;
            break;
        }
        case WARP_MONSTER: {
            const Monster* bm = &s->world->monsters[target_slot];
            tx = bm->x; ty = bm->y; tz = bm->z;
            found_label = bm->definition->name;
            break;
        }
        default:
            found = 0;
            break;
        }
        if (found) {
            int cdx = abs((int)s->x - tx);
            int cdy = abs((int)s->y - ty);
            if (cdx <= 1 && cdy <= 1 && s->z == tz) {
                char msg[96];
                snprintf(msg, sizeof(msg), "Warped to %s.", found_label);
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            } else {
                uint16_t dest_x = (uint16_t)tx, dest_y = (uint16_t)ty;
                find_adjacent_walkable(s->world, tx, ty, tz, &dest_x, &dest_y);
                if (teleport_player(s, dest_x, dest_y, tz)) {
                    char msg[96];
                    snprintf(msg, sizeof(msg), "Warped to %s.", found_label);
                    send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                } else {
                    send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
                }
            }
        } else {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Player, NPC or monster not found.");
        }
        return 1;
    }
    if (strncmp(text, "/warptome", 9) == 0 &&
        (text[9] == 0 || text[9] == ' ' || text[9] == '\t')) {
        const char* target_name = text + 9;
        while (*target_name == ' ' || *target_name == '\t') target_name++;
        if (!*target_name) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: /warptome <player|npc|monster>");
            return 1;
        }
        uint16_t dest_x = s->x, dest_y = s->y;
        find_adjacent_walkable(s->world, s->x, s->y, s->z, &dest_x, &dest_y);

        GameSession* other = 0;
        int slot = -1;
        const char* label = 0;
        int far_x = 0, far_y = 0, far_z = 0;
        int kind = resolve_warp_target(s, target_name, &other, &slot);
        if (kind == WARP_PLAYER) {
            far_x = other->x; far_y = other->y; far_z = other->z;
            label = other->name;
        } else if (kind == WARP_NPC) {
            const Npc* npc = &s->world->npcs[slot];
            far_x = npc->x; far_y = npc->y; far_z = npc->z;
            label = npc->definition->name;
        } else if (kind == WARP_MONSTER) {
            const Monster* bm = &s->world->monsters[slot];
            far_x = bm->x; far_y = bm->y; far_z = bm->z;
            label = bm->definition->name;
        } else {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Player, NPC or monster not found.");
            return 1;
        }
        if (abs(far_x - (int)s->x) > 1 || abs(far_y - (int)s->y) > 1 || far_z != s->z) {
            if (kind == WARP_PLAYER) {
                teleport_player(other, dest_x, dest_y, s->z);
            } else if (kind == WARP_NPC) {
                teleport_npc(s->world, slot, dest_x, dest_y, s->z);
            } else {
                teleport_monster(s->world, slot, dest_x, dest_y, s->z);
            }
        }
        char msg[96];
        snprintf(msg, sizeof(msg), "Warped %s to you.", label);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    {
        unsigned quest_id = 0, quest_value = 0;
        if (sscanf(text, "/setquest %u %u %c", &quest_id, &quest_value, &extra) == 2 &&
            quest_id <= 0xFFFFu && quest_value <= 0xFFFFu) {
            player_set_quest_value(s, (uint16_t)quest_id, (uint16_t)quest_value);
            char msg[64];
            snprintf(msg, sizeof(msg), "Quest value %u set to %u.", quest_id, quest_value);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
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
            int ok = teleport_player(s, x, y, z);
            if (!ok) {
                for (int r = 1; r <= 8 && !ok; r++) {
                    for (int dy = -r; dy <= r && !ok; dy++) {
                        for (int dx = -r; dx <= r && !ok; dx++) {
                            if (dx == -r || dx == r || dy == -r || dy == r) {
                                ok = teleport_player(s, x + dx, y + dy, z);
                            }
                        }
                    }
                }
            }
            if (!ok) {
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
    if (strncmp(text, "/level", 6) == 0 &&
        (text[6] == 0 || text[6] == ' ' || text[6] == '\t')) {
        unsigned lvl = 1;
        if (sscanf(text + 6, "%u", &lvl) == 1 && lvl >= 1 && lvl <= 500) {
            s->level = (uint16_t)lvl;
            uint64_t exp = combat_experience_for_level(lvl);
            s->experience = (uint32_t)(exp > 0xFFFFFFFFu ? 0xFFFFFFFFu : exp);
            s->level_percent = 0;
            s->max_health = (uint16_t)(100 + (lvl - 1) * 15);
            s->health = s->max_health;
            s->max_mana = (uint16_t)((lvl > 1) ? (lvl - 1) * 30 : 0);
            s->mana = s->max_mana;
            send_stats(s);
            char msg[64];
            snprintf(msg, sizeof(msg), "Level set to %u (HP: %u, Mana: %u)",
                     lvl, (unsigned)s->health, (unsigned)s->mana);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
    }
    if (strncmp(text, "/vocation", 9) == 0 &&
        (text[9] == 0 || text[9] == ' ' || text[9] == '\t')) {
        const char* varg = text + 9;
        while (*varg == ' ' || *varg == '\t') ++varg;
        unsigned voc = 0;
        int set_voc = 0;
        if (*varg >= '0' && *varg <= '8' && sscanf(varg, "%u", &voc) == 1 && voc <= 8) {
            set_voc = 1;
        } else if (strncasecmp(varg, "knight", 6) == 0) { voc = 1; set_voc = 1; }
        else if (strncasecmp(varg, "paladin", 7) == 0) { voc = 2; set_voc = 1; }
        else if (strncasecmp(varg, "sorcerer", 8) == 0) { voc = 3; set_voc = 1; }
        else if (strncasecmp(varg, "druid", 5) == 0) { voc = 4; set_voc = 1; }
        else if (strncasecmp(varg, "elite", 5) == 0) { voc = 5; set_voc = 1; }
        else if (strncasecmp(varg, "royal", 5) == 0) { voc = 6; set_voc = 1; }
        else if (strncasecmp(varg, "master", 6) == 0) { voc = 7; set_voc = 1; }
        else if (strncasecmp(varg, "elder", 5) == 0) { voc = 8; set_voc = 1; }
        else if (strncasecmp(varg, "none", 4) == 0) { voc = 0; set_voc = 1; }
        if (set_voc) {
            s->vocation = (uint8_t)voc;
            if (s->player_index < ACCOUNT_COUNT &&
                s->world->characters[s->player_index].initialized) {
                s->world->characters[s->player_index].vocation = s->vocation;
            }
        }
        char msg[80];
        snprintf(msg, sizeof(msg), "Vocation: %u (%s)",
                 (unsigned)s->vocation, vocation_name(s->vocation));
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncmp(text, "/mana", 5) == 0 &&
        (text[5] == 0 || text[5] == ' ' || text[5] == '\t')) {
        unsigned m = 0;
        if (sscanf(text + 5, "%u", &m) == 1 && m <= 10000) {
            s->mana = (uint16_t)m;
            if (s->mana > s->max_mana) s->max_mana = s->mana;
            send_stats(s);
            return 1;
        }
    }
    if (strncmp(text, "/hp", 3) == 0 &&
        (text[3] == 0 || text[3] == ' ' || text[3] == '\t')) {
        unsigned h = 0;
        if (sscanf(text + 3, "%u", &h) == 1 && h > 0 && h <= 10000) {
            s->health = (uint16_t)h;
            broadcast_health(s);
            send_stats(s);
            return 1;
        }
    }
    if (strncmp(text, "/field", 6) == 0 &&
        (text[6] == 0 || text[6] == ' ' || text[6] == '\t')) {
        unsigned item_id = 2118;
        if (sscanf(text + 6, "%u", &item_id) >= 1) {
            InventoryItem field_item;
            if (inventory_make_item((uint16_t)item_id, 0, &field_item)) {
                floor_add(s->world, s->x, s->y, s->z, field_item);
                broadcast_tile_refresh(s->world, s->x, s->y, s->z, 0);
                return 1;
            }
        }
    }
    if (strncmp(text, "/clean", 6) == 0) {
        for (int i = 0; i < MAX_MONSTERS; ++i) {
            if (s->world->monsters[i].active) {
                remove_dead_monster(s->world, i, 0, net_now_ms());
            }
        }
        int fi = 0;
        while (fi < s->world->floor_count) {
            FloorItem* fl = &s->world->floor_items[fi];
            House* h = house_find_by_tile(fl->x, fl->y, fl->z);
            if (!h || !h->owner[0]) {
                int rx = fl->x, ry = fl->y, rz = fl->z;
                floor_remove_world(s->world, fi);
                broadcast_tile_refresh(s->world, rx, ry, rz, 0);
            } else {
                fi++;
            }
        }
        send_text(s, MESSAGE_EVENT_DEFAULT, "Cleaned monsters and non-house floor items.");
        return 1;
    }
    if (strncmp(text, "/mhp", 4) == 0 && (text[4] == 0 || text[4] == ' ' || text[4] == '\t')) {
        unsigned h = 10;
        unsigned target_id = 0;
        int parsed = sscanf(text + 4, "%u %u", &h, &target_id);
        if (parsed >= 1) {
            uint32_t now = net_now_ms();
            if (target_id == 0 && s->attack_target_id != 0) {
                target_id = s->attack_target_id;
            }
            if (target_id != 0) {
                int slot = -1;
                Monster* m = monster_by_id(s->world, target_id, &slot);
                if (m && m->active) {
                    m->health = h;
                    broadcast_monster_health(s->world, m);
                    if (h == 0) {
                        remove_dead_monster(s->world, slot, s, now);
                    }
                }
            } else {
                for (int i = 0; i < MAX_MONSTERS; ++i) {
                    if (s->world->monsters[i].active && s->world->monsters[i].z == s->z) {
                        s->world->monsters[i].health = h;
                        broadcast_monster_health(s->world, &s->world->monsters[i]);
                        if (h == 0) {
                            remove_dead_monster(s->world, i, s, now);
                        }
                    }
                }
            }
            send_text(s, MESSAGE_EVENT_DEFAULT, "Set monster health.");
            return 1;
        }
    }
    if ((strncmp(text, "/item", 5) == 0 && (text[5] == 0 || text[5] == ' ' || text[5] == '\t')) ||
        (strncmp(text, "/give", 5) == 0 && (text[5] == 0 || text[5] == ' ' || text[5] == '\t')) ||
        (strncmp(text, "/i", 2) == 0 && (text[2] == 0 || text[2] == ' ' || text[2] == '\t'))) {
        const char* args = (text[1] == 'i' && text[2] != 't') ? text + 2 : text + 5;
        while (*args == ' ' || *args == '\t') {
            args++;
        }
        if (!*args) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: /give <id|name> [count]");
            return 1;
        }
        unsigned item_id = 0;
        unsigned count = 1;
        unsigned action_id = 0;
        char name_buf[64];
        name_buf[0] = 0;
        if (*args == '"') {
            const char* q = args + 1;
            size_t len = 0;
            while (*q && *q != '"' && len + 1 < sizeof(name_buf)) {
                name_buf[len++] = *q++;
            }
            name_buf[len] = '\0';
            if (*q == '"') ++q;
            sscanf(q, "%u %u", &count, &action_id);
            item_id = resolve_give_item_alias(name_buf, &action_id);
        } else if (sscanf(args, "%u %u %u", &item_id, &count, &action_id) >= 1) {
            /* numeric id parsed */
        } else if (sscanf(args, "%63s %u %u", name_buf, &count, &action_id) >= 1) {
            item_id = resolve_give_item_alias(name_buf, &action_id);
        }
        if (count == 0) count = 1;
        if (count > 100) count = 100;
        if (item_id == 0 || !world_map_item_exists((uint16_t)item_id)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Item does not exist.");
            return 1;
        }
        player_give_or_drop_item_with_action(s, (uint16_t)item_id, count, (uint16_t)action_id);
        refresh_player_equipment_modifiers(s);
        send_inventory_and_stats(s, 1);
        char item_name[64];
        if (!world_map_item_name((uint16_t)item_id, item_name, sizeof(item_name))) {
            snprintf(item_name, sizeof(item_name), "item %u", item_id);
        }
        char msg[96];
        snprintf(msg, sizeof(msg), "Created %u %s.", count, item_name);
        msg[sizeof(msg) - 1] = 0;
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    return text[0] == '/';
}

static void award_experience(GameSession* player, uint32_t amount);
static GameSession* find_player_at(GameWorld* world, int x, int y, int z);
static Monster* find_monster_at(GameWorld* world, int x, int y, int z, int* slot_out);
static void apply_combat_damage_at(GameSession* attacker, int x, int y, int z,
                                   uint32_t damage, uint32_t now);

static int handle_bank_command(GameSession* s, const char* text)
{
    if (!s || !text || (text[0] != '!' && text[0] != '/')) {
        return 0;
    }
    const char* cmd = text + 1;
    if (strcasecmp(cmd, "balance") == 0) {
        char msg[96];
        snprintf(msg, sizeof(msg), "Your bank balance is %u gold.",
                 (unsigned)s->bank_balance);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncasecmp(cmd, "deposit", 7) == 0 &&
        (cmd[7] == ' ' || cmd[7] == '\t')) {
        const char* arg = cmd + 7;
        while (*arg == ' ' || *arg == '\t') ++arg;
        uint32_t amount = 0;
        if (strcasecmp(arg, "all") == 0) {
            amount = inventory_count_money(&s->inventory);
            if (amount == 0) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You do not have any gold with you.");
                return 1;
            }
        } else {
            unsigned parsed = 0;
            if (sscanf(arg, "%u", &parsed) != 1 || parsed == 0) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: !deposit <amount|all>");
                return 1;
            }
            amount = parsed;
        }
        if (inventory_count_money(&s->inventory) < amount ||
            !inventory_delete_money(&s->inventory, amount)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You do not have enough gold.");
            return 1;
        }
        s->bank_balance += amount;
        sync_player_bank_to_character(s);
        send_inventory_and_stats(s, 1);
        char msg[128];
        snprintf(msg, sizeof(msg),
                 "You have deposited %u gold. Your bank balance is now %u gold.",
                 (unsigned)amount, (unsigned)s->bank_balance);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncasecmp(cmd, "withdraw", 8) == 0 &&
        (cmd[8] == ' ' || cmd[8] == '\t')) {
        const char* arg = cmd + 8;
        while (*arg == ' ' || *arg == '\t') ++arg;
        unsigned amount = 0;
        if (sscanf(arg, "%u", &amount) != 1 || amount == 0) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: !withdraw <amount>");
            return 1;
        }
        if (s->bank_balance < amount) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "There is not enough gold on your account.");
            return 1;
        }
        s->bank_balance -= amount;
        sync_player_bank_to_character(s);
        player_give_or_drop_money(s, amount);
        send_inventory_and_stats(s, 1);
        char msg[128];
        snprintf(msg, sizeof(msg),
                 "You have withdrawn %u gold. Your bank balance is now %u gold.",
                 amount, (unsigned)s->bank_balance);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncasecmp(cmd, "transfer", 8) == 0 &&
        (cmd[8] == ' ' || cmd[8] == '\t')) {
        const char* p = cmd + 8;
        while (*p == ' ' || *p == '\t') ++p;
        char target_name[32];
        target_name[0] = 0;
        unsigned amount = 0;
        if (*p == '"') {
            ++p;
            size_t len = 0;
            while (*p && *p != '"' && len + 1 < sizeof(target_name)) {
                target_name[len++] = *p++;
            }
            target_name[len] = 0;
            if (*p == '"') ++p;
            sscanf(p, "%u", &amount);
        } else {
            sscanf(p, "%31s %u", target_name, &amount);
        }
        if (!target_name[0] || amount == 0) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: !transfer <player> <amount>");
            return 1;
        }
        if (s->bank_balance < amount) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "There is not enough gold on your account.");
            return 1;
        }
        int found_idx = -1;
        const AccountRecord* recipient_acc = 0;
        for (uint8_t i = 0; i < ACCOUNT_COUNT; ++i) {
            const AccountRecord* acc = account_by_index(i);
            if (acc && strcasecmp(acc->character, target_name) == 0) {
                found_idx = (int)i;
                recipient_acc = acc;
                break;
            }
        }
        if (found_idx < 0 || !recipient_acc) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "A player with that name does not exist.");
            return 1;
        }
        s->bank_balance -= amount;
        sync_player_bank_to_character(s);
        if (!s->world->characters[found_idx].initialized) {
            initialize_character(s->world, (uint8_t)found_idx);
        }
        s->world->characters[found_idx].bank_balance += amount;
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* other = &s->world->sessions[i];
            if (other->active && other->logged_in && other->player_index == (uint8_t)found_idx) {
                other->bank_balance += amount;
                char nmsg[128];
                snprintf(nmsg, sizeof(nmsg), "%s has transferred %u gold to your bank account.",
                         s->name, amount);
                send_text(other, MESSAGE_EVENT_DEFAULT, nmsg);
                break;
            }
        }
        player_store_save(s->world, (uint8_t)found_idx);
        char msg[128];
        snprintf(msg, sizeof(msg),
                 "You have transferred %u gold to %s. Your bank balance is now %u gold.",
                 amount, recipient_acc->character, (unsigned)s->bank_balance);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    return 0;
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
    if (strncmp(text, "!paralyze", 9) == 0) {
        unsigned duration = 20;
        sscanf(text, "!paralyze %u %c", &duration, &extra);
        s->paralyze_until_ms = net_now_ms() + duration * 1000u;
        s->haste_until_ms = 0;
        s->haste_speed_bonus = 0;
        s->speed = calculate_player_speed(s);
        broadcast_speed(s);
        send_icons(s);
        printf("[%s] %s paralyzed for %u s\n", s->peer_ip, s->name, duration);
        return 1;
    }
    if (strncmp(text, "!drunk", 6) == 0) {
        unsigned duration = 30;
        sscanf(text, "!drunk %u %c", &duration, &extra);
        if (s->inventory.slots[9].type != ITEM_DWARVEN_RING_ACTIVE) {
            s->drunk_until_ms = net_now_ms() + duration * 1000u;
        }
        send_icons(s);
        printf("[%s] %s drunk for %u s\n", s->peer_ip, s->name, duration);
        return 1;
    }
    if (strcmp(text, "!cure") == 0) {
        s->invisible_until_ms = 0;
        s->magic_shield_until_ms = 0;
        s->haste_until_ms = 0;
        s->haste_speed_bonus = 0;
        s->illusion_until_ms = 0;
        s->illusion_looktype = 0;
        s->illusion_lookitem = 0;
        clear_negative_conditions(s);
        broadcast_outfit(s);
        send_icons(s);
        printf("[%s] %s cured of all conditions\n", s->peer_ip, s->name);
        return 1;
    }
    if (strcmp(text, "!kills") == 0 || strcmp(text, "!frags") == 0) {
        char msg[128];
        snprintf(msg, sizeof(msg), "You currently have %u unjustified kill%s.%s",
                 (unsigned)s->unjustified_kills,
                 s->unjustified_kills == 1 ? "" : "s",
                 s->skull == SKULL_RED ? " You have a red skull." : "");
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncasecmp(text, "!createguild ", 13) == 0 || strncasecmp(text, "/createguild ", 13) == 0) {
        const char* gname = text + 13;
        while (*gname == ' ' || *gname == '\t') ++gname;
        if (!*gname || strlen(gname) < 2 || strlen(gname) > 28) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Guild name must be between 2 and 28 characters.");
            return 1;
        }
        snprintf(s->guild_name, sizeof(s->guild_name), "%s", gname);
        snprintf(s->guild_rank, sizeof(s->guild_rank), "Leader");
        s->guild_nick[0] = '\0';
        s->guild_invited_to[0] = '\0';
        save_character_state(s);
        char msg[128];
        snprintf(msg, sizeof(msg), "You have founded the guild '%s' as Leader.", s->guild_name);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncasecmp(text, "!inviteguild ", 13) == 0 || strncasecmp(text, "!invite ", 8) == 0) {
        if (!s->guild_name[0] || (strcasecmp(s->guild_rank, "Leader") != 0 && strcasecmp(s->guild_rank, "Vice-Leader") != 0)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Only a guild Leader or Vice-Leader can invite players.");
            return 1;
        }
        const char* tname = strchr(text, ' ');
        while (tname && (*tname == ' ' || *tname == '\t')) ++tname;
        if (!tname || !*tname) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: !inviteguild <PlayerName>");
            return 1;
        }
        const AccountRecord* acc = account_by_name(tname);
        if (!acc || acc->player_index >= ACCOUNT_COUNT) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "A player with that name does not exist.");
            return 1;
        }
        initialize_character(s->world, acc->player_index);
        snprintf(s->world->characters[acc->player_index].guild_invited_to,
                 sizeof(s->world->characters[acc->player_index].guild_invited_to),
                 "%s", s->guild_name);
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* p = &s->world->sessions[i];
            if (p->active && p->logged_in && p->player_index == acc->player_index) {
                snprintf(p->guild_invited_to, sizeof(p->guild_invited_to), "%s", s->guild_name);
                char imsg[128];
                snprintf(imsg, sizeof(imsg), "%s has invited you to join the guild '%s'. Say !joinguild to accept.",
                         s->name, s->guild_name);
                send_text(p, MESSAGE_EVENT_DEFAULT, imsg);
                break;
            }
        }
        char msg[128];
        snprintf(msg, sizeof(msg), "%s has been invited to join %s.", acc->character, s->guild_name);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncasecmp(text, "!joinguild", 10) == 0) {
        if (!s->guild_invited_to[0]) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You have not been invited to any guild.");
            return 1;
        }
        snprintf(s->guild_name, sizeof(s->guild_name), "%s", s->guild_invited_to);
        snprintf(s->guild_rank, sizeof(s->guild_rank), "Member");
        s->guild_nick[0] = '\0';
        s->guild_invited_to[0] = '\0';
        save_character_state(s);
        char msg[128];
        snprintf(msg, sizeof(msg), "You have joined the guild '%s'!", s->guild_name);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strncasecmp(text, "!setguildrank ", 14) == 0) {
        if (!s->guild_name[0] || strcasecmp(s->guild_rank, "Leader") != 0) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Only a guild Leader can change member ranks.");
            return 1;
        }
        const char* args = text + 14;
        const char* comma = strchr(args, ',');
        if (!comma) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Usage: !setguildrank <PlayerName>, <RankName>");
            return 1;
        }
        char tname[32];
        size_t nlen = (size_t)(comma - args);
        while (nlen > 0 && (args[0] == ' ' || args[0] == '\t')) { ++args; --nlen; }
        while (nlen > 0 && (args[nlen - 1] == ' ' || args[nlen - 1] == '\t')) --nlen;
        if (nlen == 0 || nlen >= sizeof(tname)) return 1;
        memcpy(tname, args, nlen);
        tname[nlen] = '\0';
        const char* rname = comma + 1;
        while (*rname == ' ' || *rname == '\t') ++rname;
        if (!*rname || strlen(rname) > 28) return 1;

        const AccountRecord* acc = account_by_name(tname);
        if (!acc || acc->player_index >= ACCOUNT_COUNT) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Player not found.");
            return 1;
        }
        initialize_character(s->world, acc->player_index);
        CharacterRuntimeState* ch = &s->world->characters[acc->player_index];
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* p = &s->world->sessions[i];
            if (p->active && p->logged_in && p->player_index == acc->player_index) {
                if (strcasecmp(p->guild_name, s->guild_name) != 0) {
                    send_text(s, MESSAGE_EVENT_DEFAULT, "That player is not in your guild.");
                    return 1;
                }
                snprintf(p->guild_rank, sizeof(p->guild_rank), "%s", rname);
                save_character_state(p);
                char msg[128];
                snprintf(msg, sizeof(msg), "%s's guild rank has been set to %s.", p->name, p->guild_rank);
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                return 1;
            }
        }
        if (strcasecmp(ch->guild_name, s->guild_name) != 0) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "That player is not in your guild.");
            return 1;
        }
        snprintf(ch->guild_rank, sizeof(ch->guild_rank), "%s", rname);
        player_store_save(s->world, acc->player_index);
        char msg[128];
        snprintf(msg, sizeof(msg), "%s's guild rank has been set to %s.", acc->character, ch->guild_rank);
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    if (strcasecmp(text, "!guild") == 0 || strcasecmp(text, "/guild") == 0) {
        if (!s->guild_name[0]) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You are not in a guild.");
        } else {
            char msg[128];
            snprintf(msg, sizeof(msg), "You are %s of the guild '%s'.",
                     s->guild_rank[0] ? s->guild_rank : "Member", s->guild_name);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        }
        return 1;
    }
    if (strcmp(text, "!leaveguild") == 0) {
        if (!s->guild_name[0]) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You are not in a guild.");
            return 1;
        }
        s->guild_name[0] = '\0';
        s->guild_rank[0] = '\0';
        s->guild_nick[0] = '\0';
        save_character_state(s);
        send_text(s, MESSAGE_EVENT_DEFAULT, "You have left your guild.");
        return 1;
    }

    /* ---- 20 New Console Commands (Batch A: 1..10, Batch B: 11..20) ---- */
    if (text[0] == '!' || text[0] == '/') {
        const char* cmd = text + 1;
        /* 1. !online / /online / !who / /who */
        if (strcasecmp(cmd, "online") == 0 || strcasecmp(cmd, "who") == 0) {
            char msg[240];
            int count = 0;
            size_t pos = 0;
            for (int i = 0; i < s->world->session_count; ++i) {
                const GameSession* p = &s->world->sessions[i];
                if (p->active && p->logged_in) ++count;
            }
            pos = (size_t)snprintf(msg, sizeof(msg), "Players online (%d): ", count);
            int first = 1;
            for (int i = 0; i < s->world->session_count && pos + 32 < sizeof(msg); ++i) {
                const GameSession* p = &s->world->sessions[i];
                if (p->active && p->logged_in) {
                    int n = snprintf(msg + pos, sizeof(msg) - pos, "%s%s [%u]",
                                     first ? "" : ", ", p->name, (unsigned)p->level);
                    if (n > 0) pos += (size_t)n;
                    first = 0;
                }
            }
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 2. !uptime / /uptime */
        if (strcasecmp(cmd, "uptime") == 0) {
            uint32_t now_ms = net_now_ms();
            uint32_t secs = now_ms / 1000u;
            unsigned hrs = secs / 3600u;
            unsigned mins = (secs % 3600u) / 60u;
            unsigned rem_s = secs % 60u;
            char msg[128];
            snprintf(msg, sizeof(msg), "Server uptime: %uh %um %us (%u ms).",
                     hrs, mins, rem_s, (unsigned)now_ms);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 3. !serverinfo / /serverinfo */
        if (strcasecmp(cmd, "serverinfo") == 0) {
            int active_mon = 0;
            for (int i = 0; i < MAX_MONSTERS; ++i) {
                if (s->world->monsters[i].active) ++active_mon;
            }
            char msg[240];
            snprintf(msg, sizeof(msg),
                     "TibiaESP 7.70 Server | Monsters: %d/%d | NPCs: %d | Houses: %d | Portals: %d | Rules: %d | FloorItems: %d/%d",
                     active_mon, MAX_MONSTERS, (int)s->world->npc_count,
                     houses_count(), world_map_portal_count(),
                     world_map_coord_rule_count(),
                     (int)s->world->floor_count, FLOOR_ITEM_CAPACITY);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 4. !mystats / /stats / !stats */
        if (strcasecmp(cmd, "mystats") == 0 || strcasecmp(cmd, "stats") == 0) {
            char msg[240];
            snprintf(msg, sizeof(msg),
                     "Stats for %s: Level %u (%s) | Exp %u | HP %u/%u | Mana %u/%u | Speed %u | Bank %u gp",
                     s->name, (unsigned)s->level,
                     vocation_name(s->vocation),
                     (unsigned)s->experience,
                     (unsigned)s->health, (unsigned)s->max_health,
                     (unsigned)s->mana, (unsigned)s->max_mana,
                     (unsigned)s->speed, (unsigned)s->bank_balance);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 5. !skills / /skills */
        if (strcasecmp(cmd, "skills") == 0) {
            char msg[240];
            snprintf(msg, sizeof(msg),
                     "Skills: Fist %u (%u%%) | Club %u (%u%%) | Sword %u (%u%%) | Axe %u (%u%%) | Dist %u (%u%%) | Shield %u (%u%%) | Fish %u (%u%%)",
                     (unsigned)get_player_effective_skill(s, 0), (unsigned)s->skill_percents[0],
                     (unsigned)get_player_effective_skill(s, 1), (unsigned)s->skill_percents[1],
                     (unsigned)get_player_effective_skill(s, 2), (unsigned)s->skill_percents[2],
                     (unsigned)get_player_effective_skill(s, 3), (unsigned)s->skill_percents[3],
                     (unsigned)get_player_effective_skill(s, 4), (unsigned)s->skill_percents[4],
                     (unsigned)get_player_effective_skill(s, 5), (unsigned)s->skill_percents[5],
                     (unsigned)get_player_effective_skill(s, 6), (unsigned)s->skill_percents[6]);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 6. !quests / /quests */
        if (strcasecmp(cmd, "quests") == 0) {
            int qcount = 0;
            char qlist[160];
            size_t qpos = 0;
            qlist[0] = '\0';
            for (int qid = 0; qid < 512; ++qid) {
                if (s->quests_completed[qid >> 3] & (1u << (qid & 7))) {
                    ++qcount;
                    if (qpos + 12 < sizeof(qlist)) {
                        int n = snprintf(qlist + qpos, sizeof(qlist) - qpos,
                                         "%s%d", qpos ? ", " : "", qid);
                        if (n > 0) qpos += (size_t)n;
                    }
                }
            }
            char msg[240];
            snprintf(msg, sizeof(msg), "Completed quests (%d): %s",
                     qcount, qcount ? qlist : "none");
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 7. !spells / /spells and !learnspell / /learnspell */
        if (strncasecmp(cmd, "learnspell", 10) == 0 &&
            (cmd[10] == '\0' || cmd[10] == ' ' || cmd[10] == '\t')) {
            char sp_arg[48];
            if (!extract_spell_or_cmd_arg(cmd, 10, sp_arg, sizeof(sp_arg))) {
                send_text(s, MESSAGE_FAILURE, "Usage: !learnspell <spell words/name/all>");
                return 1;
            }
            int learned = 0;
            for (uint16_t sid = 1; sid < 120; ++sid) {
                const char* sname = npc_spell_name(sid);
                const char* swords = npc_spell_words(sid);
                if (!sname) continue;
                if (strcasecmp(sp_arg, "all") == 0 ||
                    strcasecmp(sp_arg, sname) == 0 ||
                    (swords && strcasecmp(sp_arg, swords) == 0) ||
                    atoi(sp_arg) == (int)sid) {
                    player_learn_spell(s, (uint8_t)sid);
                    learned++;
                }
            }
            if (learned > 0) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You have learned the spell.");
            } else {
                send_text(s, MESSAGE_FAILURE, "Spell not found.");
            }
            return 1;
        }
        if (strcasecmp(cmd, "spells") == 0) {
            int scount = 0;
            for (uint16_t sid = 1; sid < 120; ++sid) {
                if (player_knows_spell(s, (uint8_t)sid)) ++scount;
            }
            char msg[200];
            snprintf(msg, sizeof(msg),
                     "Known spells: %d learned (+ built-in 7.7 spells: exiva, exura, exura gran, exura vita, exura sio, exani hur, exani tera, exevo pan, utevo lux, utani hur, exori, etc.).",
                     scount);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 8. !outfit / /outfit */
        if (strncasecmp(cmd, "outfit", 6) == 0 &&
            (cmd[6] == '\0' || cmd[6] == ' ' || cmd[6] == '\t')) {
            unsigned lt = 0, h = s->look_head, b = s->look_body, l = s->look_legs, f = s->look_feet;
            int n = sscanf(cmd + 6, "%u %u %u %u %u", &lt, &h, &b, &l, &f);
            if (n >= 1 && lt > 0 && lt <= 255) {
                s->looktype = (uint16_t)lt;
                if (n >= 5) {
                    s->look_head = (uint8_t)h;
                    s->look_body = (uint8_t)b;
                    s->look_legs = (uint8_t)l;
                    s->look_feet = (uint8_t)f;
                }
                s->illusion_until_ms = 0;
                broadcast_outfit(s);
                char msg[96];
                snprintf(msg, sizeof(msg), "Outfit set to looktype %u.", lt);
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            } else {
                send_outfit_dialog(s);
                send_text(s, MESSAGE_EVENT_DEFAULT, "Opened outfit dialog (or use !outfit <looktype>).");
            }
            return 1;
        }
        /* 9. !town / /town [name] */
        if (strncasecmp(cmd, "town", 4) == 0 &&
            (cmd[4] == '\0' || cmd[4] == ' ' || cmd[4] == '\t')) {
            char tname[32];
            uint16_t tx = s->temple_x ? s->temple_x : 32369;
            uint16_t ty = s->temple_y ? s->temple_y : 32241;
            uint8_t tz = s->temple_z ? s->temple_z : 7;
            const char* label = "Temple";
            if (extract_spell_or_cmd_arg(cmd, 4, tname, sizeof(tname))) {
                if (strncasecmp(tname, "thais", 5) == 0) { tx = 32369; ty = 32241; tz = 7; label = "Thais"; }
                else if (strncasecmp(tname, "carlin", 6) == 0) { tx = 32360; ty = 31782; tz = 7; label = "Carlin"; }
                else if (strncasecmp(tname, "venore", 6) == 0) { tx = 32957; ty = 32076; tz = 7; label = "Venore"; }
                else if (strncasecmp(tname, "kazo", 4) == 0) { tx = 32649; ty = 31925; tz = 11; label = "Kazordoon"; }
                else if (strncasecmp(tname, "ab", 2) == 0) { tx = 32732; ty = 31634; tz = 7; label = "Ab'Dendriel"; }
                else if (strncasecmp(tname, "rook", 4) == 0) { tx = 32097; ty = 32219; tz = 7; label = "Rookgaard"; }
                else if (strncasecmp(tname, "edron", 5) == 0) { tx = 33217; ty = 31814; tz = 8; label = "Edron"; }
                else if (strncasecmp(tname, "dara", 4) == 0) { tx = 33213; ty = 32454; tz = 1; label = "Darashia"; }
                else if (strncasecmp(tname, "ank", 3) == 0) { tx = 33194; ty = 32853; tz = 8; label = "Ankrahmun"; }
                else if (strncasecmp(tname, "port", 4) == 0) { tx = 32595; ty = 32744; tz = 6; label = "Port Hope"; }
                else {
                    send_text(s, MESSAGE_EVENT_DEFAULT, "Unknown town. Available: thais, carlin, venore, kazordoon, ab, rookgaard, edron, darashia, ankrahmun, porthope.");
                    return 1;
                }
            }
            if (!teleport_player(s, tx, ty, tz)) {
                for (int r = 1; r <= 3; ++r) {
                    int done = 0;
                    for (int dy = -r; dy <= r && !done; ++dy) {
                        for (int dx = -r; dx <= r && !done; ++dx) {
                            if (teleport_player(s, tx + dx, ty + dy, tz)) done = 1;
                        }
                    }
                    if (done) break;
                }
            }
            broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_TELEPORT);
            char msg[96];
            snprintf(msg, sizeof(msg), "Teleported to %s (%u, %u, %u).", label, (unsigned)s->x, (unsigned)s->y, (unsigned)s->z);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 10. !save / /save */
        if (strcasecmp(cmd, "save") == 0) {
            save_character_state(s);
            int psaved = player_store_save_all(s->world);
            houses_save();
            int dsaved = world_map_save_all_dirty();
            char msg[128];
            snprintf(msg, sizeof(msg), "World state saved (%d characters, %d dirty sectors).", psaved, dsaved);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 11. !inspect / /inspect [target] */
        if (strncasecmp(cmd, "inspect", 7) == 0 &&
            (cmd[7] == '\0' || cmd[7] == ' ' || cmd[7] == '\t')) {
            char tname[64];
            if (extract_spell_or_cmd_arg(cmd, 7, tname, sizeof(tname))) {
                for (int i = 0; i < s->world->session_count; ++i) {
                    const GameSession* p = &s->world->sessions[i];
                    if (p->active && p->logged_in && strcasecmp(p->name, tname) == 0) {
                        char msg[192];
                        snprintf(msg, sizeof(msg), "Inspect Player %s: Pos (%u,%u,%u) | Lvl %u | HP %u/%u | Mana %u/%u | Speed %u",
                                 p->name, (unsigned)p->x, (unsigned)p->y, (unsigned)p->z,
                                 (unsigned)p->level, (unsigned)p->health, (unsigned)p->max_health,
                                 (unsigned)p->mana, (unsigned)p->max_mana, (unsigned)p->speed);
                        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                        return 1;
                    }
                }
                const Npc* npc = find_matching_npc(s->world, tname, 0, 0);
                if (npc) {
                    char msg[160];
                    snprintf(msg, sizeof(msg), "Inspect NPC %s: Pos (%u,%u,%u) | ID 0x%08X",
                             npc->definition->name, (unsigned)npc->x, (unsigned)npc->y, (unsigned)npc->z,
                             (unsigned)npc->id);
                    send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                    return 1;
                }
            }
            int dx = 0, dy = 0;
            direction_delta(s->dir, &dx, &dy);
            int ix = s->x + dx, iy = s->y + dy, iz = s->z;
            WorldMapTile itile;
            get_tile(s->world, ix, iy, iz, &itile);
            int mslot = -1;
            Monster* im = find_monster_at(s->world, ix, iy, iz, &mslot);
            char msg[220];
            if (im && im->definition) {
                snprintf(msg, sizeof(msg), "Inspect Tile (%d,%d,%d): Monster %s (HP %u/%u) | Static items: %u",
                         ix, iy, iz, im->definition->name, (unsigned)im->health,
                         (unsigned)im->definition->max_hit_points, (unsigned)itile.count);
            } else {
                uint16_t top_id = itile.count > 0 ? itile.items[itile.count - 1].id : 0;
                snprintf(msg, sizeof(msg), "Inspect Tile (%d,%d,%d): Static items: %u (top ID %u) | Walkable: %d",
                         ix, iy, iz, (unsigned)itile.count, (unsigned)top_id,
                         world_map_is_walkable(ix, iy, iz));
            }
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 12. !addexp / /addexp <amount> */
        if (strncasecmp(cmd, "addexp", 6) == 0 &&
            (cmd[6] == ' ' || cmd[6] == '\t')) {
            unsigned exp_add = 0;
            if (sscanf(cmd + 6, "%u", &exp_add) == 1 && exp_add > 0) {
                award_experience(s, exp_add);
                char msg[128];
                snprintf(msg, sizeof(msg), "Added %u experience. You are now level %u (%u exp).",
                         exp_add, (unsigned)s->level, (unsigned)s->experience);
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                return 1;
            }
        }
        /* 13. !clearinv / /clearinv */
        if (strcasecmp(cmd, "clearinv") == 0) {
            for (int slot = INVENTORY_FIRST_SLOT; slot <= INVENTORY_LAST_SLOT; ++slot) {
                inventory_release_item(&s->world->inventory_store, &s->inventory.slots[slot]);
                memset(&s->inventory.slots[slot], 0, sizeof(s->inventory.slots[slot]));
                s->inventory.slots[slot].container = INVENTORY_NO_CONTAINER;
            }
            refresh_player_equipment_modifiers(s);
            send_inventory_and_stats(s, 1);
            send_text(s, MESSAGE_EVENT_DEFAULT, "Inventory cleared.");
            return 1;
        }
        /* 14. !fullheal / /fullheal / !restore / /restore */
        if (strcasecmp(cmd, "fullheal") == 0 || strcasecmp(cmd, "restore") == 0) {
            s->health = s->max_health;
            s->mana = s->max_mana;
            s->food_seconds = 1200;
            s->next_spell_ms = 0;
            clear_negative_conditions(s);
            broadcast_health(s);
            broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_MAGIC_ENERGY);
            send_stats(s);
            send_icons(s);
            send_text(s, MESSAGE_EVENT_DEFAULT, "Health, mana, and conditions fully restored.");
            return 1;
        }
        /* 15. !killmonsters / /killmonsters [radius] */
        if (strncasecmp(cmd, "killmonsters", 12) == 0 &&
            (cmd[12] == '\0' || cmd[12] == ' ' || cmd[12] == '\t')) {
            int radius = 8;
            sscanf(cmd + 12, "%d", &radius);
            if (radius < 1) radius = 1;
            if (radius > 50) radius = 50;
            int killed = 0;
            uint32_t now = net_now_ms();
            for (int i = 0; i < MAX_MONSTERS; ++i) {
                Monster* m = &s->world->monsters[i];
                if (m->active && m->z == s->z) {
                    int dx = abs((int)m->x - (int)s->x);
                    int dy = abs((int)m->y - (int)s->y);
                    if (dx <= radius && dy <= radius) {
                        remove_dead_monster(s->world, i, s, now);
                        ++killed;
                    }
                }
            }
            char msg[96];
            snprintf(msg, sizeof(msg), "Killed %d monster(s) within radius %d.", killed, radius);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
        /* 16. !worldlight / /worldlight <level> [color] */
        if (strncasecmp(cmd, "worldlight", 10) == 0 &&
            (cmd[10] == ' ' || cmd[10] == '\t')) {
            unsigned lvl = 250, col = 215;
            if (sscanf(cmd + 10, "%u %u", &lvl, &col) >= 1) {
                if (lvl > 255) lvl = 255;
                if (col > 255) col = 255;
                for (int i = 0; i < s->world->session_count; ++i) {
                    GameSession* viewer = &s->world->sessions[i];
                    if (viewer->active && viewer->logged_in) {
                        NetMsgWriter w;
                        out_begin(&w);
                        nmw_u8(&w, SERVER_WORLD_LIGHT);
                        nmw_u8(&w, (uint8_t)lvl);
                        nmw_u8(&w, (uint8_t)col);
                        out_send(viewer, &w);
                    }
                }
                char msg[96];
                snprintf(msg, sizeof(msg), "World light set to level %u, color %u.", lvl, col);
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                return 1;
            }
        }
        /* 17. !findnpc / /findnpc <name> */
        if (strncasecmp(cmd, "findnpc", 7) == 0 &&
            (cmd[7] == ' ' || cmd[7] == '\t')) {
            char q[64];
            if (extract_spell_or_cmd_arg(cmd, 7, q, sizeof(q))) {
                const Npc* npc = find_matching_npc(s->world, q, 1, 0);
                if (npc) {
                    char msg[128];
                    snprintf(msg, sizeof(msg), "NPC %s is at (%u, %u, %u).",
                             npc->definition->name, (unsigned)npc->x, (unsigned)npc->y, (unsigned)npc->z);
                    send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                    return 1;
                }
                send_text(s, MESSAGE_EVENT_DEFAULT, "NPC not found.");
                return 1;
            }
        }
        /* 18. !findmon / /findmon <name> */
        if (strncasecmp(cmd, "findmon", 7) == 0 &&
            (cmd[7] == ' ' || cmd[7] == '\t')) {
            char q[64];
            if (extract_spell_or_cmd_arg(cmd, 7, q, sizeof(q))) {
                const MonsterDefinition* mdef = monster_catalog_find_name(q);
                int best_slot = find_nearest_matching_monster(s->world, s->x, s->y, s->z, q, 0);
                char msg[192];
                if (best_slot >= 0) {
                    const Monster* bm = &s->world->monsters[best_slot];
                    snprintf(msg, sizeof(msg), "Monster %s active at (%u, %u, %u) | HP %u/%u | Exp %u.",
                             bm->definition->name, (unsigned)bm->x, (unsigned)bm->y, (unsigned)bm->z,
                             (unsigned)bm->health, (unsigned)bm->definition->max_hit_points,
                             (unsigned)bm->definition->experience);
                } else if (mdef) {
                    snprintf(msg, sizeof(msg), "Monster %s (catalog): MaxHP %u | Exp %u | Speed %u (none currently active).",
                             mdef->name, (unsigned)mdef->max_hit_points,
                             (unsigned)mdef->experience, (unsigned)mdef->speed);
                } else {
                    snprintf(msg, sizeof(msg), "Monster '%s' not found in catalog.", q);
                }
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                return 1;
            }
        }
        /* 19. !finditem / /finditem <name> */
        if (strncasecmp(cmd, "finditem", 8) == 0 &&
            (cmd[8] == ' ' || cmd[8] == '\t')) {
            char q[64];
            if (extract_spell_or_cmd_arg(cmd, 8, q, sizeof(q))) {
                uint16_t ids[5];
                char names[5][32];
                int n = world_map_search_items(q, ids, names, 5);
                if (n <= 0) {
                    send_text(s, MESSAGE_EVENT_DEFAULT, "No matching items found.");
                    return 1;
                }
                char msg[240];
                size_t pos = (size_t)snprintf(msg, sizeof(msg), "Items matching '%s': ", q);
                for (int i = 0; i < n && pos + 40 < sizeof(msg); ++i) {
                    int w = snprintf(msg + pos, sizeof(msg) - pos, "%s%u (%s)",
                                     i > 0 ? ", " : "", (unsigned)ids[i], names[i]);
                    if (w > 0) pos += (size_t)w;
                }
                send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                return 1;
            }
        }
        /* 20. !bench / /bench */
        if (strcasecmp(cmd, "bench") == 0) {
            uint32_t t0 = net_now_ms();
            WorldMapTile btile;
            int walkable_hits = 0;
            uint16_t pdx = 0, pdy = 0;
            uint8_t pdz = 0, pset = 0;
            for (int i = 0; i < 500; ++i) {
                int bx = (int)s->x + (i % 15) - 7;
                int by = (int)s->y + ((i / 15) % 11) - 5;
                if (get_tile(s->world, bx, by, s->z, &btile)) ++walkable_hits;
                world_map_find_portal(bx, by, s->z, &pdx, &pdy, &pdz, &pset);
                house_find_by_tile(bx, by, s->z);
            }
            uint32_t dt = net_now_ms() - t0;
            char msg[160];
            snprintf(msg, sizeof(msg),
                     "Benchmark: 1,500 spatial lookups (500 tile + 500 portal + 500 house) completed in %u ms (%d tile hits).",
                     (unsigned)dt, walkable_hits);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
    }
    return 0;
}

static GameSession* find_online_player_by_name(GameWorld* world, const char* name)
{
    if (!world || !name || !name[0]) {
        return 0;
    }
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* p = &world->sessions[i];
        if (p->active && p->logged_in && !p->dead &&
            strcasecmp(p->name, name) == 0) {
            return p;
        }
    }
    return 0;
}

static void cure_player_paralysis(GameSession* p)
{
    if (p && p->paralyze_until_ms) {
        p->paralyze_until_ms = 0;
        p->speed = calculate_player_speed(p);
        broadcast_speed(p);
        send_icons(p);
    }
}

static int spell_fail_puff(GameSession* s, const char* msg)
{
    send_text(s, MESSAGE_EVENT_DEFAULT, msg);
    if (s->active && s->logged_in) {
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_PUFF);
    }
    return 1;
}

static int spell_check_exhaust_and_mana(GameSession* s, uint32_t now, uint16_t mana_cost)
{
    if ((int32_t)(now - s->next_spell_ms) < 0) {
        return spell_fail_puff(s, "You are exhausted.");
    }
    if (s->mana < mana_cost) {
        return spell_fail_puff(s, "You do not have enough mana.");
    }
    return 0;
}

static int handle_spell(GameSession* s, const char* text, uint32_t now)
{
    /* Find Person: exiva "Player" or exiva Player */
    if (strncasecmp(text, "exiva", 5) == 0 &&
        (text[5] == ' ' || text[5] == '\t' || text[5] == '"')) {
        char target_name[64];
        if (!extract_spell_or_cmd_arg(text, 5, target_name, sizeof(target_name))) {
            return 0;
        }
        if (spell_check_exhaust_and_mana(s, now, 20)) {
            return 1;
        }
        GameSession* target = find_online_player_by_name(s->world, target_name);
        if (!target) {
            return spell_fail_puff(s, "A player with this name is not online.");
        }
        s->mana = (uint16_t)(s->mana - 20);
        s->next_spell_ms = now + SPELL_EXHAUSTION_MS;
        send_spatial_speech(s, TALKTYPE_SAY, text);
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_MAGIC_ENERGY);
        send_stats(s);

        int dx = (int)target->x - (int)s->x;
        int dy = (int)target->y - (int)s->y;
        int dz = (int)target->z - (int)s->z;
        int adx = dx < 0 ? -dx : dx;
        int ady = dy < 0 ? -dy : dy;
        int dist = adx > ady ? adx : ady;

        const char* dir_str = "north";
        if (adx > 2 * ady) {
            dir_str = (dx > 0) ? "east" : "west";
        } else if (ady > 2 * adx) {
            dir_str = (dy > 0) ? "south" : "north";
        } else if (dx > 0 && dy < 0) {
            dir_str = "north-east";
        } else if (dx > 0 && dy > 0) {
            dir_str = "south-east";
        } else if (dx < 0 && dy > 0) {
            dir_str = "south-west";
        } else {
            dir_str = "north-west";
        }

        char msg[160];
        if (dist <= 4) {
            if (dz == 0) {
                snprintf(msg, sizeof(msg), "%s is standing next to you.", target->name);
            } else if (dz < 0) {
                snprintf(msg, sizeof(msg), "%s is above you.", target->name);
            } else {
                snprintf(msg, sizeof(msg), "%s is below you.", target->name);
            }
        } else if (dist <= 100) {
            if (dz == 0) {
                snprintf(msg, sizeof(msg), "%s is to the %s.", target->name, dir_str);
            } else if (dz < 0) {
                snprintf(msg, sizeof(msg), "%s is on a higher level to the %s.", target->name, dir_str);
            } else {
                snprintf(msg, sizeof(msg), "%s is on a lower level to the %s.", target->name, dir_str);
            }
        } else if (dist <= 274) {
            snprintf(msg, sizeof(msg), "%s is far to the %s.", target->name, dir_str);
        } else {
            snprintf(msg, sizeof(msg), "%s is very far to the %s.", target->name, dir_str);
        }
        send_text(s, MESSAGE_INFO_DESCR, msg);
        return 1;
    }

    /* Heal Friend: exura sio "Player" or exura sio Player */
    if (strncasecmp(text, "exura sio", 9) == 0 &&
        (text[9] == ' ' || text[9] == '\t' || text[9] == '"')) {
        char target_name[64];
        if (!extract_spell_or_cmd_arg(text, 9, target_name, sizeof(target_name))) {
            return 0;
        }
        if (spell_check_exhaust_and_mana(s, now, 70)) {
            return 1;
        }
        GameSession* target = find_online_player_by_name(s->world, target_name);
        if (!target || target->z != s->z ||
            abs((int)target->x - (int)s->x) > 7 ||
            abs((int)target->y - (int)s->y) > 7) {
            return spell_fail_puff(s, "Player is not in range.");
        }
        s->mana = (uint16_t)(s->mana - 70);
        s->next_spell_ms = now + SPELL_EXHAUSTION_MS;
        uint32_t heal = 120u + (uint32_t)s->level * 2u;
        uint32_t nhp = (uint32_t)target->health + heal;
        target->health = (uint16_t)(nhp < target->max_health ? nhp : target->max_health);
        cure_player_paralysis(target);
        broadcast_health(target);
        send_stats(target);
        send_spatial_speech(s, TALKTYPE_SAY, text);
        broadcast_magic_effect(s, target->x, target->y, target->z, EFFECT_MAGIC_ENERGY);
        send_stats(s);
        return 1;
    }

    /* Levitate: exani hur "up" / exani hur "down" */
    if (strncasecmp(text, "exani hur", 9) == 0 &&
        (text[9] == ' ' || text[9] == '\t' || text[9] == '"')) {
        char arg[32];
        if (!extract_spell_or_cmd_arg(text, 9, arg, sizeof(arg))) {
            return 0;
        }
        if (spell_check_exhaust_and_mana(s, now, 50)) {
            return 1;
        }
        int dx = 0, dy = 0;
        direction_delta(s->dir, &dx, &dy);
        int nz = (strcasecmp(arg, "up") == 0) ? ((int)s->z - 1)
               : (strcasecmp(arg, "down") == 0) ? ((int)s->z + 1) : -1;
        if (nz < 0 || nz > 15 || !teleport_player(s, (int)s->x + dx, (int)s->y + dy, nz)) {
            return spell_fail_puff(s, "Sorry, not possible.");
        }
        s->mana = (uint16_t)(s->mana - 50);
        s->next_spell_ms = now + SPELL_EXHAUSTION_MS;
        send_spatial_speech(s, TALKTYPE_SAY, text);
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_TELEPORT);
        send_stats(s);
        return 1;
    }

    /* Magic Rope: exani tera */
    if (strcasecmp(text, "exani tera") == 0) {
        if (spell_check_exhaust_and_mana(s, now, 20)) {
            return 1;
        }
        int has_rope_spot = 0;
        WorldMapTile rtile;
        if (s->z > 0 && get_tile(s->world, s->x, s->y, s->z, &rtile)) {
            for (int i = 0; i < rtile.count; ++i) {
                if ((rtile.items[i].flags & WORLD_MAP_ITEM_ROPE_SPOT) ||
                    rtile.items[i].id == 386) {
                    has_rope_spot = 1;
                    break;
                }
            }
        }
        if (!has_rope_spot || !teleport_player(s, s->x, (int)s->y + 1, (int)s->z - 1)) {
            return spell_fail_puff(s, "Sorry, not possible.");
        }
        s->mana = (uint16_t)(s->mana - 20);
        s->next_spell_ms = now + SPELL_EXHAUSTION_MS;
        send_spatial_speech(s, TALKTYPE_SAY, text);
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_TELEPORT);
        send_stats(s);
        return 1;
    }

    /* Creature Illusion: utevo res ina "creature" or utevo res ina creature */
    if (strncasecmp(text, "utevo res ina", 13) == 0 &&
        (text[13] == ' ' || text[13] == '\t' || text[13] == '"')) {
        char mname[64];
        if (!extract_spell_or_cmd_arg(text, 13, mname, sizeof(mname))) {
            return 0;
        }
        if (spell_check_exhaust_and_mana(s, now, 100)) {
            return 1;
        }
        const MonsterDefinition* mdef = monster_catalog_find_name(mname);
        if (!mdef && (strcasecmp(mname, "rat") == 0)) {
            mdef = monster_catalog_fallback();
        }
        if (!mdef || (mdef->outfit.look_type == 0 && mdef->outfit.look_item == 0)) {
            return spell_fail_puff(s, "Sorry, not possible.");
        }
        s->mana = (uint16_t)(s->mana - 100);
        s->next_spell_ms = now + SPELL_EXHAUSTION_MS;
        s->illusion_until_ms = now + 180000u;
        s->illusion_looktype = mdef->outfit.look_type;
        s->illusion_lookitem = mdef->outfit.look_item;
        memcpy(s->illusion_colors, mdef->outfit.colors, sizeof(s->illusion_colors));
        send_spatial_speech(s, TALKTYPE_SAY, text);
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_MAGIC_ENERGY);
        broadcast_outfit(s);
        send_stats(s);
        return 1;
    }

    /* Summon Creature: utevo res "creature" or utevo res creature */
    if (strncasecmp(text, "utevo res", 9) == 0 &&
        (text[9] == ' ' || text[9] == '\t' || text[9] == '"')) {
        char mname[64];
        if (!extract_spell_or_cmd_arg(text, 9, mname, sizeof(mname))) {
            return 0;
        }
        if ((int32_t)(now - s->next_spell_ms) < 0) {
            return spell_fail_puff(s, "You are exhausted.");
        }
        const MonsterDefinition* mdef = monster_catalog_find_name(mname);
        if (!mdef && (strcasecmp(mname, "rat") == 0)) {
            mdef = monster_catalog_fallback();
        }
        if (!mdef || mdef->summon_cost == 0) {
            return spell_fail_puff(s, "You cannot summon this creature.");
        }
        if (s->mana < mdef->summon_cost) {
            return spell_fail_puff(s, "You do not have enough mana.");
        }
        uint8_t master_summons = 0;
        for (int i = 0; i < MAX_MONSTERS; ++i) {
            if (s->world->monsters[i].active && s->world->monsters[i].master_slot == s->slot) {
                master_summons++;
            }
        }
        if (master_summons >= 2) {
            return spell_fail_puff(s, "You cannot summon more creatures.");
        }
        uint8_t spawned = 0;
        if (!spawn_monsters_ext(s, mdef, 1, &spawned, now, s->slot)) {
            return spell_fail_puff(s, "There is not enough room.");
        }
        s->mana = (uint16_t)(s->mana - mdef->summon_cost);
        s->next_spell_ms = now + SPELL_EXHAUSTION_MS;
        send_spatial_speech(s, TALKTYPE_SAY, text);
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_MAGIC_ENERGY);
        send_stats(s);
        send_icons(s);
        trace("[%s] %s casts %s (%u mana)\n", s->peer_ip, s->name,
               text, (unsigned)mdef->summon_cost);
        return 1;
    }

    const SpellDefinition* spell = spell_find(text);
    if (!spell) {
        return 0;
    }
    if (spell->kind == SPELL_RUNE_CONJURE && s->level < spell->min_level) {
        return spell_fail_puff(s, "You do not have enough level to cast this spell.");
    }
    InventoryItem* hand_blank = 0;
    if (spell->kind == SPELL_RUNE_CONJURE) {
        if (s->inventory.slots[5].type == 3147) {
            hand_blank = &s->inventory.slots[5];
        } else if (s->inventory.slots[6].type == 3147) {
            hand_blank = &s->inventory.slots[6];
        } else if (inventory_count_item(&s->inventory, 3147) == 0) {
            return spell_fail_puff(s, "You need a blank rune to cast this spell.");
        }
    }
    if (spell_check_exhaust_and_mana(s, now, spell->mana_cost)) {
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
        cure_player_paralysis(s);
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
    } else if (spell->kind == SPELL_INVISIBILITY) {
        s->invisible_until_ms = now + spell->duration_ms;
        broadcast_magic_effect(s, s->x, s->y, s->z, spell->effect);
        broadcast_outfit(s);
    } else if (spell->kind == SPELL_MAGIC_SHIELD) {
        s->magic_shield_until_ms = now + spell->duration_ms;
        broadcast_magic_effect(s, s->x, s->y, s->z, spell->effect);
        send_icons(s);
    } else if (spell->kind == SPELL_ANTIDOTE) {
        s->poison_ticks = 0;
        s->poison_damage = 0;
        cure_player_paralysis(s);
        broadcast_magic_effect(s, s->x, s->y, s->z, spell->effect);
        send_icons(s);
    } else if (spell->kind == SPELL_HASTE) {
        if (s->paralyze_until_ms) {
            s->paralyze_until_ms = 0;
        }
        s->haste_until_ms = now + spell->duration_ms;
        uint16_t base_spd = (uint16_t)(PLAYER_SPEED + 2u * (s->level > 1 ? (uint32_t)(s->level - 1) : 0u));
        s->haste_speed_bonus = (uint16_t)(base_spd * spell->power / 100);
        s->speed = calculate_player_speed(s);
        broadcast_speed(s);
        broadcast_magic_effect(s, s->x, s->y, s->z, spell->effect);
        send_icons(s);
    } else if (spell->kind == SPELL_DIRECTION_EFFECT) {
        int dx, dy;
        direction_delta(s->dir, &dx, &dy);
        broadcast_magic_effect(s, s->x + dx, s->y + dy, s->z, spell->effect);
        if (spell->power > 0) {
            apply_combat_damage_at(s, (int)s->x + dx, (int)s->y + dy, s->z,
                                   (uint32_t)spell->power + s->level / 2u, now);
        }
    } else if (spell->kind == SPELL_AOE_ATTACK) {
        uint8_t shape = spell->light_level;
        uint32_t dmg = (uint32_t)spell->power + (uint32_t)s->level;
        if (shape == 1) { /* 3x3 around caster (exori) */
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    broadcast_magic_effect(s, (int)s->x + dx, (int)s->y + dy, s->z, spell->effect);
                    apply_combat_damage_at(s, (int)s->x + dx, (int)s->y + dy, s->z, dmg, now);
                }
            }
        } else if (shape == 2) { /* Wave (exevo flam hur / exevo mort hur) */
            int fdx = 0, fdy = 0;
            direction_delta(s->dir, &fdx, &fdy);
            int pdx = -fdy, pdy = fdx;
            for (int step = 1; step <= 4; ++step) {
                int span = (step >= 3) ? 1 : 0;
                for (int w = -span; w <= span; ++w) {
                    int tx = (int)s->x + fdx * step + pdx * w;
                    int ty = (int)s->y + fdy * step + pdy * w;
                    broadcast_magic_effect(s, tx, ty, s->z, spell->effect);
                    apply_combat_damage_at(s, tx, ty, s->z, dmg, now);
                }
            }
        } else if (shape == 3 || shape == 4) { /* Beam (exevo vis lux / exevo gran vis lux) */
            int fdx = 0, fdy = 0;
            direction_delta(s->dir, &fdx, &fdy);
            int len = (shape == 4) ? 7 : 5;
            for (int step = 1; step <= len; ++step) {
                int tx = (int)s->x + fdx * step;
                int ty = (int)s->y + fdy * step;
                broadcast_magic_effect(s, tx, ty, s->z, spell->effect);
                apply_combat_damage_at(s, tx, ty, s->z, dmg, now);
            }
        } else { /* Radius 4 UE (exevo gran mas vis / flam / pox) */
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    if (abs(dx) + abs(dy) > 4) continue;
                    int tx = (int)s->x + dx;
                    int ty = (int)s->y + dy;
                    broadcast_magic_effect(s, tx, ty, s->z, spell->effect);
                    if (dx != 0 || dy != 0) {
                        apply_combat_damage_at(s, tx, ty, s->z, dmg, now);
                    }
                }
            }
        }
    } else if (spell->kind == SPELL_MASS_HEAL) {
        uint32_t heal = (uint32_t)spell->power + (uint32_t)s->level * 2u;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (abs(dx) + abs(dy) > 3) continue;
                int tx = (int)s->x + dx;
                int ty = (int)s->y + dy;
                broadcast_magic_effect(s, tx, ty, s->z, spell->effect);
                GameSession* p = find_player_at(s->world, tx, ty, s->z);
                if (p) {
                    cure_player_paralysis(p);
                    uint32_t nhp = (uint32_t)p->health + heal;
                    p->health = (uint16_t)(nhp < p->max_health ? nhp : p->max_health);
                    broadcast_health(p);
                    if (p != s) send_stats(p);
                }
            }
        }
    } else if (spell->kind == SPELL_CHALLENGE) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int tx = (int)s->x + dx;
                int ty = (int)s->y + dy;
                broadcast_magic_effect(s, tx, ty, s->z, spell->effect);
                int mslot = -1;
                Monster* m = find_monster_at(s->world, tx, ty, s->z, &mslot);
                if (m) {
                    m->target_slot = s->slot;
                }
            }
        }
    } else if (spell->kind == SPELL_CANCEL_INVIS) {
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                int tx = (int)s->x + dx;
                int ty = (int)s->y + dy;
                broadcast_magic_effect(s, tx, ty, s->z, spell->effect);
                GameSession* p = find_player_at(s->world, tx, ty, s->z);
                if (p && p != s && p->invisible_until_ms) {
                    p->invisible_until_ms = 0;
                    broadcast_outfit(p);
                }
            }
        }
    } else if (spell->kind == SPELL_CONJURE_ITEM) {
        player_give_or_drop_item(s, spell->rune_item_id, spell->charges);
        broadcast_magic_effect(s, s->x, s->y, s->z, spell->effect ? spell->effect : EFFECT_MAGIC_ENERGY);
        send_inventory_and_stats(s, 1);
    } else if (spell->kind == SPELL_RUNE_CONJURE) {
        if (hand_blank) {
            if (hand_blank->subtype > 1) {
                hand_blank->subtype--;
                player_give_or_drop_item(s, spell->rune_item_id, spell->charges);
            } else {
                hand_blank->type = spell->rune_item_id;
                hand_blank->subtype = spell->charges;
                hand_blank->container = INVENTORY_NO_CONTAINER;
                hand_blank->expires_at_ms = 0;
            }
        } else {
            inventory_delete_item(&s->inventory, 3147, 1);
            player_give_or_drop_item(s, spell->rune_item_id, spell->charges);
        }
        broadcast_magic_effect(s, s->x, s->y, s->z, spell->effect ? spell->effect : EFFECT_MAGIC_ENERGY);
        send_inventory_and_stats(s, 1);
    }

    if (!s->active || !s->logged_in) {
        return 1;
    }
    send_spatial_speech(s, TALKTYPE_SAY, spell->words);
    if (!s->active || !s->logged_in) {
        return 1;
    }
    send_stats(s);
    send_icons(s);
    trace("[%s] %s casts %s (%u mana)\n", s->peer_ip, s->name,
           spell->words, (unsigned)spell->mana_cost);
    return 1;
}

static void handle_say(GameSession* s, NetMsgReader* r)
{
    uint8_t type = nmr_u8(r);
    char receiver[64];
    receiver[0] = 0;
    uint16_t channel_id = 0;
    if (type == TALKTYPE_PRIVATE || type == TALKTYPE_PRIVATE_RED || type == TALKTYPE_RVR_ANSWER) {
        nmr_string(r, receiver, sizeof(receiver));
    } else if (type == TALKTYPE_CHANNEL_Y || type == TALKTYPE_CHANNEL_R1 || type == TALKTYPE_CHANNEL_R2) {
        channel_id = nmr_u16(r);
    }
    char text[256];
    int text_len = nmr_string(r, text, sizeof(text));
    if (r->error || text_len <= 0 || text_len > 255 || strchr(text, '\n') || strchr(text, '\r')) {
        return;
    }

    if (type == TALKTYPE_CHANNEL_Y || type == TALKTYPE_CHANNEL_R1 || type == TALKTYPE_CHANNEL_R2) {
        if (!channel_joined(s, channel_id)) {
            return;
        }
        uint32_t statement_id = ++g_statement_id;
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* viewer = &s->world->sessions[i];
            if (viewer->active && viewer->logged_in && channel_joined(viewer, channel_id)) {
                NetMsgWriter w;
                out_begin(&w);
                nmw_u8(&w, SERVER_CREATURE_SPEAK);
                nmw_u32(&w, statement_id);
                nmw_string(&w, s->name);
                nmw_u8(&w, type);
                nmw_u16(&w, channel_id);
                nmw_string(&w, text);
                out_send(viewer, &w);
            }
        }
        trace("[%s] %s channel %u: %s\n", s->peer_ip, s->name, (unsigned)channel_id, text);
        return;
    }

    if (type == TALKTYPE_PRIVATE || type == TALKTYPE_PRIVATE_RED) {
        GameSession* target = find_online_player_by_name(s->world, receiver);
        if (!target) {
            send_text(s, MESSAGE_FAILURE, "A player with this name is not online.");
            return;
        }
        uint32_t statement_id = ++g_statement_id;
        NetMsgWriter w;
        out_begin(&w);
        nmw_u8(&w, SERVER_CREATURE_SPEAK);
        nmw_u32(&w, statement_id);
        nmw_string(&w, s->name);
        nmw_u8(&w, type);
        nmw_string(&w, text);
        out_send(target, &w);
        trace("[%s] %s -> %s (private): %s\n", s->peer_ip, s->name, target->name, text);
        return;
    }

    if (type != TALKTYPE_SAY && type != TALKTYPE_WHISPER && type != TALKTYPE_YELL) {
        printf("[%s] unsupported talk type 0x%02X ignored\n", s->peer_ip, (unsigned)type);
        return;
    }

    if (type == TALKTYPE_SAY) {
        if (handle_house_command(s, text) ||
            handle_bank_command(s, text) ||
            handle_effect_command(s, text) || handle_debug_command(s, text) ||
            handle_slash_command(s, text) ||
            handle_spell(s, text, net_now_ms())) {
            return;
        }
    }

    if (type == TALKTYPE_YELL) {
        uppercase_ascii(text);
    }

    char spoken[320];
    strncpy(spoken, text, sizeof(spoken) - 1);
    spoken[sizeof(spoken) - 1] = 0;
    if (player_is_drunk(s)) {
        size_t slen = strlen(spoken);
        if (slen + 8 < sizeof(spoken)) {
            strcat(spoken, " ...hic!");
        }
    }

    printf("[%s] %s %s: %s\n", s->peer_ip, s->name, talk_type_name(type), spoken);
    send_spatial_speech(s, type, spoken);
    if (type == TALKTYPE_SAY && s->active && s->logged_in) {
        handle_npc_speech(s, spoken, net_now_ms());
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

static int is_depot_locker(uint16_t id)
{
    return (id >= 3497 && id <= 3500);
}

static int is_depot_chest(uint16_t id)
{
    return id == 3502;
}

static int player_near_locker(const GameSession* s)
{
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            int tx = s->x + dx;
            int ty = s->y + dy;
            WorldMapTile tile;
            if (get_tile(s->world, tx, ty, s->z, &tile)) {
                for (int i = 0; i < tile.count; ++i) {
                    if (is_depot_locker(tile.items[i].id)) {
                        return 1;
                    }
                }
            }
            for (int i = 0; i < s->world->floor_count; ++i) {
                const FloorItem* f = &s->world->floor_items[i];
                if (f->x == tx && f->y == ty && f->z == s->z && is_depot_locker(f->item.type)) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

static void open_player_depot(GameSession* s, uint16_t sprite_id, uint8_t window_id)
{
    (void)sprite_id;
    if (window_id >= INVENTORY_WINDOW_COUNT) {
        return;
    }
    if (s->player_index >= ACCOUNT_COUNT) {
        return;
    }
    CharacterRuntimeState* ch = &s->world->characters[s->player_index];
    if (ch->depot_container_id == 0 ||
        ch->depot_container_id >= INVENTORY_CONTAINER_COUNT ||
        !s->world->inventory_store.containers[ch->depot_container_id].used) {
        InventoryItem depot_chest;
        inventory_make_container(&s->world->inventory_store, 3502, 0, 0, &depot_chest);
        ch->depot_container_id = depot_chest.container;
    }
    if (ch->locker_container_id == 0 ||
        ch->locker_container_id >= INVENTORY_CONTAINER_COUNT ||
        !s->world->inventory_store.containers[ch->locker_container_id].used) {
        InventoryItem depot_chest;
        depot_chest.type = 3502;
        depot_chest.subtype = 0;
        depot_chest.container = ch->depot_container_id;
        depot_chest.expires_at_ms = 0;
        depot_chest.action_id = 0;
        InventoryItem locker;
        inventory_make_container(&s->world->inventory_store, 3497, &depot_chest, 1, &locker);
        ch->locker_container_id = locker.container;
    }
    s->locker_container_id = ch->locker_container_id;
    s->depot_container_id = ch->depot_container_id;

    s->inventory.open[window_id] = s->locker_container_id;
    s->inventory.open_anchor[window_id] = s->locker_container_id;

    NetMsgWriter w;
    out_begin(&w);
    inventory_refresh(&s->inventory, &w, window_id);
    out_send(s, &w);
}

static uint8_t accessible_floor_container_roots(const GameSession* s,
                                                uint16_t* roots,
                                                uint16_t capacity)
{
    uint16_t count = 0;
    for (int i = 0; i < s->world->floor_count && count < capacity; ++i) {
        const FloorItem* floor = &s->world->floor_items[i];
        if (inventory_item_is_container(&floor->item) &&
            floor_position_in_reach(s, floor->x, floor->y, floor->z)) {
            roots[count++] = floor->item.container;
        }
    }
    if (s->locker_container_id < INVENTORY_CONTAINER_COUNT && player_near_locker(s) && count < capacity) {
        roots[count++] = s->locker_container_id;
    }
    return (uint8_t)(count > 64 ? 64 : count);
}

static int append_container_window_sync(GameSession* s, NetMsgWriter* w,
                                        int refresh)
{
    uint16_t roots[64];
    uint8_t count = accessible_floor_container_roots(s, roots, 64);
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
    int npc_start = 0, npc_end = 0;
    get_npc_x_range(world, z, x, x, &npc_start, &npc_end);
    for (int i = npc_start; i < npc_end; ++i) {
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
    if ((unsigned)z < 16) {
        world->floor_z_mask |= (uint16_t)(1u << z);
        world->floor_hash_mask |= spatial_tile_bit(x, y);
    }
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
    recalc_floor_masks(world);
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
        if (house_is_tile_inside(x, y, z)) {
            ++index;
            continue;
        }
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

static int tile_has_mailbox(GameWorld* world, uint16_t x, uint16_t y, uint8_t z)
{
    WorldMapTile tile;
    if (get_tile(world, x, y, z, &tile)) {
        for (int i = 0; i < tile.count; ++i) {
            uint16_t id = tile.items[i].id;
            if (id == ITEM_MAILBOX_BLUE || id == ITEM_MAILBOX_WALL || id == 2594 || id == 3980 || id == 3501 || id == 3508) {
                return 1;
            }
        }
    }
    for (uint16_t i = 0; i < world->floor_count; ++i) {
        FloorItem* fi = &world->floor_items[i];
        if (fi->x == x && fi->y == y && fi->z == z) {
            uint16_t id = fi->item.type;
            if (id == ITEM_MAILBOX_BLUE || id == ITEM_MAILBOX_WALL || id == 2594 || id == 3980 || id == 3501 || id == 3508) {
                return 1;
            }
        }
    }
    return 0;
}

static const char* get_mail_recipient(GameWorld* world, const InventoryItem* item)
{
    if (!item) return NULL;
    if (item->action_id > 0) {
        const char* t = item_text_get(item->action_id);
        if (t && t[0]) return t;
    }
    if (inventory_item_is_container(item) &&
        item->container < INVENTORY_CONTAINER_COUNT &&
        world->inventory_store.containers[item->container].used) {
        const InventoryContainer* c = &world->inventory_store.containers[item->container];
        for (uint8_t i = 0; i < c->size; ++i) {
            const InventoryItem* sub = &c->items[i];
            if (sub->type == ITEM_LABEL && sub->action_id > 0) {
                const char* t = item_text_get(sub->action_id);
                if (t && t[0]) return t;
            }
        }
    }
    return NULL;
}

static int extract_recipient_name(const char* raw_text, char* out_name, size_t out_capacity)
{
    if (!raw_text || !out_name || out_capacity == 0) return 0;
    while (*raw_text && (*raw_text == ' ' || *raw_text == '\t' || *raw_text == '\r' || *raw_text == '\n')) {
        raw_text++;
    }
    if (!*raw_text) return 0;
    size_t len = 0;
    while (*raw_text && *raw_text != '\r' && *raw_text != '\n' && len + 1 < out_capacity) {
        out_name[len++] = *raw_text++;
    }
    while (len > 0 && (out_name[len - 1] == ' ' || out_name[len - 1] == '\t')) {
        --len;
    }
    out_name[len] = 0;
    return len > 0;
}

static int deliver_mail_item(GameWorld* world, const char* recipient_name, const InventoryItem* item)
{
    if (!world || !recipient_name || !item) return 0;

    for (int i = 0; i < world->session_count; ++i) {
        GameSession* sess = &world->sessions[i];
        if (sess->active && sess->logged_in && strcasecmp(sess->name, recipient_name) == 0) {
            uint16_t depot_id = sess->depot_container_id;
            if (depot_id < INVENTORY_CONTAINER_COUNT && world->inventory_store.containers[depot_id].used) {
                InventoryContainer* dc = &world->inventory_store.containers[depot_id];
                if (dc->size < INVENTORY_CONTAINER_MAX) {
                    dc->items[dc->size++] = *item;
                    sync_container_windows(sess, 1);
                    return 1;
                }
            }
            return 0;
        }
    }

    const AccountRecord* acc = account_by_name(recipient_name);
    if (acc) {
        return player_store_deliver_depot_item(world, acc->number, item);
    }

    return 0;
}

static int try_mail_item(GameSession* s, const InventoryItem* item, uint16_t to_x, uint16_t to_y, uint8_t to_z)
{
    if (!s || !item) return 0;
    if (item->type == ITEM_PARCEL_UNSTAMPED || item->type == ITEM_LETTER_UNSTAMPED) {
        send_text(s, MESSAGE_FAILURE, "This needs a stamp before it can be sent.");
        return 0;
    }
    if (item->type != ITEM_PARCEL_STAMPED && item->type != ITEM_LETTER_STAMPED) {
        send_text(s, MESSAGE_FAILURE, "You can only mail letters and parcels.");
        return 0;
    }

    const char* raw_text = get_mail_recipient(s->world, item);
    char recipient_name[64];
    if (!extract_recipient_name(raw_text, recipient_name, sizeof(recipient_name))) {
        send_text(s, MESSAGE_FAILURE, "The label or letter does not contain a recipient name.");
        return 0;
    }

    if (!deliver_mail_item(s->world, recipient_name, item)) {
        const AccountRecord* acc = account_by_name(recipient_name);
        if (!acc) {
            send_text(s, MESSAGE_FAILURE, "A player with this name does not exist.");
        } else {
            send_text(s, MESSAGE_FAILURE, "The depot of the recipient is full.");
        }
        return 0;
    }

    broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_YELLOW_RINGS);
    send_text(s, MESSAGE_EVENT_DEFAULT, "Your letter or parcel has been sent.");
    return 1;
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
                refresh_player_equipment_modifiers(s);
                NetMsgWriter sync_w;
                out_begin(&sync_w);
                inventory_write_state(&s->inventory, &sync_w);
                add_stats(&sync_w, s);
                out_send(s, &sync_w);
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
        if (tile_has_mailbox(s->world, to_x, to_y, to_z)) {
            if (try_mail_item(s, &moving, to_x, to_y, to_z)) {
                NetMsgWriter w;
                out_begin(&w);
                InventoryItem taken;
                inventory_take(&s->inventory, &w, from_x, from_y, from_z,
                               sprite_id, count, &taken);
                add_stats(&w, s);
                append_container_window_sync(s, &w, 0);
                out_send(s, &w);
                refresh_player_light(s);
                broadcast_world_container_windows(s->world, s);
                return;
            }
            reject_floor_move(s, to_x, to_y, to_z);
            return;
        }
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
        int disarmed_trap = 0;
        if (taken.type == 3482) {
            taken.type = 3481;
            disarmed_trap = 1;
        }
        const RingDefinition* act_taken = ring_definition_by_active(taken.type);
        if (act_taken) {
            taken.type = act_taken->inactive_id;
            int32_t rem = (int32_t)(taken.expires_at_ms - net_now_ms());
            taken.expires_at_ms = rem > 0 ? (uint32_t)rem : 0;
        }
        floor_add(s->world, to_x, to_y, to_z, taken);
        add_stats(&w, s);
        add_tile_refresh(&w, s, to_x, to_y, to_z);
        append_container_window_sync(s, &w, 0);
        trace("[%s] %s drops item %u at %u,%u,%u\n", s->peer_ip, s->name,
               (unsigned)sprite_id, (unsigned)to_x, (unsigned)to_y,
               (unsigned)to_z);
        out_send(s, &w);
        if (disarmed_trap) {
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
        }
        refresh_player_light(s);
        refresh_player_equipment_modifiers(s);
        /* The shared-world mutation is committed even if the actor's socket
         * dies while receiving its inventory update. */
        broadcast_tile_refresh(s->world, to_x, to_y, to_z, s);
        broadcast_world_container_windows(s->world, s);
        execute_moveuse_coord_rules(s, to_x, to_y, to_z, 0, MOVEUSE_TRIGGER_COLLISION, net_now_ms());
        return;
    }

    uint32_t now = net_now_ms();

    if (!from_inventory && to_inventory &&
        floor_position_in_reach(s, from_x, from_y, from_z)) {
        GroundItemSource src;
        if (resolve_ground_source(s, from_x, from_y, from_z,
                                  from_stackpos, sprite_id, &src)) {
            InventoryItem moving = src.item;
            if (moving.type == 3482) {
                moving.type = 3481;
                broadcast_magic_effect(s, from_x, from_y, from_z, EFFECT_PUFF);
            }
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
                trace("[%s] %s picks up item %u from %u,%u,%u\n",
                       s->peer_ip, s->name, (unsigned)sprite_id,
                       (unsigned)from_x, (unsigned)from_y, (unsigned)from_z);
                out_send(s, &w);
                refresh_player_light(s);
                refresh_player_equipment_modifiers(s);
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
            if (moving.type == 3482) {
                moving.type = 3481;
                broadcast_magic_effect(s, from_x, from_y, from_z, EFFECT_PUFF);
            }
            if (tile_has_mailbox(s->world, to_x, to_y, to_z)) {
                if (try_mail_item(s, &moving, to_x, to_y, to_z)) {
                    remove_ground_source(s, &src, from_x, from_y, from_z, moving.subtype, now);
                    NetMsgWriter w;
                    out_begin(&w);
                    add_tile_refresh(&w, s, from_x, from_y, from_z);
                    append_container_window_sync(s, &w, 0);
                    out_send(s, &w);
                    broadcast_tile_refresh(s->world, from_x, from_y, from_z, s);
                    broadcast_world_container_windows(s->world, s);
                    return;
                }
                reject_floor_move(s, from_x, from_y, from_z);
                return;
            }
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
            execute_moveuse_coord_rules(s, to_x, to_y, to_z, 0, MOVEUSE_TRIGGER_COLLISION, now);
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
    if (tile.items[index].id != sprite_id &&
        world_map_item_disguise_target(tile.items[index].id) != sprite_id) {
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

static void recalc_item_change_limit(GameWorld* world)
{
    uint16_t limit = 0;
    uint16_t z_mask = 0;
    uint64_t h_mask = 0;
    for (int i = 0; i < WORLD_ITEM_CHANGE_CAPACITY; ++i) {
        const WorldItemChange* c = &world->item_changes[i];
        if (c->active) {
            limit = (uint16_t)(i + 1);
            if (c->z < 16) {
                z_mask |= (uint16_t)(1u << c->z);
                h_mask |= spatial_tile_bit(c->x, c->y);
            }
        }
    }
    world->item_change_limit = limit;
    world->item_change_z_mask = z_mask;
    world->item_change_hash_mask = h_mask;
}

static WorldItemChange* find_world_item_change(GameWorld* world,
                                                int x, int y, int z,
                                                uint8_t item_index)
{
    for (int i = 0; i < (int)world->item_change_limit; ++i) {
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
        recalc_item_change_limit(world);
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
                if ((uint16_t)(i + 1) > world->item_change_limit) {
                    world->item_change_limit = (uint16_t)(i + 1);
                }
                if ((unsigned)z < 16) {
                    world->item_change_z_mask |= (uint16_t)(1u << z);
                    world->item_change_hash_mask |= spatial_tile_bit(x, y);
                }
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
    GameWorld* world, const StaticMapTransform* transforms, int count,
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
    recalc_item_change_limit(world);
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
    recalc_floor_masks(world);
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
        s->world, transforms, ROOKGAARD_RAT_BRIDGE_TRANSFORMS, reserved, now);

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

static int tile_has_creature_at(const GameWorld* world, int x, int y, int z)
{
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* player = &world->sessions[i];
        if (player->active && player->logged_in && !player->dead &&
            player->x == x && player->y == y && player->z == z) {
            return 1;
        }
    }
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        const Monster* m = &world->monsters[i];
        if (m->active && m->x == x && m->y == y && m->z == z) {
            return 1;
        }
    }
    int npc_start = 0, npc_end = 0;
    get_npc_x_range(world, z, x, x, &npc_start, &npc_end);
    for (int i = npc_start; i < npc_end; ++i) {
        const Npc* npc = &world->npcs[i];
        if (npc->active && npc->x == x && npc->y == y && npc->z == z) {
            return 1;
        }
    }
    return 0;
}

struct QuestChestDef {
    uint16_t x;
    uint16_t y;
    uint8_t z;
    uint8_t quest_id;
    const char* reward_name;
    uint16_t item_id;
    uint8_t count;
    uint16_t extra_item_id;
    uint8_t extra_count;
    uint16_t third_item_id;
    uint8_t third_count;
    uint16_t action_id;
};

static const QuestChestDef g_rook_quest_chests[] = {
    {31973, 32209, 12, 25, "a carlin sword, 50 gold coins and 5 meat", 3551, 1, 3031, 50, 1781, 5, 0},
    {31977, 32209, 12, 26, "a fishing rod, 4 salmon and a vial of life fluid", 3483, 1, 3578, 4, 2874, 1, 0},
    {31983, 32193,  5, 17, "a torch", 3587, 1, 0, 0, 0, 0, 0},
    {31984, 32246, 10, 31, "a pick", 3456, 1, 0, 0, 0, 0, 0},
    {32005, 32139,  3, 27, "a silver key", 2969, 1, 0, 0, 0, 0, 4600},
    {32039, 32121, 13, 58, "2 small diamonds", 3579, 2, 0, 0, 0, 0, 0},
    {32084, 32181,  8, 224, "a soldier helmet", 3379, 1, 0, 0, 0, 0, 0},
    {32092, 32162,  8, 223, "a present", 2920, 1, 0, 0, 0, 0, 0},
    {32099, 32198,  9, 59, "a rapier", 3272, 1, 0, 0, 0, 0, 0},
    {32102, 32235,  8, 35, "a combat knife", 3292, 1, 0, 0, 0, 0, 0},
    {32124, 32064, 12, 34, "a carlin sword", 3283, 1, 0, 0, 0, 0, 0},
    {32127, 32065, 12, 33, "10 arrows and 4 poison arrows", 3447, 10, 3448, 4, 0, 0, 0},
    {32130, 32066, 12, 32, "a fishing rod", 3483, 1, 0, 0, 0, 0, 0},
    {32141, 32097, 11, 21, "a chain armor", 3358, 1, 0, 0, 0, 0, 0},
    {32144, 32096, 11, 22, "a brass helmet", 3354, 1, 0, 0, 0, 0, 0},
    {32146, 32097, 11, 23, "12 arrows and 40 gold coins", 3447, 12, 3031, 40, 0, 0, 0},
    {32149, 32105, 11, 20, "a present box", 2854, 1, 0, 0, 0, 0, 0},
    {32150, 32111, 12, 19, "a copper key", 2970, 1, 0, 0, 0, 0, 4601},
    {32171, 32197,  7, 18, "a scroll", 2821, 1, 0, 0, 0, 0, 0},
    {32172, 32169,  7, 17, "a torch", 3587, 1, 0, 0, 0, 0, 0},
    {32174, 32149, 11, 30, "a katana", 3300, 1, 0, 0, 0, 0, 0},
    {32175, 32145, 11, 29, "a viking helmet", 3367, 1, 0, 0, 0, 0, 0},
    {32176, 32132,  9, 28, "a copper key", 2969, 1, 0, 0, 0, 0, 4603},
    {32179, 32224,  9, 24, "a legion helmet and a copper shield", 3374, 1, 3430, 1, 0, 0, 0},
    /* Desert Dungeon 10k Quest (reward room chests) */
    {32671, 32069,  8, 50, "100 platinum coins and a magic light wand", 3035, 100, 3046, 1, 0, 0, 0},
    /* The Annihilator (4 reward chests sharing quest bit 51 - both authentic 31656 and 31659) */
    {33227, 31656, 13, 51, "a demon armor", 3388, 1, 0, 0, 0, 0, 0},
    {33229, 31656, 13, 51, "a magic sword", 3288, 1, 0, 0, 0, 0, 0},
    {33231, 31656, 13, 51, "a stonecutter axe", 3319, 1, 0, 0, 0, 0, 0},
    {33233, 31656, 13, 51, "a present box and an annihilation bear", 2854, 1, 3213, 1, 0, 0, 0},
    {33226, 31659, 13, 51, "a demon armor", 3388, 1, 0, 0, 0, 0, 0},
    {33227, 31659, 13, 51, "a magic sword", 3288, 1, 0, 0, 0, 0, 0},
    {33228, 31659, 13, 51, "a stonecutter axe", 3319, 1, 0, 0, 0, 0, 0},
    {33229, 31659, 13, 51, "a present box and an annihilation bear", 2854, 1, 3213, 1, 0, 0, 0}
};

struct KeyDoorMapping {
    uint16_t x, y;
    uint8_t z;
    uint16_t key_number;
};

static const KeyDoorMapping g_key_door_mappings[] = {
    {32145, 32100, 11, 4601}, /* Rookgaard Bear room door */
    {32144, 32100, 11, 4601},
    {32177, 32148, 11, 4603}, /* Rookgaard Katana room door */
    {32120, 32080, 11, 4603}, /* Rookgaard Minotaur Hell door */
    {32005, 32139,  3, 4600}  /* Rookgaard Windmill / Silver key door */
};

struct LevelDoorDef {
    uint16_t x, y;
    uint8_t z;
    uint16_t req_level;
};

static const LevelDoorDef g_level_door_defs[] = {
    {32673, 32100,  8, 20}, /* Level 20 Gate of Expertise */
    {32104, 32190,  6, 8},  /* Oracle Gate */
    {32104, 32207,  6, 8},
    {32098, 32185,  6, 8},
    {32091, 32175,  6, 2},  /* Academy training room 1 */
    {32092, 32175,  6, 2}   /* Academy training room 2 */
};

static int is_level_door(uint16_t id)
{
    return (id >= 1646 && id <= 1649) || (id >= 1664 && id <= 1667) ||
           (id >= 1678 && id <= 1681) || id == 1687 || id == 1688 ||
           (id == 1696 || id == 1697);
}

static int use_quest_chest(GameSession* s, int x, int y, int z)
{
    for (unsigned i = 0; i < sizeof(g_rook_quest_chests) / sizeof(g_rook_quest_chests[0]); ++i) {
        const QuestChestDef* qc = &g_rook_quest_chests[i];
        if (qc->x == x && qc->y == y && qc->z == z) {
            uint8_t byte_idx = qc->quest_id / 8;
            uint8_t bit_mask = (uint8_t)(1u << (qc->quest_id % 8));
            if (s->quests_completed[byte_idx] & bit_mask) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "It is empty.");
                return 1;
            }
            s->quests_completed[byte_idx] |= bit_mask;
            if (s->player_index < ACCOUNT_COUNT && s->world->characters[s->player_index].initialized) {
                s->world->characters[s->player_index].quests_completed[byte_idx] |= bit_mask;
            }
            if (qc->item_id) {
                player_give_or_drop_item_with_action(s, qc->item_id, qc->count ? qc->count : 1, qc->action_id);
            }
            if (qc->extra_item_id) {
                player_give_or_drop_item(s, qc->extra_item_id, qc->extra_count ? qc->extra_count : 1);
            }
            if (qc->third_item_id) {
                player_give_or_drop_item(s, qc->third_item_id, qc->third_count ? qc->third_count : 1);
            }
            NetMsgWriter inv_w;
            out_begin(&inv_w);
            append_container_window_sync(s, &inv_w, 1);
            inventory_write_state(&s->inventory, &inv_w);
            add_stats(&inv_w, s);
            out_send(s, &inv_w);

            char msg[128];
            snprintf(msg, sizeof(msg), "You have found %s.", qc->reward_name);
            send_text(s, MESSAGE_EVENT_DEFAULT, msg);
            return 1;
        }
    }

    uint16_t sec_quest_id = 0;
    uint16_t sec_items[8];
    uint8_t sec_counts[8];
    uint16_t sec_actions[8];
    int sec_n = 0;
    if (world_map_get_quest_chest(x, y, z, &sec_quest_id, sec_items, sec_counts, sec_actions, &sec_n) &&
        sec_n > 0 && sec_quest_id > 0) {
        uint16_t qid9 = (uint16_t)(sec_quest_id & 0x1FFu);
        uint8_t byte_idx = (uint8_t)(qid9 / 8);
        uint8_t bit_mask = (uint8_t)(1u << (qid9 % 8));
        if (s->quests_completed[byte_idx] & bit_mask) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "It is empty.");
            return 1;
        }
        s->quests_completed[byte_idx] |= bit_mask;
        if (s->player_index < ACCOUNT_COUNT && s->world->characters[s->player_index].initialized) {
            s->world->characters[s->player_index].quests_completed[byte_idx] |= bit_mask;
        }
        for (int ri = 0; ri < sec_n; ++ri) {
            player_give_or_drop_item_with_action(s, sec_items[ri], sec_counts[ri] ? sec_counts[ri] : 1, sec_actions[ri]);
        }
        NetMsgWriter inv_w;
        out_begin(&inv_w);
        append_container_window_sync(s, &inv_w, 1);
        inventory_write_state(&s->inventory, &inv_w);
        add_stats(&inv_w, s);
        out_send(s, &inv_w);

        char reward_name[64] = "a reward";
        world_map_item_name(sec_items[0], reward_name, sizeof(reward_name));
        char msg[128];
        if (sec_counts[0] > 1) {
            snprintf(msg, sizeof(msg), "You have found %u %ss.", (unsigned)sec_counts[0], reward_name);
        } else {
            snprintf(msg, sizeof(msg), "You have found a %s.", reward_name);
        }
        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
        return 1;
    }
    return 0;
}

static int is_house_bed(uint16_t id)
{
    return (id >= 2489 && id <= 2508);
}

static int use_house_bed(GameSession* s, int x, int y, int z, uint32_t now)
{
    House* h = house_find_by_tile((uint16_t)x, (uint16_t)y, (uint8_t)z);
    if (!h) {
        h = house_find_by_tile(s->x, s->y, s->z);
    }
    if (!h || !house_is_guest(h, s->name)) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You are not invited to sleep in this house.");
        return 1;
    }
    s->health = s->max_health;
    s->mana = s->max_mana;
    s->food_seconds = 1200;
    s->next_food_tick_ms = now + 1000;
    broadcast_health(s);
    send_stats(s);
    broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_MAGIC_ENERGY);
    send_text(s, MESSAGE_EVENT_DEFAULT, "Zzzz... You feel well rested and your health and mana are restored.");
    save_character_state(s);
    return 1;
}

static int is_musical_instrument(uint16_t id)
{
    return (id >= 2948 && id <= 2964);
}

static void play_musical_instrument(GameSession* s, int x, int y, int z, uint16_t id)
{
    uint8_t eff = 18; /* EFFECT_SOUND_GREEN (18+1=19) */
    if (id >= 2952 && id <= 2957) eff = 21; /* EFFECT_SOUND_YELLOW */
    else if (id >= 2958) eff = 22;          /* EFFECT_SOUND_PURPLE */
    broadcast_magic_effect(s, x, y, z, eff);
}

static int moveuse_eval_op(int32_t lhs, uint8_t op, int32_t rhs)
{
    switch (op) {
        case 0: return lhs == rhs;
        case 1: return lhs > rhs;
        case 2: return lhs < rhs;
        case 3: return lhs >= rhs;
        case 4: return lhs <= rhs;
        case 5: return lhs != rhs;
        default: return 0;
    }
}

static int moveuse_count_item_at(const GameWorld* world, int x, int y, int z, uint16_t item_id)
{
    int count = 0;
    WorldMapTile tile;
    if (get_tile(world, x, y, z, &tile)) {
        for (int i = 0; i < tile.count; ++i) {
            if (tile.items[i].id == item_id) {
                count += (tile.items[i].subtype > 0 && (tile.items[i].flags & WORLD_MAP_ITEM_SUBTYPE))
                         ? tile.items[i].subtype : 1;
            }
        }
    }
    if (world && world->floor_count > 0 && z >= 0 && z < 16 &&
        (world->floor_z_mask & (1u << z)) &&
        (world->floor_hash_mask & spatial_tile_bit(x, y))) {
        for (int fi = 0; fi < world->floor_count; ++fi) {
            const FloorItem* fl = &world->floor_items[fi];
            if (fl->x == x && fl->y == y && fl->z == z && fl->item.type == item_id) {
                count += (fl->item.subtype > 0) ? fl->item.subtype : 1;
            }
        }
    }
    return count;
}

static void force_move_player_to(GameSession* p, int nx, int ny, int nz)
{
    if (!p || !p->world) return;
    if (teleport_player(p, nx, ny, nz)) {
        return;
    }
    if (nx < 0 || nx > 65535 || ny < 0 || ny > 65535 || nz < 0 || nz > 15) {
        return;
    }
    int ox = p->x, oy = p->y, oz = p->z;
    int old_stack = player_stack_position(p, ox, oy, oz);
    if (p->trade_partner_slot != 0xFF) {
        cancel_trade(p);
    }
    p->x = (uint16_t)nx;
    p->y = (uint16_t)ny;
    p->z = (uint8_t)nz;
    p->walk_count = 0;
    p->next_step_ms = net_now_ms();
    NetMsgWriter self;
    out_begin(&self);
    if (old_stack >= 0) {
        nmw_u8(&self, SERVER_TILE_THING_REMOVE);
        add_position(&self, ox, oy, oz);
        nmw_u8(&self, (uint8_t)old_stack);
    }
    nmw_u8(&self, SERVER_MAP);
    add_position(&self, nx, ny, nz);
    add_map(&self, p, nx - 8, ny - 6, nz, VIEWPORT_WIDTH, VIEWPORT_HEIGHT);
    out_send(p, &self);
    broadcast_tile_refresh(p->world, ox, oy, oz, p);
    broadcast_tile_refresh(p->world, nx, ny, nz, p);
    sync_container_windows(p, 0);
}

static void move_top_on_map_action(GameWorld* world, int sx, int sy, int sz,
                                   uint16_t under_id, int dx, int dy, int dz)
{
    (void)under_id;
    if (!world) return;
    int changed = 0;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* p = &world->sessions[i];
        if (p->active && p->logged_in && !p->dead &&
            p->x == sx && p->y == sy && p->z == sz) {
            force_move_player_to(p, dx, dy, dz);
        }
    }
    for (int m = 0; m < MAX_MONSTERS; ++m) {
        Monster* mon = &world->monsters[m];
        if (mon->active && mon->x == sx && mon->y == sy && mon->z == sz) {
            teleport_monster(world, m, dx, dy, dz);
        }
    }
    for (int fi = 0; fi < world->floor_count; ++fi) {
        FloorItem* fl = &world->floor_items[fi];
        if (fl->x == sx && fl->y == sy && fl->z == sz) {
            fl->x = (uint16_t)dx;
            fl->y = (uint16_t)dy;
            fl->z = (uint8_t)dz;
            changed = 1;
        }
    }
    if (changed) {
        recalc_floor_masks(world);
        broadcast_tile_refresh(world, sx, sy, sz, 0);
        broadcast_tile_refresh(world, dx, dy, dz, 0);
    }
}

static int moveuse_parse_cmp(const char* p, int32_t lhs, const char** out_end)
{
    while (*p == ' ' || *p == '\t') ++p;
    uint8_t op = 0;
    if (p[0] == '>' && p[1] == '=') { op = 3; p += 2; }
    else if (p[0] == '<' && p[1] == '=') { op = 4; p += 2; }
    else if (p[0] == '!' && p[1] == '=') { op = 5; p += 2; }
    else if (p[0] == '<' && p[1] == '>') { op = 5; p += 2; }
    else if (p[0] == '>') { op = 1; ++p; }
    else if (p[0] == '<') { op = 2; ++p; }
    else if (p[0] == '=') { op = 0; ++p; if (*p == '=') ++p; }
    else {
        if (out_end) *out_end = p;
        return 1;
    }
    /* In argument lists the value is its own argument: "(Obj2,>=,2)". */
    while (*p == ' ' || *p == '\t' || *p == ',') ++p;
    char* after = 0;
    int32_t rhs = (int32_t)strtol(p, &after, 10);
    if (out_end) *out_end = (after != p) ? after : p;
    return moveuse_eval_op(lhs, op, rhs);
}

/* moveuse.dat keeps comparisons inside the argument list, e.g.
 * HasQuestValue (Obj2,8,<>,0), HasLevel (Obj2,>=,2) or
 * CountObjectsOnMap ([x,y,z],= ,2). Returns the character after the n-th
 * top-level comma, or 0 when the list has fewer commas. */
static const char* moveuse_arg_after_comma(const char* args, const char* end, int n)
{
    int depth = 0;
    for (const char* q = args; q < end; ++q) {
        if (*q == '[' || *q == '(') ++depth;
        else if (*q == ']' || *q == ')') --depth;
        else if (*q == ',' && depth == 0 && --n == 0) return q + 1;
    }
    return 0;
}

static int execute_moveuse_coord_rules(GameSession* s, int x, int y, int z,
                                       uint16_t item_id, uint8_t trigger, uint32_t now)
{
    if (!s || !s->world || !world_map_enabled()) {
        return 0;
    }
    static char rule_lines[16][512];
    int rule_count = world_map_get_coord_rules(trigger, x, y, z, item_id, rule_lines, 16);
    if (rule_count <= 0) {
        return 0;
    }

    for (int r = 0; r < rule_count; ++r) {
        const char* line = rule_lines[r];
        const char* arrow = strstr(line, "->");
        if (!arrow) continue;

        int match = 1;
        uint16_t matched_item_id = item_id;
        const char* p = line;
        while (p < arrow && match) {
            while (p < arrow && (*p == ' ' || *p == '\t' || *p == ',')) ++p;
            if (p >= arrow) break;
            int neg = 0;
            if (*p == '!') {
                neg = 1;
                ++p;
                while (p < arrow && (*p == ' ' || *p == '\t')) ++p;
            }
            const char* name_start = p;
            while (p < arrow && ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) {
                ++p;
            }
            size_t name_len = (size_t)(p - name_start);
            while (p < arrow && (*p == ' ' || *p == '\t')) ++p;
            const char* args_start = 0;
            const char* args_end = p;
            if (p < arrow && *p == '(') {
                args_start = p + 1;
                int depth = 1;
                ++p;
                while (p < arrow && depth > 0) {
                    if (*p == '(') ++depth;
                    else if (*p == ')') --depth;
                    ++p;
                }
                args_end = p - 1;
            }

            if (name_len == 6 && strncmp(name_start, "IsType", 6) == 0 && args_start) {
                const char* comma = strchr(args_start, ',');
                if (comma && comma < args_end) {
                    uint16_t tid = (uint16_t)strtoul(comma + 1, 0, 10);
                    int ok = 0;
                    if (strncmp(args_start, "Obj2", 4) == 0) {
                        ok = (moveuse_count_item_at(s->world, x, y, z, tid) > 0);
                        if (ok && !neg) matched_item_id = tid;
                    } else if (item_id != 0) {
                        ok = (item_id == tid);
                    } else {
                        ok = (moveuse_count_item_at(s->world, x, y, z, tid) > 0);
                        if (ok && !neg) matched_item_id = tid;
                    }
                    if (neg ? ok : !ok) match = 0;
                }
            } else if (name_len == 13 && strncmp(name_start, "IsObjectThere", 13) == 0 && args_start) {
                unsigned cx = 0, cy = 0, cz = 0, tid = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u],%u", &cx, &cy, &cz, &tid) == 4) {
                    int ok = (moveuse_count_item_at(s->world, (int)cx, (int)cy, (int)cz, (uint16_t)tid) > 0);
                    if (neg ? ok : !ok) match = 0;
                }
            } else if (name_len == 13 && strncmp(name_start, "IsPlayerThere", 13) == 0 && args_start) {
                unsigned cx = 0, cy = 0, cz = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u]", &cx, &cy, &cz) == 3) {
                    int found_p = 0;
                    for (int pi = 0; pi < s->world->session_count; ++pi) {
                        const GameSession* pl = &s->world->sessions[pi];
                        if (pl->active && pl->logged_in && !pl->dead &&
                            pl->x == cx && pl->y == cy && pl->z == cz) {
                            found_p = 1;
                            break;
                        }
                    }
                    if (neg ? found_p : !found_p) match = 0;
                }
            } else if (name_len == 17 && strncmp(name_start, "CountObjectsOnMap", 17) == 0 && args_start) {
                /* ([x,y,z],op,n): the number of objects on that field. */
                unsigned cx = 0, cy = 0, cz = 0;
                const char* br = strchr(args_start, '[');
                const char* cmp = moveuse_arg_after_comma(args_start, args_end, 1);
                if (br && br < args_end && cmp &&
                    sscanf(br, "[%u,%u,%u]", &cx, &cy, &cz) == 3) {
                    WorldMapTile field;
                    int cnt = get_tile(s->world, (int)cx, (int)cy, (int)cz, &field)
                        ? field.count : 0;
                    int ok = moveuse_parse_cmp(cmp, cnt, 0);
                    if (neg ? ok : !ok) match = 0;
                }
            } else if (name_len == 13 && strncmp(name_start, "HasQuestValue", 13) == 0 && args_start) {
                /* (Obj,quest,op,value) */
                const char* id_arg = moveuse_arg_after_comma(args_start, args_end, 1);
                const char* cmp = moveuse_arg_after_comma(args_start, args_end, 2);
                if (id_arg && cmp) {
                    uint16_t qid = (uint16_t)strtoul(id_arg, 0, 10);
                    int32_t qv = (int32_t)player_get_quest_value(s, qid);
                    int ok = moveuse_parse_cmp(cmp, qv, 0);
                    if (neg ? ok : !ok) match = 0;
                }
            } else if (name_len == 13 && strncmp(name_start, "HasProfession", 13) == 0 && args_start) {
                const char* comma = strchr(args_start, ',');
                if (comma && comma < args_end) {
                    uint8_t req_voc = (uint8_t)strtoul(comma + 1, 0, 10);
                    int ok = (s->vocation == req_voc ||
                              (req_voc >= 1 && req_voc <= 4 && s->vocation == req_voc + 4));
                    if (neg ? ok : !ok) match = 0;
                }
            } else if (name_len == 8 && strncmp(name_start, "HasLevel", 8) == 0 && args_start) {
                /* (Obj,op,level) */
                const char* cmp = moveuse_arg_after_comma(args_start, args_end, 1);
                if (cmp) {
                    int ok = moveuse_parse_cmp(cmp, (int32_t)s->level, 0);
                    if (neg ? ok : !ok) match = 0;
                }
            } else if (name_len == 19 && strncmp(name_start, "IsObjectInInventory", 19) == 0 && args_start) {
                const char* comma = strchr(args_start, ',');
                if (comma && comma < args_end) {
                    uint16_t tid = (uint16_t)strtoul(comma + 1, 0, 10);
                    int ok = (inventory_count_item(&s->inventory, tid) > 0);
                    if (neg ? ok : !ok) match = 0;
                }
            } else if (name_len == 6 && strncmp(name_start, "Random", 6) == 0 && args_start) {
                uint32_t pct = (uint32_t)strtoul(args_start, 0, 10);
                int ok = ((world_random(s->world) % 100u) < pct);
                if (neg ? ok : !ok) match = 0;
            }
            while (p < arrow && *p != ',') ++p;
        }
        if (!match) {
            continue;
        }

        /* Execute all actions after "->" */
        p = arrow + 2;
        while (*p) {
            while (*p == ' ' || *p == '\t' || *p == ',') ++p;
            if (*p == 0 || *p == '\r' || *p == '\n' || *p == '"') break;
            const char* name_start = p;
            while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_') {
                ++p;
            }
            size_t name_len = (size_t)(p - name_start);
            while (*p == ' ' || *p == '\t') ++p;
            if (*p != '(') {
                while (*p && *p != ',') ++p;
                continue;
            }
            const char* args_start = p + 1;
            int depth = 1;
            int in_quotes = 0;
            ++p;
            while (*p && depth > 0) {
                if (*p == '"') in_quotes = !in_quotes;
                else if (!in_quotes) {
                    if (*p == '(') ++depth;
                    else if (*p == ')') --depth;
                }
                ++p;
            }
            const char* args_end = p - 1;

            if (name_len == 6 && strncmp(name_start, "Change", 6) == 0) {
                const char* comma = strchr(args_start, ',');
                if (comma && comma < args_end) {
                    uint16_t target_id = (uint16_t)strtoul(comma + 1, 0, 10);
                    int changed = 0;
                    WorldMapTile tile;
                    if (get_tile(s->world, x, y, z, &tile)) {
                        for (int i = tile.count - 1; i >= 0; --i) {
                            if (matched_item_id == 0 || tile.items[i].id == matched_item_id) {
                                if (transform_world_item(s->world, x, y, z, (uint8_t)i,
                                                         tile.items[i].id, target_id, now)) {
                                    changed = 1;
                                    matched_item_id = target_id;
                                    break;
                                }
                            }
                        }
                    }
                    if (!changed) {
                        for (int fi = s->world->floor_count - 1; fi >= 0; --fi) {
                            FloorItem* fl = &s->world->floor_items[fi];
                            if (fl->x == x && fl->y == y && fl->z == z &&
                                (matched_item_id == 0 || fl->item.type == matched_item_id)) {
                                fl->item.type = target_id;
                                changed = 1;
                                matched_item_id = target_id;
                                break;
                            }
                        }
                    }
                    if (changed) {
                        broadcast_tile_refresh(s->world, x, y, z, 0);
                    }
                }
            } else if (name_len == 9 && strncmp(name_start, "ChangeRel", 9) == 0) {
                int rx = 0, ry = 0, rz = 0;
                unsigned old_id = 0, new_id = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%d,%d,%d],%u,%u", &rx, &ry, &rz, &old_id, &new_id) == 5) {
                    int tx = x + rx, ty = y + ry, tz = z + rz;
                    int changed = 0;
                    WorldMapTile tile;
                    if (get_tile(s->world, tx, ty, tz, &tile)) {
                        for (int i = 0; i < tile.count; ++i) {
                            if (tile.items[i].id == (uint16_t)old_id) {
                                if (transform_world_item(s->world, tx, ty, tz, (uint8_t)i,
                                                         (uint16_t)old_id, (uint16_t)new_id, now)) {
                                    changed = 1;
                                    break;
                                }
                            }
                        }
                    }
                    if (changed) {
                        broadcast_tile_refresh(s->world, tx, ty, tz, 0);
                    }
                }
            } else if (name_len == 11 && strncmp(name_start, "ChangeOnMap", 11) == 0) {
                unsigned tx = 0, ty = 0, tz = 0, old_id = 0, new_id = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u],%u,%u", &tx, &ty, &tz, &old_id, &new_id) == 5) {
                    int changed = 0;
                    WorldMapTile tile;
                    if (get_tile(s->world, (int)tx, (int)ty, (int)tz, &tile)) {
                        for (int i = 0; i < tile.count; ++i) {
                            if (tile.items[i].id == (uint16_t)old_id) {
                                if (transform_world_item(s->world, (int)tx, (int)ty, (int)tz, (uint8_t)i,
                                                         (uint16_t)old_id, (uint16_t)new_id, now)) {
                                    changed = 1;
                                    break;
                                }
                            }
                        }
                    }
                    if (!changed) {
                        for (int fi = s->world->floor_count - 1; fi >= 0; --fi) {
                            FloorItem* fl = &s->world->floor_items[fi];
                            if (fl->x == tx && fl->y == ty && fl->z == tz && fl->item.type == (uint16_t)old_id) {
                                fl->item.type = (uint16_t)new_id;
                                changed = 1;
                                break;
                            }
                        }
                    }
                    if (changed) {
                        broadcast_tile_refresh(s->world, (int)tx, (int)ty, (int)tz, 0);
                    }
                }
            } else if (name_len == 11 && strncmp(name_start, "CreateOnMap", 11) == 0) {
                unsigned tx = 0, ty = 0, tz = 0, cid = 0, csub = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u],%u,%u", &tx, &ty, &tz, &cid, &csub) >= 4) {
                    int restored = 0;
                    for (int i = 0; i < (int)s->world->item_change_limit; ++i) {
                        WorldItemChange* ch = &s->world->item_changes[i];
                        if (ch->active && ch->x == tx && ch->y == ty && ch->z == tz &&
                            ch->original_id == (uint16_t)cid && ch->current_id == 0) {
                            memset(ch, 0, sizeof(*ch));
                            recalc_item_change_limit(s->world);
                            restored = 1;
                            break;
                        }
                    }
                    if (!restored) {
                        InventoryItem created;
                        if (inventory_make_item((uint16_t)cid, (uint8_t)(csub > 0 ? csub : 1), &created)) {
                            floor_add(s->world, (int)tx, (int)ty, (int)tz, created);
                        }
                    }
                    broadcast_tile_refresh(s->world, (int)tx, (int)ty, (int)tz, 0);
                }
            } else if (name_len == 6 && strncmp(name_start, "Create", 6) == 0) {
                const char* comma = strchr(args_start, ',');
                if (comma && comma < args_end) {
                    unsigned cid = 0, csub = 0;
                    if (sscanf(comma + 1, "%u,%u", &cid, &csub) >= 1) {
                        InventoryItem created;
                        if (inventory_make_item((uint16_t)cid, (uint8_t)(csub > 0 ? csub : 1), &created)) {
                            floor_add(s->world, x, y, z, created);
                            broadcast_tile_refresh(s->world, x, y, z, 0);
                        }
                    }
                }
            } else if ((name_len == 11 && strncmp(name_start, "DeleteOnMap", 11) == 0) ||
                       (name_len == 14 && strncmp(name_start, "DeleteTopOnMap", 14) == 0)) {
                unsigned tx = 0, ty = 0, tz = 0, did = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u],%u", &tx, &ty, &tz, &did) >= 3) {
                    int deleted = 0;
                    for (int fi = s->world->floor_count - 1; fi >= 0; --fi) {
                        const FloorItem* fl = &s->world->floor_items[fi];
                        if (fl->x == tx && fl->y == ty && fl->z == tz &&
                            (did == 0 || fl->item.type == (uint16_t)did)) {
                            floor_remove_world(s->world, fi);
                            deleted = 1;
                            break;
                        }
                    }
                    if (!deleted) {
                        WorldMapTile tile;
                        if (get_tile(s->world, (int)tx, (int)ty, (int)tz, &tile)) {
                            for (int i = tile.count - 1; i >= 0; --i) {
                                if (did == 0 || tile.items[i].id == (uint16_t)did) {
                                    if (transform_world_item(s->world, (int)tx, (int)ty, (int)tz, (uint8_t)i,
                                                             tile.items[i].id, 0, now)) {
                                        deleted = 1;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (deleted) {
                        broadcast_tile_refresh(s->world, (int)tx, (int)ty, (int)tz, 0);
                    }
                }
            } else if (name_len == 12 && strncmp(name_start, "MoveTopOnMap", 12) == 0) {
                unsigned sx = 0, sy = 0, sz = 0, uid = 0, dx = 0, dy = 0, dz = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u],%u,[%u,%u,%u]", &sx, &sy, &sz, &uid, &dx, &dy, &dz) == 7) {
                    move_top_on_map_action(s->world, (int)sx, (int)sy, (int)sz, (uint16_t)uid,
                                           (int)dx, (int)dy, (int)dz);
                }
            } else if (name_len == 7 && strncmp(name_start, "MoveTop", 7) == 0) {
                unsigned uid = 0, dx = 0, dy = 0, dz = 0;
                const char* comma = strchr(args_start, ',');
                const char* br = strchr(args_start, '[');
                if (comma && comma < args_end && sscanf(comma + 1, "%u,[%u,%u,%u]", &uid, &dx, &dy, &dz) == 4) {
                    move_top_on_map_action(s->world, x, y, z, (uint16_t)uid,
                                           (int)dx, (int)dy, (int)dz);
                } else if (br && br < args_end && sscanf(br, "[%u,%u,%u]", &dx, &dy, &dz) == 3) {
                    move_top_on_map_action(s->world, x, y, z, 0,
                                           (int)dx, (int)dy, (int)dz);
                }
            } else if (name_len == 10 && strncmp(name_start, "MoveTopRel", 10) == 0) {
                int rx = 0, ry = 0, rz = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%d,%d,%d]", &rx, &ry, &rz) == 3) {
                    move_top_on_map_action(s->world, x, y, z, 0, x + rx, y + ry, z + rz);
                }
            } else if (name_len == 4 && strncmp(name_start, "Move", 4) == 0) {
                unsigned dx = 0, dy = 0, dz = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u]", &dx, &dy, &dz) == 3) {
                    force_move_player_to(s, (int)dx, (int)dy, (int)dz);
                }
            } else if (name_len == 7 && strncmp(name_start, "MoveRel", 7) == 0) {
                int rx = 0, ry = 0, rz = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%d,%d,%d]", &rx, &ry, &rz) == 3) {
                    int ref_obj = (strstr(args_start, "Obj1") != 0 && strstr(args_start, "Obj1") < br);
                    int nx = (ref_obj ? x : (int)s->x) + rx;
                    int ny = (ref_obj ? y : (int)s->y) + ry;
                    int nz = (ref_obj ? z : (int)s->z) + rz;
                    force_move_player_to(s, nx, ny, nz);
                }
            } else if (name_len == 8 && strncmp(name_start, "SetStart", 8) == 0) {
                unsigned sx = 0, sy = 0, sz = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u]", &sx, &sy, &sz) == 3) {
                    s->temple_x = (uint16_t)sx;
                    s->temple_y = (uint16_t)sy;
                    s->temple_z = (uint8_t)sz;
                }
            } else if (name_len == 6 && strncmp(name_start, "Effect", 6) == 0) {
                const char* comma = strchr(args_start, ',');
                if (comma && comma < args_end) {
                    unsigned eff = (unsigned)strtoul(comma + 1, 0, 10);
                    uint8_t eff_wire = eff > 0 ? (uint8_t)(eff - 1) : EFFECT_PUFF;
                    if (strncmp(args_start, "User", 4) == 0) {
                        broadcast_magic_effect(s, s->x, s->y, s->z, eff_wire);
                    } else {
                        broadcast_magic_effect(s, x, y, z, eff_wire);
                    }
                }
            } else if (name_len == 11 && strncmp(name_start, "EffectOnMap", 11) == 0) {
                unsigned ex = 0, ey = 0, ez = 0, eff = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u],%u", &ex, &ey, &ez, &eff) == 4) {
                    uint8_t eff_wire = eff > 0 ? (uint8_t)(eff - 1) : EFFECT_PUFF;
                    broadcast_magic_effect_world(s->world, (int)ex, (int)ey, (int)ez, eff_wire);
                }
            } else if (name_len == 13 && strncmp(name_start, "SetQuestValue", 13) == 0) {
                const char* comma = strchr(args_start, ',');
                if (comma && comma < args_end) {
                    unsigned qid = 0, qval = 0;
                    if (sscanf(comma + 1, "%u,%u", &qid, &qval) == 2) {
                        player_set_quest_value(s, (uint16_t)qid, (uint16_t)qval);
                    }
                }
            } else if (name_len == 17 && strncmp(name_start, "DeleteInInventory", 17) == 0) {
                const char* comma = strchr(args_start, ',');
                if (comma && comma < args_end) {
                    unsigned did = 0, dcnt = 1;
                    if (sscanf(comma + 1, "%u,%u", &did, &dcnt) >= 1) {
                        if (inventory_delete_item(&s->inventory, (uint16_t)did, dcnt > 0 ? dcnt : 1)) {
                            NetMsgWriter inv_w;
                            out_begin(&inv_w);
                            append_container_window_sync(s, &inv_w, 1);
                            inventory_write_state(&s->inventory, &inv_w);
                            add_stats(&inv_w, s);
                            out_send(s, &inv_w);
                        }
                    }
                }
            } else if (name_len == 6 && strncmp(name_start, "Damage", 6) == 0) {
                const char* c1 = strchr(args_start, ',');
                const char* c2 = c1 ? strchr(c1 + 1, ',') : 0;
                const char* c3 = c2 ? strchr(c2 + 1, ',') : 0;
                if (c3 && c3 < args_end) {
                    uint32_t dmg = (uint32_t)strtoul(c3 + 1, 0, 10);
                    if (dmg > 0) {
                        apply_player_damage(s, dmg, now);
                    }
                }
            } else if (name_len == 12 && strncmp(name_start, "MonsterOnMap", 12) == 0) {
                unsigned mx = 0, my = 0, mz = 0, mrace = 0;
                const char* br = strchr(args_start, '[');
                if (br && br < args_end && sscanf(br, "[%u,%u,%u],%u", &mx, &my, &mz, &mrace) == 4) {
                    const MonsterDefinition* mdef = monster_catalog_find_race((uint16_t)mrace);
                    if (mdef) {
                        for (int m = 0; m < MAX_MONSTERS; ++m) {
                            if (!s->world->monsters[m].active) {
                                initialize_monster_at(s->world, (uint8_t)m, mdef,
                                                      (uint16_t)mx, (uint16_t)my, (uint8_t)mz,
                                                      MONSTER_HOME_NONE, now);
                                broadcast_tile_refresh(s->world, (int)mx, (int)my, (int)mz, 0);
                                break;
                            }
                        }
                    }
                }
            } else if ((name_len == 4 && strncmp(name_start, "Text", 4) == 0) ||
                       (name_len == 9 && strncmp(name_start, "TextOnMap", 9) == 0)) {
                const char* q1 = strchr(args_start, '"');
                if (q1 && q1 < args_end) {
                    const char* q2 = strchr(q1 + 1, '"');
                    if (q2 && q2 < args_end) {
                        char msg[160];
                        size_t len = (size_t)(q2 - (q1 + 1));
                        if (len >= sizeof(msg)) len = sizeof(msg) - 1;
                        memcpy(msg, q1 + 1, len);
                        msg[len] = '\0';
                        send_text(s, MESSAGE_EVENT_DEFAULT, msg);
                    }
                }
            }
        }
        return 1;
    }
    return 0;
}

static int trigger_special_lever_quest(GameSession* s, int x, int y, int z, uint32_t now)
{
    /* Desert Dungeon 10k Quest lever (32673, 32085..32086, 8) */
    if (x == 32673 && (y == 32085 || y == 32086) && z == 8) {
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* p = &s->world->sessions[i];
            if (p->active && p->logged_in && !p->dead && p->z == 8 &&
                p->x >= 32669 && p->x <= 32677 && p->y >= 32083 && p->y <= 32093) {
                broadcast_magic_effect(p, p->x, p->y, p->z, EFFECT_TELEPORT);
                teleport_player(p, 32671, 32070, 8);
                broadcast_magic_effect(p, p->x, p->y, p->z, EFFECT_TELEPORT);
            }
        }
        return 1;
    }
    /* The Annihilator lever (33226, 31671, 13 or 33221, 31671, 13) */
    if ((x == 33226 || x == 33221) && y == 31671 && z == 13) {
        for (uint16_t cx = 33219; cx <= 33224; ++cx) {
            for (uint16_t cy = 31657; cy <= 31661; ++cy) {
                WorldMapTile ctile;
                if (get_tile(s->world, cx, cy, 13, &ctile)) {
                    for (int ci = ctile.count - 1; ci >= 0; --ci) {
                        if (ctile.items[ci].id == 1772) {
                            world_map_remove_item(cx, cy, 13, (uint8_t)ci);
                        }
                    }
                }
            }
        }
        int idx = 0;
        for (int i = 0; i < s->world->session_count; ++i) {
            GameSession* p = &s->world->sessions[i];
            if (p->active && p->logged_in && !p->dead && p->z == 13 &&
                p->x >= 33221 && p->x <= 33226 && p->y == 31671) {
                broadcast_magic_effect(p, p->x, p->y, p->z, EFFECT_TELEPORT);
                teleport_player(p, 33222 - (idx % 4), 31659, 13);
                broadcast_magic_effect(p, p->x, p->y, p->z, EFFECT_TELEPORT);
                idx++;
            }
        }
        const MonsterDefinition* demon = monster_catalog_find_name("Demon");
        if (demon) {
            int has_demon = 0;
            for (int m = 0; m < MAX_MONSTERS; ++m) {
                if (s->world->monsters[m].active && s->world->monsters[m].z == 13 &&
                    s->world->monsters[m].x >= 33217 && s->world->monsters[m].x <= 33224 &&
                    s->world->monsters[m].y >= 31657 && s->world->monsters[m].y <= 31661) {
                    has_demon = 1;
                    break;
                }
            }
            if (!has_demon) {
                static const uint16_t demon_coords[][2] = {
                    {33219, 31657}, {33221, 31657}, {33220, 31661}, {33222, 31661}
                };
                for (int d = 0; d < 4; ++d) {
                    for (int m = 0; m < MAX_MONSTERS; ++m) {
                        if (!s->world->monsters[m].active) {
                            initialize_monster_at(s->world, (uint8_t)m, demon,
                                                  demon_coords[d][0], demon_coords[d][1], 13,
                                                  MONSTER_HOME_NONE, now);
                            broadcast_tile_refresh(s->world, demon_coords[d][0], demon_coords[d][1], 13, 0);
                            break;
                        }
                    }
                }
            }
        }
        return 1;
    }
    return 0;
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

    if (use_quest_chest(s, x, y, z)) {
        return 1;
    }

    if (is_house_bed(item.id)) {
        return use_house_bed(s, x, y, z, now);
    }

    if (is_musical_instrument(item.id)) {
        play_musical_instrument(s, x, y, z, item.id);
        return 1;
    }

    if (is_spellbook_item(item.id)) {
        send_spellbook_text_window(s, item.id);
        return 1;
    }

    if (execute_moveuse_coord_rules(s, x, y, z, item.id, MOVEUSE_TRIGGER_USE, now)) {
        return 1;
    }

    if (world_map_item_is_rotatable(item.id)) {
        uint16_t target = world_map_rotate_target(item.id);
        if (target && transform_world_item(s->world, x, y, z, item_index, item.id, target, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            return 1;
        }
    }

    /* Mature wheat (3653) -> cut wheat (3651) + bunch of wheat (3605) */
    if (item.id == 3653) {
        if (transform_world_item(s->world, x, y, z, item_index, item.id, 3651, now)) {
            InventoryItem wheat;
            if (inventory_make_item(3605, 1, &wheat)) {
                floor_add(s->world, x, y, z, wheat);
            }
            broadcast_magic_effect(s, x, y, z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, x, y, z, 0);
            send_text(s, MESSAGE_EVENT_DEFAULT, "You harvest some wheat.");
            return 1;
        }
    }

    /* Closed bear trap (3481) -> opens (3482) */
    if (item.id == 3481) {
        if (transform_world_item(s->world, x, y, z, item_index, item.id, 3482, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            return 1;
        }
    }
    /* Open bear trap (3482) -> snaps closed (3481) with puff effect */
    if (item.id == 3482) {
        if (transform_world_item(s->world, x, y, z, item_index, item.id, 3481, now)) {
            broadcast_magic_effect(s, x, y, z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, x, y, z, 0);
            return 1;
        }
    }

    if (use_rookgaard_rat_bridge(s, x, y, z, item.id, now)) {
        return 1;
    }

    /* Desert Dungeon 10k Quest & Annihilator levers */
    if ((item.id == 2772 || item.id == 2773) &&
        ((x == 32673 && (y == 32085 || y == 32086) && z == 8) ||
         ((x == 33226 || x == 33221) && y == 31671 && z == 13))) {
        uint16_t next_lever = item.id == 2772 ? 2773 : 2772;
        transform_world_item(s->world, x, y, z, item_index, item.id, next_lever, now);
        broadcast_tile_refresh(s->world, x, y, z, 0);
        trigger_special_lever_quest(s, x, y, z, now);
        return 1;
    }

    /* Rookgaard Katana room lever (32182, 32145, 11) -> door (32177, 32148, 11) */
    if (x == 32182 && y == 32145 && z == 11 && (item.id == 2772 || item.id == 2773)) {
        uint16_t next_lever = item.id == 2772 ? 2773 : 2772;
        if (transform_world_item(s->world, x, y, z, item_index, item.id, next_lever, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            WorldMapTile door_tile;
            if (get_tile(s->world, 32177, 32148, 11, &door_tile)) {
                for (int i = 0; i < door_tile.count; ++i) {
                    uint16_t id = door_tile.items[i].id;
                    if (id == 1628 || id == 1629 || id == 1630) {
                        transform_world_item(s->world, 32177, 32148, 11, (uint8_t)i, id,
                                             item.id == 2772 ? 1628 : 1630, now);
                        broadcast_tile_refresh(s->world, 32177, 32148, 11, 0);
                        break;
                    }
                }
            }
            return 1;
        }
    }

    /* Rookgaard Bear room lever (32148, 32105, 11) -> grate/stone (32145, 32101, 11) */
    if (x == 32148 && y == 32105 && z == 11 && (item.id == 2772 || item.id == 2773)) {
        uint16_t next_lever = item.id == 2772 ? 2773 : 2772;
        if (transform_world_item(s->world, x, y, z, item_index, item.id, next_lever, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            if (item.id == 2772) {
                WorldMapTile grate_tile;
                if (get_tile(s->world, 32145, 32101, 11, &grate_tile)) {
                    for (int i = 0; i < grate_tile.count; ++i) {
                        if (grate_tile.items[i].id == 1791) {
                            world_map_remove_item(32145, 32101, 11, (uint8_t)i);
                            broadcast_tile_refresh(s->world, 32145, 32101, 11, 0);
                            break;
                        }
                    }
                }
            } else {
                InventoryItem rock;
                if (inventory_make_item(1791, 0, &rock)) {
                    floor_add(s->world, 32145, 32101, 11, rock);
                    broadcast_tile_refresh(s->world, 32145, 32101, 11, 0);
                }
            }
            return 1;
        }
    }

    /* Rookgaard Academy secret wall lever (32093, 32174, 8) -> wall (32095, 32173, 8) */
    if (x == 32093 && y == 32174 && z == 8 && (item.id == 2772 || item.id == 2773)) {
        uint16_t next_lever = item.id == 2772 ? 2773 : 2772;
        if (transform_world_item(s->world, x, y, z, item_index, item.id, next_lever, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            if (item.id == 2772) {
                WorldMapTile wall_tile;
                if (get_tile(s->world, 32095, 32173, 8, &wall_tile)) {
                    for (int i = 0; i < wall_tile.count; ++i) {
                        if (wall_tile.items[i].id == 1271) {
                            world_map_remove_item(32095, 32173, 8, (uint8_t)i);
                            broadcast_tile_refresh(s->world, 32095, 32173, 8, 0);
                            break;
                        }
                    }
                }
            } else {
                InventoryItem wall;
                if (inventory_make_item(1271, 0, &wall)) {
                    floor_add(s->world, 32095, 32173, 8, wall);
                    broadcast_tile_refresh(s->world, 32095, 32173, 8, 0);
                }
            }
            return 1;
        }
    }

    /* Generic lever toggle (2772 <-> 2773) */
    if (item.id == 2772 || item.id == 2773) {
        uint16_t next_id = item.id == 2772 ? 2773 : 2772;
        if (transform_world_item(s->world, x, y, z, item_index, item.id, next_id, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            return 1;
        }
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

    /* Level doors (Gates of Expertise) */
    if (is_level_door(item.id)) {
        uint16_t req_level = 0;
        uint16_t req_quest = 0;
        world_map_get_door_info(x, y, z, 0, &req_level, &req_quest);
        if (req_level == 0) {
            req_level = 8;
            for (size_t ld = 0; ld < sizeof(g_level_door_defs)/sizeof(g_level_door_defs[0]); ++ld) {
                if (g_level_door_defs[ld].x == x &&
                    g_level_door_defs[ld].y == y &&
                    g_level_door_defs[ld].z == z) {
                    req_level = g_level_door_defs[ld].req_level;
                    break;
                }
            }
        }
        int is_closed = (item.id % 2 == 0) || (item.id == 1687) || (item.id == 1696);
        if (is_closed && s->level < req_level) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Only the worthy may pass.");
            return 1;
        }
        uint16_t next_id = (item.id % 2 == 0) ? item.id + 1 : item.id - 1;
        if (transform_world_item(s->world, x, y, z, item_index, item.id, next_id, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            return 1;
        }
        return 1;
    }

    /* House Doors */
    int house_door_idx = -1;
    House* house = house_find_by_door(x, y, z, &house_door_idx);
    if (house && (house->doors[house_door_idx].closed_id != 0 ||
                  world_map_keydoor_target(item.id) != 0 ||
                  world_map_change_target(item.id) != 0)) {
        int is_closed = (item.id == house->doors[house_door_idx].closed_id || (item.flags & WORLD_MAP_ITEM_BLOCKS));
        if (is_closed) {
            if (!house_can_open_door(house, house_door_idx, s->name)) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "The door seems to be sealed against unwanted intruders.");
                return 1;
            }
            uint16_t open_id = house->doors[house_door_idx].open_id;
            if (!open_id) open_id = world_map_change_target(item.id);
            if (!open_id) {
                uint16_t kd = world_map_keydoor_target(item.id);
                if (kd) open_id = world_map_change_target(kd);
                if (!open_id) open_id = kd;
            }
            if (!open_id) open_id = (uint16_t)(item.id + 1);
            if (transform_world_item(s->world, x, y, z, item_index, item.id, open_id, now)) {
                broadcast_tile_refresh(s->world, x, y, z, 0);
                return 1;
            }
        } else {
            if (tile_has_creature_at(s->world, x, y, z)) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "An obstacle is in the way.");
                return 1;
            }
            uint16_t closed_id = house->doors[house_door_idx].closed_id;
            if (!closed_id) closed_id = world_map_change_target(item.id);
            if (!closed_id) closed_id = world_map_keydoor_target(item.id);
            if (!closed_id) closed_id = (uint16_t)(item.id - 1);
            if (transform_world_item(s->world, x, y, z, item_index, item.id, closed_id, now)) {
                broadcast_tile_refresh(s->world, x, y, z, 0);
                return 1;
            }
        }
    }

    uint16_t keydoor = world_map_keydoor_target(item.id);
    if (keydoor && !(item.flags & WORLD_MAP_ITEM_CHANGE_USE)) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "It is locked.");
        return 1;
    }

    if (item.flags & WORLD_MAP_ITEM_CHANGE_USE) {
        uint16_t target = world_map_change_target(item.id);
        if (target) {
            if (world_map_item_type_flags(target) & WORLD_MAP_ITEM_BLOCKS) {
                if (tile_has_creature_at(s->world, x, y, z)) {
                    send_text(s, MESSAGE_EVENT_DEFAULT, "An obstacle is in the way.");
                    return 1;
                }
            }
            if (transform_world_item(s->world, x, y, z, item_index,
                                     item.id, target, now)) {
                broadcast_tile_refresh(s->world, x, y, z, 0);
                return 1;
            }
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
    trace("[%s] %s eats item %u (%u food seconds)\n",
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
            if (is_depot_locker(sprite_id)) {
                open_player_depot(s, sprite_id, window_id);
                return;
            }
            if (use_world_item(s, x, y, z, sprite_id, stackpos, now)) {
                return;
            }
            if (use_quest_chest(s, x, y, z)) {
                return;
            }
            if (execute_moveuse_coord_rules(s, x, y, z, sprite_id, MOVEUSE_TRIGGER_USE, now)) {
                return;
            }
            int house_door_idx = -1;
            House* house = house_find_by_door(x, y, z, &house_door_idx);
            if (house && (sprite_id == house->doors[house_door_idx].closed_id ||
                          sprite_id == house->doors[house_door_idx].open_id)) {
                for (int fi = 0; fi < s->world->floor_count; ++fi) {
                    FloorItem* fl = &s->world->floor_items[fi];
                    if (fl->x == x && fl->y == y && fl->z == z &&
                        (fl->item.type == house->doors[house_door_idx].closed_id ||
                         fl->item.type == house->doors[house_door_idx].open_id)) {
                        int is_closed = (fl->item.type == house->doors[house_door_idx].closed_id);
                        if (is_closed) {
                            if (!house_can_open_door(house, house_door_idx, s->name)) {
                                send_text(s, MESSAGE_EVENT_DEFAULT, "The door seems to be sealed against unwanted intruders.");
                                return;
                            }
                            fl->item.type = house->doors[house_door_idx].open_id;
                            broadcast_tile_refresh(s->world, x, y, z, 0);
                            return;
                        } else {
                            if (tile_has_creature_at(s->world, x, y, z)) {
                                send_text(s, MESSAGE_EVENT_DEFAULT, "An obstacle is in the way.");
                                return;
                            }
                            fl->item.type = house->doors[house_door_idx].closed_id;
                            broadcast_tile_refresh(s->world, x, y, z, 0);
                            return;
                        }
                    }
                }
            }

            int index = floor_resolve(s, x, y, z, stackpos, sprite_id);
            if (index < 0) {
                for (int fi = s->world->floor_count - 1; fi >= 0; --fi) {
                    const FloorItem* fl = &s->world->floor_items[fi];
                    if (floor_item_at(fl, x, y, z) &&
                        inventory_client_id(&fl->item) == sprite_id &&
                        (is_house_bed(fl->item.type) ||
                         is_musical_instrument(fl->item.type) ||
                         is_spellbook_item(fl->item.type) ||
                         is_writable_book_or_scroll(fl->item.type) ||
                         world_map_item_is_rotatable(fl->item.type) ||
                         fl->item.type == 2772 || fl->item.type == 2773 ||
                         fl->item.type == 3481 || fl->item.type == 3482)) {
                        index = fi;
                        break;
                    }
                }
            }
            if (index >= 0) {
                InventoryItem* fl_item = &s->world->floor_items[index].item;
                if (is_house_bed(fl_item->type)) {
                    use_house_bed(s, x, y, z, now);
                    return;
                }
                if (is_musical_instrument(fl_item->type)) {
                    play_musical_instrument(s, x, y, z, fl_item->type);
                    return;
                }
                if (is_spellbook_item(fl_item->type)) {
                    send_spellbook_text_window(s, fl_item->type);
                    return;
                }
                if (is_writable_book_or_scroll(fl_item->type)) {
                    send_writable_item_text_window(s, fl_item);
                    return;
                }
                if (world_map_item_is_rotatable(fl_item->type)) {
                    uint16_t target = world_map_rotate_target(fl_item->type);
                    if (target) {
                        fl_item->type = target;
                        broadcast_tile_refresh(s->world, x, y, z, 0);
                        return;
                    }
                }
                /* Floor lever toggle for Desert / Annihilator / generic */
                if (fl_item->type == 2772 || fl_item->type == 2773) {
                    fl_item->type = (fl_item->type == 2772) ? 2773 : 2772;
                    broadcast_tile_refresh(s->world, x, y, z, 0);
                    trigger_special_lever_quest(s, x, y, z, now);
                    return;
                }
                if (s->world->floor_items[index].item.type == 3481) {
                    s->world->floor_items[index].item.type = 3482;
                    NetMsgWriter trap_out;
                    out_begin(&trap_out);
                    add_tile_refresh(&trap_out, s, x, y, z);
                    out_send(s, &trap_out);
                    broadcast_tile_refresh(s->world, x, y, z, s);
                    return;
                }
                if (s->world->floor_items[index].item.type == 3482) {
                    s->world->floor_items[index].item.type = 3481;
                    broadcast_magic_effect(s, x, y, z, EFFECT_PUFF);
                    NetMsgWriter trap_out;
                    out_begin(&trap_out);
                    add_tile_refresh(&trap_out, s, x, y, z);
                    out_send(s, &trap_out);
                    broadcast_tile_refresh(s->world, x, y, z, s);
                    return;
                }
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
                    trace("[%s] %s opens floor container %u\n",
                           s->peer_ip, s->name, (unsigned)window_id);
                    out_send(s, &floor_out);
                    return;
                }
            }
        }
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }

    InventoryItem* inv_item = inventory_find_mut(&s->inventory, x, y, z);
    if (inv_item && inventory_client_id(inv_item) == sprite_id) {
        if (is_musical_instrument(inv_item->type)) {
            play_musical_instrument(s, s->x, s->y, s->z, inv_item->type);
            return;
        }
        if (is_spellbook_item(inv_item->type)) {
            send_spellbook_text_window(s, inv_item->type);
            return;
        }
        if (is_writable_book_or_scroll(inv_item->type)) {
            send_writable_item_text_window(s, inv_item);
            return;
        }
        if (world_map_item_is_rotatable(inv_item->type)) {
            uint16_t target = world_map_rotate_target(inv_item->type);
            if (target) {
                inv_item->type = target;
                NetMsgWriter rot_w;
                out_begin(&rot_w);
                append_container_window_sync(s, &rot_w, 1);
                inventory_write_state(&s->inventory, &rot_w);
                out_send(s, &rot_w);
                return;
            }
        }
        /* Direct Coin Stack Exchange:
         * 100 Gold (3031) -> 1 Platinum (3035)
         * 100 Platinum (3035) -> 1 Crystal (3043)
         * <100 Platinum (3035) -> 100 Gold (3031)
         * Crystal (3043) -> 100 Platinum (3035) */
        if (inv_item->type == 3031 && inv_item->subtype == 100) {
            inv_item->type = 3035;
            inv_item->subtype = 1;
            NetMsgWriter cw;
            out_begin(&cw);
            append_container_window_sync(s, &cw, 1);
            inventory_write_state(&s->inventory, &cw);
            add_stats(&cw, s);
            out_send(s, &cw);
            return;
        }
        if (inv_item->type == 3035 && inv_item->subtype == 100) {
            inv_item->type = 3043;
            inv_item->subtype = 1;
            NetMsgWriter cw;
            out_begin(&cw);
            append_container_window_sync(s, &cw, 1);
            inventory_write_state(&s->inventory, &cw);
            add_stats(&cw, s);
            out_send(s, &cw);
            return;
        }
        if (inv_item->type == 3035 && inv_item->subtype >= 1 && inv_item->subtype < 100) {
            if (inv_item->subtype == 1) {
                inv_item->type = 3031;
                inv_item->subtype = 100;
            } else {
                inv_item->subtype--;
                player_give_or_drop_item(s, 3031, 100);
            }
            NetMsgWriter cw;
            out_begin(&cw);
            append_container_window_sync(s, &cw, 1);
            inventory_write_state(&s->inventory, &cw);
            add_stats(&cw, s);
            out_send(s, &cw);
            return;
        }
        if (inv_item->type == 3043 && inv_item->subtype >= 1) {
            if (inv_item->subtype == 1) {
                inv_item->type = 3035;
                inv_item->subtype = 100;
            } else {
                inv_item->subtype--;
                player_give_or_drop_item(s, 3035, 100);
            }
            NetMsgWriter cw;
            out_begin(&cw);
            append_container_window_sync(s, &cw, 1);
            inventory_write_state(&s->inventory, &cw);
            add_stats(&cw, s);
            out_send(s, &cw);
            return;
        }
        /* Helmet of the Ancients 7-piece assembly (3222..3228 -> 3229) */
        if (inv_item->type >= 3222 && inv_item->type <= 3228) {
            int has_all_seven = 1;
            for (uint16_t pid = 3222; pid <= 3228; ++pid) {
                if (inventory_count_item(&s->inventory, pid) < 1) {
                    has_all_seven = 0;
                    break;
                }
            }
            if (has_all_seven) {
                for (uint16_t pid = 3222; pid <= 3228; ++pid) {
                    inventory_delete_item(&s->inventory, pid, 1);
                }
                player_give_or_drop_item(s, 3229, 1);
                broadcast_magic_effect(s, s->x, s->y, s->z, 13);
                NetMsgWriter cw;
                out_begin(&cw);
                append_container_window_sync(s, &cw, 1);
                inventory_write_state(&s->inventory, &cw);
                add_stats(&cw, s);
                out_send(s, &cw);
                send_text(s, MESSAGE_EVENT_DEFAULT, "You have assembled the Helmet of the Ancients!");
                return;
            }
        }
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
    uint16_t hp_gain = 0;
    const char* drink_sound = 0;
    uint8_t fluid_type = 0;
    if (inventory_drink(&s->inventory, &w, x, y, z, sprite_id,
                        &mana_gain, &hp_gain, &drink_sound, &fluid_type)) {
        if (mana_gain > 0) {
            unsigned mana = (unsigned)s->mana + mana_gain;
            s->mana = (uint16_t)(mana < s->max_mana ? mana : s->max_mana);
        }
        if (hp_gain > 0) {
            unsigned hp = (unsigned)s->health + hp_gain;
            s->health = (uint16_t)(hp < s->max_health ? hp : s->max_health);
        }
        if (fluid_type == LIQUID_BEER || fluid_type == LIQUID_WINE) {
            if (s->inventory.slots[9].type == ITEM_DWARVEN_RING_ACTIVE) {
                s->drunk_until_ms = 0;
            } else {
                uint32_t current_rem = (s->drunk_until_ms && (int32_t)(s->drunk_until_ms - now) > 0)
                    ? (s->drunk_until_ms - now) : 0u;
                uint32_t new_rem = current_rem + 30000u;
                if (new_rem > 300000u) new_rem = 300000u;
                s->drunk_until_ms = now + new_rem;
            }
        }
        add_stats(&w, s);
        uint32_t statement_id = ++g_statement_id;
        add_spatial_speech(&w, s, statement_id,
                           TALKTYPE_MONSTER_SAY, drink_sound);
        append_container_window_sync(s, &w, 0);
        trace("[%s] %s drinks item %u (fluid %u, +%u mana, +%u hp)\n",
               s->peer_ip, s->name, (unsigned)sprite_id, (unsigned)fluid_type,
               (unsigned)mana_gain, (unsigned)hp_gain);
        out_send(s, &w);
        if (hp_gain > 0) {
            broadcast_health(s);
        }
        send_icons(s);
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
        trace("[%s] %s opens container %u\n",
               s->peer_ip, s->name, (unsigned)window_id);
        out_send(s, &w);
    }
}

static int is_liquid_pool(uint16_t id)
{
    return (id >= 2886 && id <= 2891) || (id >= 2895 && id <= 2900);
}

static uint8_t liquid_pool_type(uint16_t id)
{
    if (id >= 2886 && id <= 2888) return 5; /* blood */
    if (id >= 2889 && id <= 2891) return 1; /* water */
    if (id >= 2895 && id <= 2897) return 6; /* slime */
    if (id >= 2898 && id <= 2900) return 7; /* oil */
    return 0;
}

static int is_liquid_container(uint16_t id)
{
    return (world_map_item_type_flags(id) & WORLD_MAP_ITEM_FLUID) && !is_liquid_pool(id);
}

static GameSession* find_player_at(GameWorld* world, int x, int y, int z)
{
    if (!world) return 0;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* p = &world->sessions[i];
        if (p->active && p->logged_in && !p->dead && p->x == x && p->y == y && p->z == z) {
            return p;
        }
    }
    return 0;
}

static Monster* find_monster_at(GameWorld* world, int x, int y, int z, int* slot_out)
{
    if (!world) return 0;
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster* m = &world->monsters[i];
        if (m->active && m->x == x && m->y == y && m->z == z) {
            if (slot_out) *slot_out = i;
            return m;
        }
    }
    return 0;
}

static void apply_combat_damage_at(GameSession* attacker, int x, int y, int z,
                                   uint32_t damage, uint32_t now)
{
    if (!attacker || !attacker->world || damage == 0) return;
    GameSession* victim_p = find_player_at(attacker->world, x, y, z);
    if (victim_p && victim_p != attacker) {
        if (pvp_combat_allowed(attacker, victim_p)) {
            apply_player_damage_from(victim_p, attacker, damage, now);
        }
        return;
    }
    int mslot = -1;
    Monster* victim_m = find_monster_at(attacker->world, x, y, z, &mslot);
    if (victim_m) {
        uint32_t dealt = damage < victim_m->health ? damage : victim_m->health;
        uint32_t recorded = victim_m->damage_by_slot[attacker->slot];
        victim_m->damage_by_slot[attacker->slot] =
            dealt > 0xFFFFFFFFu - recorded ? 0xFFFFFFFFu : recorded + dealt;
        victim_m->next_ai_ms = now;
        if (victim_m->target_slot == 0xFF) {
            victim_m->target_slot = attacker->slot;
        } else if (victim_m->target_slot != attacker->slot) {
            const MonsterDefinition* vm_def = victim_m->definition ? victim_m->definition : monster_catalog_fallback();
            if (vm_def && vm_def->strategy[2] > 0 &&
                victim_m->damage_by_slot[attacker->slot] > victim_m->damage_by_slot[victim_m->target_slot]) {
                victim_m->target_slot = attacker->slot;
            }
        }
        victim_m->health -= dealt;
        broadcast_monster_health(attacker->world, victim_m);
        broadcast_animated_damage(attacker->world, victim_m->x, victim_m->y, victim_m->z, dealt);
        if (victim_m->health == 0) {
            remove_dead_monster(attacker->world, mslot, attacker, now);
        }
    }
}

static int is_rune_item(uint16_t id)
{
    return (id >= 3148 && id <= 3203);
}

static int create_ground_field(GameSession* caster, uint16_t x, uint16_t y, uint8_t z, uint16_t field_id, uint32_t now)
{
    if (!caster || !caster->world) return 0;
    GameWorld* world = caster->world;
    if (tile_is_protection_zone(world, x, y, z)) {
        return 0;
    }
    WorldMapTile tile;
    if (!get_tile(world, x, y, z, &tile)) {
        return 0;
    }
    for (int i = 0; i < tile.count; ++i) {
        if (tile.items[i].flags & WORLD_MAP_ITEM_BLOCKS) {
            return 0;
        }
    }
    /* Magic wall (2128) and wild growth (2130) cannot be placed on top of creatures */
    if (field_id == 2128 || field_id == 2129 || field_id == 2130) {
        if (tile_has_creature_at(world, x, y, z)) {
            return 0;
        }
    }
    /* Replace any existing field on this tile */
    for (int i = 0; i < world->floor_count; ++i) {
        FloorItem* fi = &world->floor_items[i];
        if (fi->x == x && fi->y == y && fi->z == z) {
            uint16_t tid = fi->item.type;
            if ((tid >= 2118 && tid <= 2130) || (tid >= 1487 && tid <= 1510)) {
                floor_remove_world(world, i);
                break;
            }
        }
    }
    InventoryItem field_item;
    if (!inventory_make_item(field_id, 0, &field_item)) {
        return 0;
    }
    inventory_start_decay(&field_item, now);
    if (!floor_add(world, x, y, z, field_item)) {
        return 0;
    }
    consider_item_decay(field_item.expires_at_ms, &world->next_item_decay_ms);
    broadcast_tile_refresh(world, x, y, z, 0);

    /* If placed on a creature, apply combat damage/conditions */
    if (field_id == 2118) { /* fire field */
        apply_combat_damage_at(caster, x, y, z, 20, now);
        GameSession* p = find_player_at(world, x, y, z);
        if (p) {
            p->burn_ticks = 5;
            p->burn_damage = 10;
            p->next_burn_ms = now + 3000;
        }
        int mslot = -1;
        Monster* m = find_monster_at(world, x, y, z, &mslot);
        if (m) {
            m->burn_ticks = 5;
            m->burn_damage = 10;
            m->next_burn_ms = now + 3000;
        }
    } else if (field_id == 2121) { /* poison field */
        apply_combat_damage_at(caster, x, y, z, 20, now);
        GameSession* p = find_player_at(world, x, y, z);
        if (p) {
            p->poison_ticks = 8;
            p->poison_damage = 5;
            p->next_poison_ms = now + 4000;
        }
        int mslot = -1;
        Monster* m = find_monster_at(world, x, y, z, &mslot);
        if (m) {
            m->poison_ticks = 8;
            m->poison_damage = 5;
            m->next_poison_ms = now + 4000;
        }
    } else if (field_id == 2122) { /* energy field */
        apply_combat_damage_at(caster, x, y, z, 30, now);
        GameSession* p = find_player_at(world, x, y, z);
        if (p) {
            p->energy_ticks = 4;
            p->energy_damage = 25;
            p->next_energy_ms = now + 2500;
        }
        int mslot = -1;
        Monster* m = find_monster_at(world, x, y, z, &mslot);
        if (m) {
            m->energy_ticks = 4;
            m->energy_damage = 25;
            m->next_energy_ms = now + 2500;
        }
    }
    return 1;
}

static void handle_use_item_ex(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint16_t from_x = nmr_u16(r);
    uint16_t from_y = nmr_u16(r);
    uint8_t from_z = nmr_u8(r);
    uint16_t source_id = nmr_u16(r);
    uint8_t from_stack = nmr_u8(r);         /* source stack position */
    uint16_t to_x = nmr_u16(r);
    uint16_t to_y = nmr_u16(r);
    uint8_t to_z = nmr_u8(r);
    uint16_t target_id = nmr_u16(r);
    uint8_t target_stack = nmr_u8(r);

    int is_self_target = (to_x == 0xFFFF || (to_x == s->x && to_y == s->y && to_z == s->z));
    if (to_x == 0xFFFF && (is_rune_item(source_id) || target_id == 99)) {
        to_x = s->x;
        to_y = s->y;
        to_z = s->z;
    }
    int max_dist = 1;
    if (source_id == 3483) {
        max_dist = 4;
    } else if (is_rune_item(source_id)) {
        max_dist = 7;
    }
    int tdx = to_x > s->x ? to_x - s->x : s->x - to_x;
    int tdy = to_y > s->y ? to_y - s->y : s->y - to_y;
    if (r->error || (!is_self_target && (to_z != s->z || tdx > max_dist || tdy > max_dist))) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }
    int source_ok = 0;
    if (from_x == 0xFFFF) {
        const InventoryItem* tool = inventory_find(&s->inventory,
                                                   from_x, from_y, from_z);
        if (tool && inventory_client_id(tool) == source_id) {
            source_ok = 1;
        }
    } else if (floor_position_in_reach(s, from_x, from_y, from_z)) {
        GroundItemSource src;
        if (resolve_ground_source(s, from_x, from_y, from_z, from_stack, source_id, &src)) {
            source_ok = 1;
        }
    }
    if (!source_ok) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }

    /* Rune Casting */
    if (is_rune_item(source_id)) {

        if ((int32_t)(now - s->next_spell_ms) < 0) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "You are exhausted.");
            return;
        }

        /* 1. Ultimate Healing (UH - 3160) & Intense Healing (IH - 3152) */
        if (source_id == 3160 || source_id == 3152) {
            GameSession* target_player = find_player_at(s->world, to_x, to_y, to_z);
            int mslot = -1;
            Monster* target_monster = target_player ? 0 : find_monster_at(s->world, to_x, to_y, to_z, &mslot);
            if (!target_player && !target_monster) {
                target_player = s;
                to_x = s->x; to_y = s->y; to_z = s->z;
            }
            uint16_t heal = (source_id == 3160)
                ? (uint16_t)(250 + s->level * 2)
                : (uint16_t)(100 + s->level);
            if (target_player) {
                cure_player_paralysis(target_player);
                unsigned hp = (unsigned)target_player->health + heal;
                target_player->health = (uint16_t)(hp < target_player->max_health ? hp : target_player->max_health);
                broadcast_health(target_player);
                send_stats(target_player);
                broadcast_magic_effect(s, target_player->x, target_player->y, target_player->z, EFFECT_MAGIC_ENERGY);
            } else if (target_monster) {
                unsigned hp = target_monster->health + heal;
                const MonsterDefinition* mdef = target_monster->definition ? target_monster->definition : monster_catalog_fallback();
                uint32_t max_hp = mdef ? (uint32_t)mdef->max_hit_points : 100;
                target_monster->health = (hp < max_hp ? hp : max_hp);
                broadcast_monster_health(s->world, target_monster);
                broadcast_magic_effect(s, target_monster->x, target_monster->y, target_monster->z, EFFECT_MAGIC_ENERGY);
            }
        }
        /* 2. Heavy Magic Missile (HMM - 3198) / Light Magic Missile (LMM - 3174) */
        else if (source_id == 3198 || source_id == 3174) {
            broadcast_distance_shoot(s, s->x, s->y, s->z, to_x, to_y, to_z, MISSILE_ENERGY);
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_EXPLOSION_AREA);
            uint32_t dmg = (source_id == 3198) ? (30 + (rand() % 30) + s->level / 4) : (15 + (rand() % 15));
            apply_combat_damage_at(s, to_x, to_y, to_z, dmg, now);
        }
        /* 3. Sudden Death (SD - 3155) */
        else if (source_id == 3155) {
            broadcast_distance_shoot(s, s->x, s->y, s->z, to_x, to_y, to_z, MISSILE_SUDDEN_DEATH);
            broadcast_magic_effect(s, to_x, to_y, to_z, 16); /* Mort skull effect (16+1=17) */
            uint32_t dmg = 200 + (rand() % 150) + s->level * 2;
            apply_combat_damage_at(s, to_x, to_y, to_z, dmg, now);
        }
        /* 4. Great Fireball (GFB - 3191) / Fireball (3189) */
        else if (source_id == 3191 || source_id == 3189) {
            broadcast_distance_shoot(s, s->x, s->y, s->z, to_x, to_y, to_z, MISSILE_FIRE);
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_FIRE_AREA);
            int radius = (source_id == 3191) ? 1 : 0;
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    uint32_t dmg = 40 + (rand() % 40) + s->level / 3;
                    apply_combat_damage_at(s, to_x + dx, to_y + dy, to_z, dmg, now);
                }
            }
        }
        /* 5. Explosion (3200) */
        else if (source_id == 3200) {
            broadcast_distance_shoot(s, s->x, s->y, s->z, to_x, to_y, to_z, MISSILE_ENERGY);
            broadcast_magic_effect(s, to_x, to_y, to_z, 4); /* Explosion damage (4+1=5) */
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx != 0 && dy != 0) continue;
                    uint32_t dmg = 60 + (rand() % 60) + s->level / 2;
                    apply_combat_damage_at(s, to_x + dx, to_y + dy, to_z, dmg, now);
                }
            }
        }
        /* 6. Destroy Field (3148) */
        else if (source_id == 3148) {
            int removed = 0;
            WorldMapTile tile;
            if (get_tile(s->world, to_x, to_y, to_z, &tile)) {
                for (int i = 0; i < tile.count; ++i) {
                    uint16_t tid = tile.items[i].id;
                    if ((tid >= 1487 && tid <= 1510) || (tid >= 2118 && tid <= 2135) || tid == 1497) {
                        transform_world_item(s->world, to_x, to_y, to_z, (uint8_t)i, tid, 0, now);
                        removed = 1;
                        break;
                    }
                }
            }
            if (!removed) {
                for (int fi = 0; fi < s->world->floor_count; ++fi) {
                    if (floor_item_at(&s->world->floor_items[fi], to_x, to_y, to_z)) {
                        uint16_t tid = s->world->floor_items[fi].item.type;
                        if ((tid >= 1487 && tid <= 1510) || (tid >= 2118 && tid <= 2135) || tid == 1497) {
                            floor_remove(s, fi);
                            removed = 1;
                            break;
                        }
                    }
                }
            }
            if (removed) {
                broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
                broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            } else {
                send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
                return;
            }
        }
        /* 7. Paralyze Rune (3165) */
        else if (source_id == 3165) {
            GameSession* target_player = find_player_at(s->world, to_x, to_y, to_z);
            int mslot = -1;
            Monster* target_monster = target_player ? 0 : find_monster_at(s->world, to_x, to_y, to_z, &mslot);
            if (!target_player && !target_monster) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You can only use this rune on creatures.");
                return;
            }
            if (target_player && (tile_is_protection_zone(s->world, to_x, to_y, to_z) || tile_is_protection_zone(s->world, s->x, s->y, s->z))) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You cannot attack in a protection zone.");
                return;
            }
            broadcast_distance_shoot(s, s->x, s->y, s->z, to_x, to_y, to_z, 10); /* poison missile */
            broadcast_magic_effect(s, to_x, to_y, to_z, 14); /* poison rings */
            if (target_player) {
                target_player->paralyze_until_ms = now + 20000u;
                target_player->haste_until_ms = 0;
                target_player->haste_speed_bonus = 0;
                target_player->speed = calculate_player_speed(target_player);
                broadcast_speed(target_player);
                send_icons(target_player);
                register_pvp_combat(s, target_player, now);
            } else if (target_monster) {
                const MonsterDefinition* tm_type = target_monster->definition ? target_monster->definition : monster_catalog_fallback();
                if (!tm_type || !tm_type->immune_paralyze) {
                    target_monster->paralyze_until_ms = now + 20000u;
                }
            }
        }
        /* 9. Antidote Rune (3153) */
        else if (source_id == 3153) {
            GameSession* target_player = find_player_at(s->world, to_x, to_y, to_z);
            if (!target_player) {
                target_player = s;
                to_x = s->x; to_y = s->y; to_z = s->z;
            }
            target_player->poison_ticks = 0;
            target_player->poison_damage = 0;
            cure_player_paralysis(target_player);
            send_icons(target_player);
            broadcast_magic_effect(s, target_player->x, target_player->y, target_player->z, 12);
        }
        /* 10-15. Fire/Poison/Energy Field (3188, 3172, 3164) & Bomb (3192, 3173, 3149) */
        else if (source_id == 3188 || source_id == 3172 || source_id == 3164 ||
                 source_id == 3192 || source_id == 3173 || source_id == 3149) {
            int is_bomb = (source_id == 3192 || source_id == 3173 || source_id == 3149);
            int is_fire = (source_id == 3188 || source_id == 3192);
            int is_poison = (source_id == 3172 || source_id == 3173);
            uint8_t missile = is_fire ? MISSILE_FIRE : (is_poison ? 10 : MISSILE_ENERGY);
            uint8_t fx = is_fire ? EFFECT_FIRE_AREA : (is_poison ? 14 : 11);
            uint16_t field_id = is_fire ? 2118 : (is_poison ? 2121 : 2122);
            broadcast_distance_shoot(s, s->x, s->y, s->z, to_x, to_y, to_z, missile);
            broadcast_magic_effect(s, to_x, to_y, to_z, fx);
            if (!is_bomb) {
                if (!create_ground_field(s, to_x, to_y, to_z, field_id, now)) {
                    send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
                    return;
                }
            } else {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        create_ground_field(s, to_x + dx, to_y + dy, to_z, field_id, now);
                    }
                }
            }
        }
        /* 16. Magic Wall (3180) & 17. Wild Growth (3156) */
        else if (source_id == 3180 || source_id == 3156) {
            uint16_t wall_id = (source_id == 3180) ? 2128 : 2130;
            uint8_t fx = (source_id == 3180) ? 11 : 14;
            if (tile_has_creature_at(s->world, to_x, to_y, to_z) ||
                !create_ground_field(s, to_x, to_y, to_z, wall_id, now)) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
                return;
            }
            broadcast_magic_effect(s, to_x, to_y, to_z, fx);
        }
        /* 18. Chameleon Rune (3178) */
        else if (source_id == 3178) {
            if (target_id == 0 || target_id == 99) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
                return;
            }
            s->illusion_until_ms = now + 200000u;
            s->illusion_looktype = 0;
            s->illusion_lookitem = target_id;
            broadcast_outfit(s);
            broadcast_magic_effect(s, s->x, s->y, s->z, 13);
        }
        /* 19. Convince Creature Rune (3177) */
        else if (source_id == 3177) {
            int mslot = -1;
            Monster* target_m = find_monster_at(s->world, to_x, to_y, to_z, &mslot);
            if (!target_m || target_m->master_slot != 0xFF || target_m->master_monster_slot != 0xFF) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You cannot convince this creature.");
                return;
            }
            const MonsterDefinition* mdef = target_m->definition ? target_m->definition : monster_catalog_fallback();
            if (!mdef || mdef->summon_cost == 0) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You cannot convince this creature.");
                return;
            }
            if (s->mana < mdef->summon_cost) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You do not have enough mana to convince this creature.");
                return;
            }
            int active_summons = 0;
            for (int i = 0; i < MAX_MONSTERS; ++i) {
                if (s->world->monsters[i].active && s->world->monsters[i].master_slot == s->slot) {
                    active_summons++;
                }
            }
            if (active_summons >= 2) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You cannot control more creatures.");
                return;
            }
            if (target_m->home_index != MONSTER_HOME_NONE) {
                for (int hi = 0; hi < MAX_ACTIVE_MONSTER_HOMES; ++hi) {
                    MonsterHomeRuntime* rt = &s->world->monster_homes[hi];
                    if (rt->initialized && rt->home_index == target_m->home_index) {
                        if (rt->active_monsters > 0) --rt->active_monsters;
                        if (rt->next_spawn_ms == 0) rt->next_spawn_ms = now + 30000u;
                        break;
                    }
                }
                target_m->home_index = MONSTER_HOME_NONE;
            }
            target_m->master_slot = s->slot;
            target_m->target_slot = 0xFF;
            target_m->summon_target_id = s->attack_target_id;
            s->mana = (uint16_t)(s->mana - mdef->summon_cost);
            send_stats(s);
            broadcast_magic_effect(s, to_x, to_y, to_z, 13);
        }
        else {
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
        }

        /* Decrement rune charges or consume (inventory or ground) */
        if (from_x == 0xFFFF) {
            InventoryItem* rune_item = inventory_find_mut(&s->inventory, from_x, from_y, from_z);
            if (rune_item) {
                if (rune_item->subtype > 1) {
                    rune_item->subtype--;
                } else {
                    inventory_delete_item(&s->inventory, rune_item->type, 1);
                }
                NetMsgWriter inv_w;
                out_begin(&inv_w);
                append_container_window_sync(s, &inv_w, 1);
                inventory_write_state(&s->inventory, &inv_w);
                out_send(s, &inv_w);
            }
        } else {
            GroundItemSource rsrc;
            if (resolve_ground_source(s, from_x, from_y, from_z, from_stack, source_id, &rsrc)) {
                if (rsrc.item.subtype > 1) {
                    uint8_t next_sub = (uint8_t)(rsrc.item.subtype - 1);
                    if (rsrc.floor_index >= 0) {
                        s->world->floor_items[rsrc.floor_index].item.subtype = next_sub;
                    } else if (rsrc.world_item_index >= 0) {
                        world_map_set_subtype(from_x, from_y, from_z, (uint8_t)rsrc.world_item_index, next_sub);
                    }
                    broadcast_tile_refresh(s->world, from_x, from_y, from_z, 0);
                } else {
                    remove_ground_source(s, &rsrc, from_x, from_y, from_z, 1, now);
                    broadcast_tile_refresh(s->world, from_x, from_y, from_z, 0);
                }
            }
        }
        s->next_spell_ms = now + SPELL_EXHAUSTION_MS;
        return;
    }

    /* Coordinate-bound MultiUse rules from moveuse.dat (Pickholes, Crowbar quests, etc.) */
    if (to_x != 0xFFFF &&
        execute_moveuse_coord_rules(s, to_x, to_y, to_z, source_id,
                                    MOVEUSE_TRIGGER_MULTIUSE, now)) {
        return;
    }

    /* 1. Rope (3003) */
    if (source_id == 3003) {
        WorldMapItem target;
        if (!world_item_resolve(s, to_x, to_y, to_z, target_stack, target_id,
                                0, &target) ||
            !(target.flags & WORLD_MAP_ITEM_ROPE_SPOT) || to_z == 0 ||
            !teleport_player(s, to_x, to_y + 1, to_z - 1)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        }
        return;
    }

    /* 2. Shovel (3457) */
    if (source_id == 3457) {
        uint8_t item_index;
        WorldMapItem target;
        if (!world_item_resolve(s, to_x, to_y, to_z, target_stack, target_id,
                                &item_index, &target)) {
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
            return;
        }
        uint16_t open_hole = 0;
        if (target.id == 593) open_hole = 594;
        else if (target.id == 606) open_hole = 607;
        else if (target.id == 608) open_hole = 609;
        else if (target.id == 614) open_hole = 615;

        if (open_hole) {
            transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                 target.id, open_hole, now);
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            send_text(s, MESSAGE_EVENT_DEFAULT, "You dig open the hole.");
        } else if (target.id == 616) {
            /* Desert sand digging (Ankrahmun / Darama desert) */
            transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                 target.id, 617, now);
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            uint32_t roll = world_random(s->world) % 100u;
            if (roll < 5u) {
                InventoryItem coin;
                if (inventory_make_item(3042, 1, &coin)) {
                    floor_add(s->world, to_x, to_y, to_z, coin);
                }
            } else if (roll < 15u) {
                for (int sm = 0; sm < MAX_MONSTERS; ++sm) {
                    if (!s->world->monsters[sm].active) {
                        const MonsterDefinition* scarab = monster_catalog_find_race(83);
                        if (scarab && tile_is_walkable(s->world, to_x, to_y, to_z) &&
                            !tile_has_creature(s->world, to_x, to_y, to_z)) {
                            initialize_monster_at(s->world, (uint8_t)sm, scarab,
                                                  (uint16_t)to_x, (uint16_t)to_y, (uint8_t)to_z,
                                                  MONSTER_HOME_NONE, now);
                        }
                        break;
                    }
                }
            }
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
        } else {
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        }
        return;
    }

    /* 3. Fishing Rod (3483) */
    if (source_id == 3483) {
        if (target_id >= 4620 && target_id <= 4625) {
            broadcast_magic_effect(s, to_x, to_y, to_z, 1); /* EFFECT_WATER_SPLASH */
            advance_player_skill(s, COMBAT_SKILL_FISHING, 1);
            send_text(s, MESSAGE_EVENT_DEFAULT, "There are no fish left in this spot.");
            return;
        }
        if ((target_id >= 4597 && target_id <= 4619) || target_id == 622 || (target_id >= 4664 && target_id <= 4666)) {
            broadcast_magic_effect(s, to_x, to_y, to_z, 1); /* EFFECT_WATER_SPLASH */
            if (inventory_count_item(&s->inventory, 3492) == 0) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "You need worms to fish.");
                return;
            }
            advance_player_skill(s, COMBAT_SKILL_FISHING, 1);
            int skill = s->skills[COMBAT_SKILL_FISHING];
            int catch_chance = 25 + skill;
            if (catch_chance > 85) catch_chance = 85;
            if ((rand() % 100) < catch_chance) {
                inventory_delete_item(&s->inventory, 3492, 1);
                player_give_or_drop_item(s, 3578, 1);
                NetMsgWriter inv_w;
                out_begin(&inv_w);
                append_container_window_sync(s, &inv_w, 1);
                inventory_write_state(&s->inventory, &inv_w);
                add_stats(&inv_w, s);
                out_send(s, &inv_w);
                send_text(s, MESSAGE_EVENT_DEFAULT, "You caught a fish.");

                uint16_t depleted_id = 0;
                if (target_id >= 4597 && target_id <= 4602) {
                    depleted_id = (uint16_t)(target_id + 23); /* -> 4620..4625 */
                } else if (target_id >= 4608 && target_id <= 4613) {
                    depleted_id = (uint16_t)(target_id + 12); /* -> 4620..4625 */
                }
                if (depleted_id != 0) {
                    uint8_t item_index;
                    WorldMapItem target;
                    if (world_item_resolve(s, to_x, to_y, to_z, target_stack, target_id,
                                            &item_index, &target)) {
                        transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                             target.id, depleted_id, now);
                        broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
                    }
                }
            }
            return;
        }
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }

    /* 4. Pick (3456) */
    if (source_id == 3456) {
        uint8_t item_index;
        WorldMapItem target;
        if (!world_item_resolve(s, to_x, to_y, to_z, target_stack, target_id,
                                &item_index, &target)) {
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
            return;
        }
        if (target.id == 372 || target.id == 354 || target.id == 355) {
            transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                 target.id, 394, now);
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            send_text(s, MESSAGE_EVENT_DEFAULT, "You open a hole.");
            return;
        }
        broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }

    /* 5. Scythe (3453), Sickle (3296), Machete (3308), Heavy Machete (3330) */
    if (source_id == 3453 || source_id == 3296 || source_id == 3308 || source_id == 3330) {
        uint8_t item_index;
        WorldMapItem target;
        if (!world_item_resolve(s, to_x, to_y, to_z, target_stack, target_id,
                                &item_index, &target)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
            return;
        }
        if (target.id == 3653) {
            transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                 target.id, 3651, now);
            InventoryItem wheat;
            if (inventory_make_item(3605, 1, &wheat)) {
                floor_add(s->world, to_x, to_y, to_z, wheat);
            }
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            send_text(s, MESSAGE_EVENT_DEFAULT, "You harvest some wheat.");
            return;
        }
        if (target.id == 3652) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "It's not mature yet.");
            return;
        }
        if (target.id == 3651) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "It's already cut.");
            return;
        }
        if (target.id == 2130) {
            transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                 target.id, 0, now);
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            send_text(s, MESSAGE_EVENT_DEFAULT, "You cut the spider web.");
            return;
        }
        if (target.id == 3696) {
            transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                 target.id, 3695, now);
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            return;
        }
        if (target.id == 3702) {
            transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                 target.id, 3701, now);
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            return;
        }
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }

    /* 6. Keys */
    char source_name[32];
    if (world_map_item_name(source_id, source_name, sizeof(source_name)) &&
        strstr(source_name, "key") != 0) {
        uint8_t item_index;
        WorldMapItem target;
        if (!world_item_resolve(s, to_x, to_y, to_z, target_stack, target_id,
                                &item_index, &target)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
            return;
        }
        uint16_t keydoor = world_map_keydoor_target(target.id);
        if (!keydoor && (target.flags & WORLD_MAP_ITEM_CHANGE_USE)) {
            uint16_t chg = world_map_change_target(target.id);
            if (chg) keydoor = world_map_keydoor_target(chg);
        }
        if (keydoor) {
            uint16_t key_action_id = 0;
            if (from_x == 0xFFFF) {
                const InventoryItem* tool = inventory_find(&s->inventory, from_x, from_y, from_z);
                if (tool) key_action_id = tool->action_id;
            } else {
                GroundItemSource src;
                if (resolve_ground_source(s, from_x, from_y, from_z, from_stack, source_id, &src)) {
                    key_action_id = src.item.action_id;
                }
            }

            uint16_t required_key = 0;
            world_map_get_door_info(to_x, to_y, to_z, &required_key, 0, 0);
            if (required_key == 0) {
                for (size_t km = 0; km < sizeof(g_key_door_mappings)/sizeof(g_key_door_mappings[0]); ++km) {
                    if (g_key_door_mappings[km].x == to_x &&
                        g_key_door_mappings[km].y == to_y &&
                        g_key_door_mappings[km].z == to_z) {
                        required_key = g_key_door_mappings[km].key_number;
                        break;
                    }
                }
            }

            if (required_key != 0 && key_action_id != required_key) {
                send_text(s, MESSAGE_EVENT_DEFAULT, "The key does not match.");
                return;
            }

            if (!(target.flags & WORLD_MAP_ITEM_CHANGE_USE)) {
                uint16_t unlocked = world_map_change_target(keydoor);
                if (!unlocked) unlocked = keydoor;
                transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                     target.id, unlocked, now);
                broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
                send_text(s, MESSAGE_EVENT_DEFAULT, "The door unlocks.");
                return;
            }
            if (target.flags & WORLD_MAP_ITEM_CHANGE_USE) {
                transform_world_item(s->world, to_x, to_y, to_z, item_index,
                                     target.id, keydoor, now);
                broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
                send_text(s, MESSAGE_EVENT_DEFAULT, "The door locks.");
                return;
            }
        }
    }

    /* 4b. Helmet of the Ancients (3229) + Small Ruby (3030) / Soul Ruby (3233) -> Full HotA (3230) */
    if ((source_id == 3229 && (target_id == 3030 || target_id == 3233)) ||
        ((source_id == 3030 || source_id == 3233) && target_id == 3229)) {
        uint16_t ruby_id = (source_id == 3229) ? target_id : source_id;
        int ruby_removed = 0;
        if (inventory_count_item(&s->inventory, ruby_id) >= 1) {
            ruby_removed = inventory_delete_item(&s->inventory, ruby_id, 1);
        } else {
            uint16_t rx = (source_id == 3229) ? to_x : from_x;
            uint16_t ry = (source_id == 3229) ? to_y : from_y;
            uint8_t rz = (source_id == 3229) ? to_z : from_z;
            uint8_t rstack = (source_id == 3229) ? target_stack : from_stack;
            GroundItemSource rsrc;
            if (rx != 0xFFFF && resolve_ground_source(s, rx, ry, rz, rstack, ruby_id, &rsrc)) {
                remove_ground_source(s, &rsrc, rx, ry, rz, 1, now);
                broadcast_tile_refresh(s->world, rx, ry, rz, 0);
                ruby_removed = 1;
            }
        }
        if (ruby_removed) {
            int helm_transformed = 0;
            uint16_t hx = (source_id == 3229) ? from_x : to_x;
            uint16_t hy = (source_id == 3229) ? from_y : to_y;
            uint8_t hz = (source_id == 3229) ? from_z : to_z;
            uint8_t hstack = (source_id == 3229) ? from_stack : target_stack;
            if (hx == 0xFFFF) {
                InventoryItem* h_item = inventory_find_mut(&s->inventory, hx, hy, hz);
                if (h_item && h_item->type == 3229) {
                    h_item->type = 3230;
                    h_item->subtype = 0;
                    helm_transformed = 1;
                }
            }
            if (!helm_transformed && inventory_count_item(&s->inventory, 3229) >= 1) {
                if (inventory_delete_item(&s->inventory, 3229, 1)) {
                    player_give_or_drop_item(s, 3230, 1);
                    helm_transformed = 1;
                }
            }
            if (!helm_transformed && hx != 0xFFFF) {
                GroundItemSource hsrc;
                if (resolve_ground_source(s, hx, hy, hz, hstack, 3229, &hsrc)) {
                    remove_ground_source(s, &hsrc, hx, hy, hz, 1, now);
                    InventoryItem full_hota;
                    if (inventory_make_item(3230, 0, &full_hota)) {
                        floor_add(s->world, hx, hy, hz, full_hota);
                    }
                    broadcast_tile_refresh(s->world, hx, hy, hz, 0);
                    helm_transformed = 1;
                }
            }
            broadcast_magic_effect(s, s->x, s->y, s->z, 13);
            NetMsgWriter inv_w;
            out_begin(&inv_w);
            append_container_window_sync(s, &inv_w, 1);
            inventory_write_state(&s->inventory, &inv_w);
            add_stats(&inv_w, s);
            out_send(s, &inv_w);
            return;
        }
    }

    /* 5. Bunch of wheat (3605) on Millstone (1943..1946) -> Flour (3603) */
    if (source_id == 3605 && (target_id >= 1943 && target_id <= 1946)) {
        if (from_x == 0xFFFF) {
            InventoryItem* src_item = inventory_find_mut(&s->inventory, from_x, from_y, from_z);
            if (src_item) {
                if (src_item->subtype > 1) {
                    src_item->subtype--;
                    player_give_or_drop_item(s, 3603, 1);
                } else {
                    src_item->type = 3603;
                    src_item->subtype = 1;
                }
                NetMsgWriter inv_w;
                out_begin(&inv_w);
                append_container_window_sync(s, &inv_w, 1);
                inventory_write_state(&s->inventory, &inv_w);
                out_send(s, &inv_w);
            }
        } else {
            GroundItemSource src;
            if (resolve_ground_source(s, from_x, from_y, from_z, from_stack, source_id, &src)) {
                remove_ground_source(s, &src, from_x, from_y, from_z, 1, now);
                InventoryItem flour;
                if (inventory_make_item(3603, 1, &flour)) {
                    floor_add(s->world, to_x, to_y, to_z, flour);
                }
            }
        }
        broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
        broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
        send_text(s, MESSAGE_EVENT_DEFAULT, "You grind the wheat into flour.");
        return;
    }

    /* 6. Flour (3603) on water source or water container -> Dough (3604) */
    if (source_id == 3603) {
        int is_water_target = 0;
        uint8_t src_liquid = world_map_source_liquid_type(target_id);
        if (src_liquid == 1) {
            is_water_target = 1;
        } else if (is_liquid_container(target_id)) {
            if (to_x == 0xFFFF) {
                InventoryItem* dst = inventory_find_mut(&s->inventory, to_x, to_y, to_z);
                if (dst && dst->subtype == 1) {
                    is_water_target = 1;
                    dst->subtype = 0;
                    NetMsgWriter inv_w;
                    out_begin(&inv_w);
                    append_container_window_sync(s, &inv_w, 1);
                    inventory_write_state(&s->inventory, &inv_w);
                    out_send(s, &inv_w);
                }
            } else {
                GroundItemSource dst_src;
                if (resolve_ground_source(s, to_x, to_y, to_z, target_stack, target_id, &dst_src)) {
                    if (dst_src.item.subtype == 1) {
                        is_water_target = 1;
                        if (dst_src.floor_index >= 0) {
                            s->world->floor_items[dst_src.floor_index].item.subtype = 0;
                        } else if (dst_src.world_item_index >= 0) {
                            world_map_set_subtype(to_x, to_y, to_z, (uint8_t)dst_src.world_item_index, 0);
                        }
                        broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
                    }
                }
            }
        }
        if (is_water_target) {
            if (from_x == 0xFFFF) {
                InventoryItem* src_item = inventory_find_mut(&s->inventory, from_x, from_y, from_z);
                if (src_item) {
                    if (src_item->subtype > 1) {
                        src_item->subtype--;
                        player_give_or_drop_item(s, 3604, 1);
                    } else {
                        src_item->type = 3604;
                        src_item->subtype = 1;
                    }
                    NetMsgWriter inv_w;
                    out_begin(&inv_w);
                    append_container_window_sync(s, &inv_w, 1);
                    inventory_write_state(&s->inventory, &inv_w);
                    out_send(s, &inv_w);
                }
            } else {
                GroundItemSource src;
                if (resolve_ground_source(s, from_x, from_y, from_z, from_stack, source_id, &src)) {
                    remove_ground_source(s, &src, from_x, from_y, from_z, 1, now);
                    InventoryItem dough;
                    if (inventory_make_item(3604, 1, &dough)) {
                        floor_add(s->world, to_x, to_y, to_z, dough);
                    }
                }
            }
            int eff_x = (to_x == 0xFFFF) ? s->x : to_x;
            int eff_y = (to_x == 0xFFFF) ? s->y : to_y;
            int eff_z = (to_x == 0xFFFF) ? s->z : to_z;
            broadcast_magic_effect(s, eff_x, eff_y, eff_z, EFFECT_PUFF);
            if (to_x != 0xFFFF) {
                broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            }
            send_text(s, MESSAGE_EVENT_DEFAULT, "You make dough.");
            return;
        }
    }

    /* 7. Dough (3604) on Oven (2535..2541, 3510) -> Bread (3600) */
    if (source_id == 3604 && ((target_id >= 2535 && target_id <= 2541) || target_id == 3510)) {
        if (from_x == 0xFFFF) {
            InventoryItem* src_item = inventory_find_mut(&s->inventory, from_x, from_y, from_z);
            if (src_item) {
                if (src_item->subtype > 1) {
                    src_item->subtype--;
                    player_give_or_drop_item(s, 3600, 1);
                } else {
                    src_item->type = 3600;
                    src_item->subtype = 1;
                }
                NetMsgWriter inv_w;
                out_begin(&inv_w);
                append_container_window_sync(s, &inv_w, 1);
                inventory_write_state(&s->inventory, &inv_w);
                out_send(s, &inv_w);
            }
        } else {
            GroundItemSource src;
            if (resolve_ground_source(s, from_x, from_y, from_z, from_stack, source_id, &src)) {
                remove_ground_source(s, &src, from_x, from_y, from_z, 1, now);
                InventoryItem bread;
                if (inventory_make_item(3600, 1, &bread)) {
                    floor_add(s->world, to_x, to_y, to_z, bread);
                }
            }
        }
        broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
        broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
        send_text(s, MESSAGE_EVENT_DEFAULT, "You bake the dough into bread.");
        return;
    }

    /* 8. Liquid containers */
    if (is_liquid_container(source_id)) {
        InventoryItem* src_inv = (from_x == 0xFFFF)
            ? inventory_find_mut(&s->inventory, from_x, from_y, from_z) : 0;
        GroundItemSource src_ground;
        int has_src_ground = (from_x != 0xFFFF) &&
            resolve_ground_source(s, from_x, from_y, from_z, from_stack, source_id, &src_ground);
        uint8_t src_fluid = src_inv ? src_inv->subtype : (has_src_ground ? src_ground.item.subtype : 0);

        InventoryItem* dst_inv = (to_x == 0xFFFF)
            ? inventory_find_mut(&s->inventory, to_x, to_y, to_z) : 0;
        GroundItemSource dst_ground;
        int has_dst_ground = (to_x != 0xFFFF) &&
            resolve_ground_source(s, to_x, to_y, to_z, target_stack, target_id, &dst_ground);
        uint8_t dst_fluid = dst_inv ? dst_inv->subtype : (has_dst_ground ? dst_ground.item.subtype : 0);

        if (src_fluid == 0) {
            /* Source container is empty: try to fill it */
            uint8_t fill_liquid = world_map_source_liquid_type(target_id);
            if (fill_liquid == 0 && is_liquid_pool(target_id)) {
                fill_liquid = liquid_pool_type(target_id);
                if (has_dst_ground) {
                    if (dst_ground.floor_index >= 0) {
                        floor_remove(s, dst_ground.floor_index);
                    } else if (dst_ground.world_item_index >= 0) {
                        world_map_remove_item(to_x, to_y, to_z, (uint8_t)dst_ground.world_item_index);
                    }
                    broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
                }
            } else if (fill_liquid == 0 && is_liquid_container(target_id) && dst_fluid > 0) {
                fill_liquid = dst_fluid;
                if (dst_inv) {
                    dst_inv->subtype = 0;
                    NetMsgWriter inv_w;
                    out_begin(&inv_w);
                    append_container_window_sync(s, &inv_w, 1);
                    inventory_write_state(&s->inventory, &inv_w);
                    out_send(s, &inv_w);
                } else if (has_dst_ground) {
                    if (dst_ground.floor_index >= 0) {
                        s->world->floor_items[dst_ground.floor_index].item.subtype = 0;
                    } else if (dst_ground.world_item_index >= 0) {
                        world_map_set_subtype(to_x, to_y, to_z, (uint8_t)dst_ground.world_item_index, 0);
                    }
                    broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
                }
            }

            if (fill_liquid > 0) {
                if (src_inv) {
                    src_inv->subtype = fill_liquid;
                    NetMsgWriter inv_w;
                    out_begin(&inv_w);
                    append_container_window_sync(s, &inv_w, 1);
                    inventory_write_state(&s->inventory, &inv_w);
                    out_send(s, &inv_w);
                } else if (has_src_ground) {
                    if (src_ground.floor_index >= 0) {
                        s->world->floor_items[src_ground.floor_index].item.subtype = fill_liquid;
                    } else if (src_ground.world_item_index >= 0) {
                        world_map_set_subtype(from_x, from_y, from_z, (uint8_t)src_ground.world_item_index, fill_liquid);
                    }
                    broadcast_tile_refresh(s->world, from_x, from_y, from_z, 0);
                }
                broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
                send_text(s, MESSAGE_EVENT_DEFAULT, "You fill the container.");
                return;
            } else {
                send_text(s, MESSAGE_EVENT_DEFAULT, "It is empty.");
                return;
            }
        } else {
            /* Source container has liquid: pour it */
            if (is_liquid_container(target_id) && dst_fluid == 0) {
                if (dst_inv) {
                    dst_inv->subtype = src_fluid;
                    NetMsgWriter inv_w;
                    out_begin(&inv_w);
                    append_container_window_sync(s, &inv_w, 1);
                    inventory_write_state(&s->inventory, &inv_w);
                    out_send(s, &inv_w);
                } else if (has_dst_ground) {
                    if (dst_ground.floor_index >= 0) {
                        s->world->floor_items[dst_ground.floor_index].item.subtype = src_fluid;
                    } else if (dst_ground.world_item_index >= 0) {
                        world_map_set_subtype(to_x, to_y, to_z, (uint8_t)dst_ground.world_item_index, src_fluid);
                    }
                    broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
                }

                if (src_inv) {
                    src_inv->subtype = 0;
                    NetMsgWriter inv_w;
                    out_begin(&inv_w);
                    append_container_window_sync(s, &inv_w, 1);
                    inventory_write_state(&s->inventory, &inv_w);
                    out_send(s, &inv_w);
                } else if (has_src_ground) {
                    if (src_ground.floor_index >= 0) {
                        s->world->floor_items[src_ground.floor_index].item.subtype = 0;
                    } else if (src_ground.world_item_index >= 0) {
                        world_map_set_subtype(from_x, from_y, from_z, (uint8_t)src_ground.world_item_index, 0);
                    }
                    broadcast_tile_refresh(s->world, from_x, from_y, from_z, 0);
                }
                broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
                send_text(s, MESSAGE_EVENT_DEFAULT, "You transfer the liquid.");
                return;
            }

            /* Check if poured on fire field (2118..2120, 1487..1496) */
            int is_fire = (target_id >= 2118 && target_id <= 2120) || (target_id >= 1487 && target_id <= 1496);
            if (is_fire && src_fluid == 1 /* water */) {
                if (has_dst_ground) {
                    if (dst_ground.floor_index >= 0) {
                        floor_remove(s, dst_ground.floor_index);
                    } else if (dst_ground.world_item_index >= 0) {
                        world_map_remove_item(to_x, to_y, to_z, (uint8_t)dst_ground.world_item_index);
                    }
                }
                if (src_inv) {
                    src_inv->subtype = 0;
                    NetMsgWriter inv_w;
                    out_begin(&inv_w);
                    append_container_window_sync(s, &inv_w, 1);
                    inventory_write_state(&s->inventory, &inv_w);
                    out_send(s, &inv_w);
                } else if (has_src_ground) {
                    if (src_ground.floor_index >= 0) {
                        s->world->floor_items[src_ground.floor_index].item.subtype = 0;
                    } else if (src_ground.world_item_index >= 0) {
                        world_map_set_subtype(from_x, from_y, from_z, (uint8_t)src_ground.world_item_index, 0);
                    }
                    broadcast_tile_refresh(s->world, from_x, from_y, from_z, 0);
                }
                broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
                broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
                send_text(s, MESSAGE_EVENT_DEFAULT, "You extinguish the fire.");
                return;
            }

            /* Pour out onto ground */
            if (src_inv) {
                src_inv->subtype = 0;
                NetMsgWriter inv_w;
                out_begin(&inv_w);
                append_container_window_sync(s, &inv_w, 1);
                inventory_write_state(&s->inventory, &inv_w);
                out_send(s, &inv_w);
            } else if (has_src_ground) {
                if (src_ground.floor_index >= 0) {
                    s->world->floor_items[src_ground.floor_index].item.subtype = 0;
                } else if (src_ground.world_item_index >= 0) {
                    world_map_set_subtype(from_x, from_y, from_z, (uint8_t)src_ground.world_item_index, 0);
                }
                broadcast_tile_refresh(s->world, from_x, from_y, from_z, 0);
            }
            uint16_t pool_id = 0;
            if (src_fluid == 1) pool_id = 2891;      /* small water pool */
            else if (src_fluid == 5) pool_id = 2888; /* small blood pool */
            else if (src_fluid == 6) pool_id = 2897; /* small slime pool */
            if (pool_id != 0) {
                InventoryItem pool_item;
                if (inventory_make_item(pool_id, 1, &pool_item)) {
                    floor_add(s->world, to_x, to_y, to_z, pool_item);
                }
            }
            broadcast_magic_effect(s, to_x, to_y, to_z, EFFECT_PUFF);
            broadcast_tile_refresh(s->world, to_x, to_y, to_z, 0);
            send_text(s, MESSAGE_EVENT_DEFAULT, "You pour out the liquid.");
            return;
        }
    }

    send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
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
    uint16_t sprite_id = 0;
    uint8_t stackpos = 0xFF;
    if (r->len - r->pos >= 3) {
        sprite_id = nmr_u16(r);
        stackpos = nmr_u8(r);
    }

    sync_container_windows(s, 0);
    if (!s->active || !s->logged_in) {
        return;
    }

    const InventoryItem* item = inventory_find(&s->inventory, x, y, z);
    if (item) {
        char text[256];
        inventory_look_text(item, text, sizeof(text));
        if (item->action_id > 0) {
            const char* itxt = item_text_get(item->action_id);
            if (itxt && itxt[0]) {
                size_t len = strlen(text);
                snprintf(text + len, sizeof(text) - len, "\nYou read: %s", itxt);
            }
        }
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

        const TileThing* thing = &things[count - 1];
        if (sprite_id == 99) {
            if (stackpos < count &&
                (things[stackpos].kind == TILE_THING_PLAYER ||
                 things[stackpos].kind == TILE_THING_MONSTER ||
                 things[stackpos].kind == TILE_THING_NPC)) {
                thing = &things[stackpos];
            } else {
                for (int i = count - 1; i >= 0; --i) {
                    if (things[i].kind == TILE_THING_PLAYER ||
                        things[i].kind == TILE_THING_MONSTER ||
                        things[i].kind == TILE_THING_NPC) {
                        thing = &things[i];
                        break;
                    }
                }
            }
        } else if (stackpos < count) {
            thing = &things[stackpos];
        }
        char text[1400];
        if (thing->kind == TILE_THING_PLAYER) {
            const GameSession* subject = &s->world->sessions[thing->index];
            const char* voc_str = "no vocation";
            switch (subject->vocation) {
            case 1:  voc_str = "a knight"; break;
            case 2:  voc_str = "a paladin"; break;
            case 3:  voc_str = "a sorcerer"; break;
            case 4:  voc_str = "a druid"; break;
            case 11: voc_str = "an elite knight"; break;
            case 12: voc_str = "a royal paladin"; break;
            case 13: voc_str = "a master sorcerer"; break;
            case 14: voc_str = "an elder druid"; break;
            default: break;
            }
            int female = subject->looktype >= 136 && subject->looktype <= 142;
            const char* subj_pronoun = (subject == s) ? "You are" :
                (female ? "She is" : "He is");
            /* 7.7: "He is a knight." but "He has no vocation." */
            const char* voc_phrase_subject = subj_pronoun;
            if (subject->vocation == 0) {
                voc_phrase_subject = (subject == s) ? "You have" :
                    (female ? "She has" : "He has");
            }
            if (subject == s) {
                snprintf(text, sizeof(text), "You see yourself (Level %u). %s %s.",
                         (unsigned)subject->level, voc_phrase_subject, voc_str);
            } else {
                snprintf(text, sizeof(text), "You see %s (Level %u). %s %s.",
                         subject->name, (unsigned)subject->level, voc_phrase_subject, voc_str);
            }
            if (subject->guild_name[0] != 0) {
                size_t cur_len = strlen(text);
                const char* rank_str = subject->guild_rank[0] ? subject->guild_rank : "Member";
                if (subject->guild_nick[0] != 0) {
                    snprintf(text + cur_len, sizeof(text) - cur_len,
                             " %s %s of the %s (%s).",
                             subj_pronoun, rank_str, subject->guild_name, subject->guild_nick);
                } else {
                    snprintf(text + cur_len, sizeof(text) - cur_len,
                             " %s %s of the %s.",
                             subj_pronoun, rank_str, subject->guild_name);
                }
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
            const InventoryItem* fi = &s->world->floor_items[thing->index].item;
            inventory_look_text(fi, text, sizeof(text));
            if (fi->action_id > 0) {
                const char* itxt = item_text_get(fi->action_id);
                if (itxt && itxt[0]) {
                    size_t len = strlen(text);
                    snprintf(text + len, sizeof(text) - len, "\nYou read: %s", itxt);
                }
            }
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
        int door_idx = -1;
        House* h = house_find_by_door(x, y, z, &door_idx);
        if (h) {
            size_t used = strlen(text);
            if (h->owner[0]) {
                snprintf(text + used, sizeof(text) - used, "\nIt belongs to house '%s'. %s owns this house.", h->name, h->owner);
            } else {
                snprintf(text + used, sizeof(text) - used, "\nIt belongs to house '%s'. Nobody owns this house. It costs %u gold.", h->name, (unsigned)h->price);
            }
        }
        text[sizeof(text) - 1] = 0;
        send_text(s, MESSAGE_INFO_DESCR, text);
    }
}

static void apply_edited_text(GameSession* s, uint32_t window_id, const char* text);

static void handle_edit_text(GameSession* s, NetMsgReader* r)
{
    uint32_t window_id = nmr_u32(r);
    char text[MAX_DOOR_TEXT_LEN * 2];
    nmr_string(r, text, sizeof(text));
    if (r->error || !s || !s->active || !s->logged_in) return;
    apply_edited_text(s, window_id, text);
}

/* 0x8A answers a 0x97 house list window. */
static void handle_edit_list(GameSession* s, NetMsgReader* r)
{
    nmr_u8(r);                              /* list type, echoed */
    uint32_t window_id = nmr_u32(r);
    char text[MAX_DOOR_TEXT_LEN * 2];
    nmr_string(r, text, sizeof(text));
    if (r->error || !s || !s->active || !s->logged_in) return;
    apply_edited_text(s, window_id, text);
}

static void apply_edited_text(GameSession* s, uint32_t window_id, const char* text)
{
    if (s->active_text_window_id == 0 || s->active_text_window_id != window_id) {
        return;
    }

    if (s->text_window_list_type == 4 && s->text_window_item_action_id > 0) {
        item_text_update(s->text_window_item_action_id, text);
        send_text(s, MESSAGE_EVENT_DEFAULT, "You have written on the document.");
        s->active_text_window_id = 0;
        s->text_window_item_action_id = 0;
        return;
    }

    House* h = house_find_by_id(s->text_window_house_id);
    if (h) {
        if (s->text_window_list_type == 1) {
            if (house_is_owner(h, s->name) || house_is_subowner(h, s->name)) {
                house_set_guests_string(h, text);
                send_text(s, MESSAGE_EVENT_DEFAULT, "House guest list updated.");
            }
        } else if (s->text_window_list_type == 2) {
            if (house_is_owner(h, s->name)) {
                house_set_subowners_string(h, text);
                send_text(s, MESSAGE_EVENT_DEFAULT, "House subowner list updated.");
            }
        } else if (s->text_window_list_type == 3) {
            if (house_is_owner(h, s->name) || house_is_subowner(h, s->name)) {
                house_set_door_string(h, s->text_window_door_idx, text);
                send_text(s, MESSAGE_EVENT_DEFAULT, "House door permissions updated.");
            }
        }
    }

    s->active_text_window_id = 0;
}

/* ---- player-to-player trade ----------------------------------------------- */

static void cancel_trade(GameSession* s)
{
    if (!s || s->trade_partner_slot == 0xFF) {
        return;
    }
    uint8_t partner_slot = s->trade_partner_slot;
    s->trade_partner_slot = 0xFF;
    s->trade_state = 0;
    s->trade_count = 0;

    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_TRADE_CLOSE);
    out_send(s, &w);

    if (partner_slot < s->world->session_count) {
        GameSession* partner = &s->world->sessions[partner_slot];
        if (partner->active && partner->logged_in && partner->trade_partner_slot == s->slot) {
            partner->trade_partner_slot = 0xFF;
            partner->trade_state = 0;
            partner->trade_count = 0;
            NetMsgWriter pw;
            out_begin(&pw);
            nmw_u8(&pw, SERVER_TRADE_CLOSE);
            out_send(partner, &pw);
        }
    }
}

static void handle_trade_request(GameSession* s, NetMsgReader* r)
{
    uint16_t x = nmr_u16(r);
    uint16_t y = nmr_u16(r);
    uint8_t z = nmr_u8(r);
    uint16_t sprite_id = nmr_u16(r);
    uint8_t stackpos = nmr_u8(r);
    uint32_t target_id = nmr_u32(r);
    if (r->error) {
        return;
    }

    GameSession* partner = NULL;
    int i;
    for (i = 0; i < s->world->session_count; ++i) {
        GameSession* p = &s->world->sessions[i];
        if (p->active && p->logged_in && !p->dead && p->creature_id == target_id) {
            partner = p;
            break;
        }
    }
    if (!partner || partner == s) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You cannot trade with this person.");
        return;
    }

    int dx = s->x > partner->x ? s->x - partner->x : partner->x - s->x;
    int dy = s->y > partner->y ? s->y - partner->y : partner->y - s->y;
    if (s->z != partner->z || dx > 3 || dy > 3) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You are too far away.");
        return;
    }
    if (partner->trade_partner_slot != 0xFF && partner->trade_partner_slot != s->slot) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "This player is already trading.");
        return;
    }

    const InventoryItem* item = NULL;
    if (x == 0xFFFF) {
        item = inventory_find(&s->inventory, x, y, z);
    }
    if (!item || inventory_client_id(item) != sprite_id) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }
    if (is_depot_chest(item->type)) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You cannot trade this item.");
        return;
    }

    s->trade_partner_slot = partner->slot;
    s->trade_state = 1;
    s->trade_item = *item;
    s->trade_from_x = x;
    s->trade_from_y = y;
    s->trade_from_z = z;
    s->trade_from_stackpos = stackpos;
    s->trade_count = 1;

    partner->trade_partner_slot = s->slot;
    if (partner->trade_state == 2) {
        partner->trade_state = 1;
    }

    NetMsgWriter ws;
    out_begin(&ws);
    nmw_u8(&ws, SERVER_TRADE_OWN);
    nmw_string(&ws, partner->name);
    nmw_u8(&ws, 1);
    inventory_write_item(&ws, &s->trade_item);
    out_send(s, &ws);

    NetMsgWriter wp;
    out_begin(&wp);
    nmw_u8(&wp, SERVER_TRADE_COUNTERPART);
    nmw_string(&wp, s->name);
    nmw_u8(&wp, 1);
    inventory_write_item(&wp, &s->trade_item);
    out_send(partner, &wp);

    if (partner->trade_count > 0) {
        NetMsgWriter wsp;
        out_begin(&wsp);
        nmw_u8(&wsp, SERVER_TRADE_COUNTERPART);
        nmw_string(&wsp, partner->name);
        nmw_u8(&wsp, 1);
        inventory_write_item(&wsp, &partner->trade_item);
        out_send(s, &wsp);

        NetMsgWriter wpp;
        out_begin(&wpp);
        nmw_u8(&wpp, SERVER_TRADE_OWN);
        nmw_string(&wpp, s->name);
        nmw_u8(&wpp, 1);
        inventory_write_item(&wpp, &partner->trade_item);
        out_send(partner, &wpp);
    }
}

static void handle_trade_look(GameSession* s, NetMsgReader* r)
{
    uint8_t counterpart = nmr_u8(r);
    uint8_t index = nmr_u8(r);
    (void)index;
    if (r->error || s->trade_partner_slot >= s->world->session_count) {
        return;
    }
    GameSession* partner = &s->world->sessions[s->trade_partner_slot];
    const InventoryItem* item = NULL;
    if (counterpart == 0) {
        if (s->trade_count > 0) {
            item = &s->trade_item;
        }
    } else {
        if (partner->active && partner->logged_in && partner->trade_count > 0) {
            item = &partner->trade_item;
        }
    }
    if (item) {
        char text[128];
        inventory_look_text(item, text, sizeof(text));
        send_text(s, MESSAGE_INFO_DESCR, text);
    }
}

static void handle_trade_accept(GameSession* s)
{
    if (s->trade_partner_slot >= s->world->session_count) {
        return;
    }
    GameSession* partner = &s->world->sessions[s->trade_partner_slot];
    if (!partner->active || !partner->logged_in || partner->dead || partner->trade_partner_slot != s->slot) {
        cancel_trade(s);
        return;
    }

    s->trade_state = 2;

    if (partner->trade_state == 2) {
        int dx = s->x > partner->x ? s->x - partner->x : partner->x - s->x;
        int dy = s->y > partner->y ? s->y - partner->y : partner->y - s->y;
        if (s->z != partner->z || dx > 3 || dy > 3) {
            cancel_trade(s);
            return;
        }

        if (s->trade_count > 0) {
            const InventoryItem* cur_s = inventory_find(&s->inventory, s->trade_from_x, s->trade_from_y, s->trade_from_z);
            if (!cur_s || cur_s->type != s->trade_item.type) {
                cancel_trade(s);
                return;
            }
        }
        if (partner->trade_count > 0) {
            const InventoryItem* cur_p = inventory_find(&partner->inventory, partner->trade_from_x, partner->trade_from_y, partner->trade_from_z);
            if (!cur_p || cur_p->type != partner->trade_item.type) {
                cancel_trade(s);
                return;
            }
        }

        InventoryItem taken_s;
        memset(&taken_s, 0, sizeof(taken_s));
        InventoryItem taken_p;
        memset(&taken_p, 0, sizeof(taken_p));

        if (s->trade_count > 0) {
            NetMsgWriter w;
            inventory_take(&s->inventory, &w, s->trade_from_x, s->trade_from_y, s->trade_from_z,
                           s->trade_item.type, s->trade_item.subtype ? s->trade_item.subtype : 1, &taken_s);
        }
        if (partner->trade_count > 0) {
            NetMsgWriter w;
            inventory_take(&partner->inventory, &w, partner->trade_from_x, partner->trade_from_y, partner->trade_from_z,
                           partner->trade_item.type, partner->trade_item.subtype ? partner->trade_item.subtype : 1, &taken_p);
        }

        if (partner->trade_count > 0) {
            if (!inventory_give_item(&s->inventory, taken_p)) {
                floor_add(s->world, s->x, s->y, s->z, taken_p);
            }
        }
        if (s->trade_count > 0) {
            if (!inventory_give_item(&partner->inventory, taken_s)) {
                floor_add(partner->world, partner->x, partner->y, partner->z, taken_s);
            }
        }

        s->trade_partner_slot = 0xFF;
        s->trade_state = 0;
        s->trade_count = 0;

        partner->trade_partner_slot = 0xFF;
        partner->trade_state = 0;
        partner->trade_count = 0;

        NetMsgWriter ws;
        out_begin(&ws);
        append_container_window_sync(s, &ws, 1);
        inventory_write_state(&s->inventory, &ws);
        add_stats(&ws, s);
        nmw_u8(&ws, SERVER_TRADE_CLOSE);
        out_send(s, &ws);
        send_text(s, MESSAGE_EVENT_DEFAULT, "Trade acknowledged.");

        NetMsgWriter wp;
        out_begin(&wp);
        append_container_window_sync(partner, &wp, 1);
        inventory_write_state(&partner->inventory, &wp);
        add_stats(&wp, partner);
        nmw_u8(&wp, SERVER_TRADE_CLOSE);
        out_send(partner, &wp);
        send_text(partner, MESSAGE_EVENT_DEFAULT, "Trade acknowledged.");
    }
}

static void handle_trade_cancel(GameSession* s)
{
    cancel_trade(s);
}

/* ---- chat channels & private messaging ------------------------------------ */

static const char* public_channel_name(const GameSession* s, uint16_t id)
{
    switch (id) {
    case CHANNEL_GUILD:     return s->guild_name[0] ? s->guild_name : 0;
    case CHANNEL_GAME_CHAT: return "Game-Chat";
    case CHANNEL_TRADE:     return "Trade";
    case CHANNEL_RL_CHAT:   return "RL-Chat";
    case CHANNEL_HELP:      return "Help";
    default:                return 0;   /* GM, tutor and report channels */
    }
}

static GameSession* private_channel_owner(GameWorld* world, uint16_t id)
{
    if (id < CHANNEL_FIRST_PRIVATE ||
        id - CHANNEL_FIRST_PRIVATE >= world->session_count) {
        return 0;
    }
    GameSession* owner = &world->sessions[id - CHANNEL_FIRST_PRIVATE];
    if (!owner->active || !owner->logged_in || !owner->owns_private_channel) {
        return 0;
    }
    return owner;
}

static void private_channel_name(const GameSession* owner, char* out, size_t cap)
{
    snprintf(out, cap, "%s's Channel", owner->name);
}

/* CipSoft ChannelAvailable(): may this player see/join channel id? */
static int channel_available(GameSession* s, uint16_t id, char* name, size_t cap)
{
    if (id < CHANNEL_FIRST_PRIVATE) {
        const char* public_name = public_channel_name(s, id);
        if (!public_name) {
            return 0;
        }
        snprintf(name, cap, "%s", public_name);
        return 1;
    }
    GameSession* owner = private_channel_owner(s->world, id);
    if (!owner || (owner != s &&
                   !(owner->private_invited_mask & ((uint64_t)1 << s->slot)))) {
        return 0;
    }
    private_channel_name(owner, name, cap);
    return 1;
}

static int channel_joined(const GameSession* s, uint16_t id)
{
    if (id < CHANNEL_FIRST_PRIVATE) {
        return (s->joined_channels_mask >> id) & 1;
    }
    unsigned owner_slot = id - CHANNEL_FIRST_PRIVATE;
    if (owner_slot == s->slot) {
        return s->owns_private_channel;
    }
    return owner_slot < 64 && ((s->private_joined_mask >> owner_slot) & 1);
}

static void send_close_channel(GameSession* s, uint16_t id)
{
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_CLOSE_CHANNEL);
    nmw_u16(&w, id);
    out_send(s, &w);
}

static void close_private_channel(GameSession* owner)
{
    if (!owner->owns_private_channel) {
        return;
    }
    uint16_t id = (uint16_t)(CHANNEL_FIRST_PRIVATE + owner->slot);
    uint64_t bit = (uint64_t)1 << owner->slot;
    for (int i = 0; i < owner->world->session_count; ++i) {
        GameSession* member = &owner->world->sessions[i];
        if (member != owner && (member->private_joined_mask & bit)) {
            member->private_joined_mask &= ~bit;
            if (member->active && member->logged_in) {
                send_close_channel(member, id);
            }
        }
    }
    owner->owns_private_channel = 0;
    owner->private_invited_mask = 0;
}

/* Drop every channel membership of a player leaving the world. */
static void leave_all_channels(GameSession* s)
{
    close_private_channel(s);
    uint64_t bit = (uint64_t)1 << s->slot;
    for (int i = 0; i < s->world->session_count; ++i) {
        GameSession* other = &s->world->sessions[i];
        other->private_invited_mask &= ~bit;
    }
    s->joined_channels_mask = 0;
    s->private_joined_mask = 0;
}

/* 0x97 -> 0xAB: CipSoft SendChannels() lists "Private Chat Channel" (0xFFFF)
 * first when the player may open one, then every available channel. */
static void handle_channels_request(GameSession* s)
{
    char names[CHANNEL_FIRST_PRIVATE + MAX_GAME_SESSIONS][48];
    uint16_t ids[CHANNEL_FIRST_PRIVATE + MAX_GAME_SESSIONS];
    int count = 0;
    for (uint16_t id = 0; id < CHANNEL_FIRST_PRIVATE + s->world->session_count; ++id) {
        if (channel_available(s, id, names[count], sizeof(names[count]))) {
            ids[count++] = id;
        }
    }
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_CHANNELS_LIST);
    nmw_u8(&w, (uint8_t)(count + (s->owns_private_channel ? 0 : 1)));
    if (!s->owns_private_channel) {
        nmw_u16(&w, CHANNEL_CREATE_PRIVATE);
        nmw_string(&w, "Private Chat Channel");
    }
    for (int i = 0; i < count; ++i) {
        nmw_u16(&w, ids[i]);
        nmw_string(&w, names[i]);
    }
    out_send(s, &w);
}

static void handle_open_channel(GameSession* s, NetMsgReader* r)
{
    uint16_t channel_id = nmr_u16(r);
    char name[48];
    if (r->error || !channel_available(s, channel_id, name, sizeof(name))) {
        return;
    }
    if (channel_id < CHANNEL_FIRST_PRIVATE) {
        s->joined_channels_mask |= (uint8_t)(1u << channel_id);
    } else if (channel_id - CHANNEL_FIRST_PRIVATE != s->slot) {
        s->private_joined_mask |= (uint64_t)1 << (channel_id - CHANNEL_FIRST_PRIVATE);
    }
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_OPEN_CHANNEL);
    nmw_u16(&w, channel_id);
    nmw_string(&w, name);
    out_send(s, &w);
}

static void handle_close_channel(GameSession* s, NetMsgReader* r)
{
    uint16_t channel_id = nmr_u16(r);
    if (r->error) {
        return;
    }
    if (channel_id < CHANNEL_FIRST_PRIVATE) {
        s->joined_channels_mask &= (uint8_t)~(1u << channel_id);
    } else if (channel_id - CHANNEL_FIRST_PRIVATE == s->slot) {
        close_private_channel(s);
    } else if (channel_id - CHANNEL_FIRST_PRIVATE < 64) {
        s->private_joined_mask &= ~((uint64_t)1 << (channel_id - CHANNEL_FIRST_PRIVATE));
    }
}

/* 0xAA -> 0xB2: open "<name>'s Channel". */
static void handle_create_channel(GameSession* s)
{
    if (s->owns_private_channel) {
        send_text(s, MESSAGE_FAILURE, "You already have a private chat channel.");
        return;
    }
    s->owns_private_channel = 1;
    s->private_invited_mask = 0;
    char name[48];
    private_channel_name(s, name, sizeof(name));
    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_OPEN_OWN_CHANNEL);
    nmw_u16(&w, (uint16_t)(CHANNEL_FIRST_PRIVATE + s->slot));
    nmw_string(&w, name);
    out_send(s, &w);
}

static void handle_channel_invite(GameSession* s, NetMsgReader* r, int invite)
{
    char target_name[32];
    nmr_string(r, target_name, sizeof(target_name));
    if (r->error || !target_name[0]) {
        return;
    }
    if (!s->owns_private_channel) {
        send_text(s, MESSAGE_FAILURE, "You have no private chat channel.");
        return;
    }
    GameSession* target = find_online_player_by_name(s->world, target_name);
    if (!target) {
        send_text(s, MESSAGE_FAILURE, "A player with this name is not online.");
        return;
    }
    if (target == s) {
        return;
    }
    char msg[128];
    uint64_t target_bit = (uint64_t)1 << target->slot;
    if (invite) {
        if (s->private_invited_mask & target_bit) {
            snprintf(msg, sizeof(msg), "%s has already been invited.", target->name);
            send_text(s, MESSAGE_INFO_DESCR, msg);
            return;
        }
        s->private_invited_mask |= target_bit;
        snprintf(msg, sizeof(msg), "%s invites you to %s private chat channel.",
                 s->name, (s->looktype >= 136 && s->looktype <= 142) ? "her" : "his");
        send_text(target, MESSAGE_INFO_DESCR, msg);
        snprintf(msg, sizeof(msg), "%s has been invited.", target->name);
        send_text(s, MESSAGE_INFO_DESCR, msg);
        return;
    }
    if (!(s->private_invited_mask & target_bit)) {
        snprintf(msg, sizeof(msg), "%s has not been invited.", target->name);
        send_text(s, MESSAGE_INFO_DESCR, msg);
        return;
    }
    s->private_invited_mask &= ~target_bit;
    uint64_t owner_bit = (uint64_t)1 << s->slot;
    if (target->private_joined_mask & owner_bit) {
        target->private_joined_mask &= ~owner_bit;
        send_close_channel(target, (uint16_t)(CHANNEL_FIRST_PRIVATE + s->slot));
    }
    snprintf(msg, sizeof(msg), "%s has been excluded.", target->name);
    send_text(s, MESSAGE_INFO_DESCR, msg);
}

static void handle_open_privatelog(GameSession* s, NetMsgReader* r)
{
    char receiver[64];
    nmr_string(r, receiver, sizeof(receiver));
    if (r->error || receiver[0] == 0) {
        return;
    }

    GameSession* target = find_online_player_by_name(s->world, receiver);
    if (!target) {
        send_text(s, MESSAGE_FAILURE, "A player with this name is not online.");
        return;
    }

    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_OPEN_PRIVATELOG);
    nmw_string(&w, target->name);
    out_send(s, &w);
}

/* ---- targeting and combat ------------------------------------------------- */

static GameSession* player_by_creature_id(GameWorld* world, uint32_t id)
{
    if (!world || id == 0) return 0;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* player = &world->sessions[i];
        if (player->active && player->logged_in && player->creature_id == id) {
            return player;
        }
    }
    return 0;
}

static int is_player_online_by_creature_id(GameWorld* world, uint32_t id)
{
    return player_by_creature_id(world, id) != 0;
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

static Npc* npc_by_id(GameWorld* world, uint32_t id)
{
    if (!world || id == 0) return 0;
    for (uint16_t i = 0; i < world->npc_count; ++i) {
        Npc* npc = &world->npcs[i];
        if (npc->active && npc->id == id) {
            return npc;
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
    int had_target = (s->attack_target_id != 0 || s->follow_target_id != 0);
    s->attack_target_id = 0;
    s->follow_target_id = 0;
    if (notify && (had_target || s->active)) {
        send_cancel_target(s);
    }
}

static int chebyshev_distance(int ax, int ay, int bx, int by)
{
    int dx = ax > bx ? ax - bx : bx - ax;
    int dy = ay > by ? ay - by : by - ay;
    return dx > dy ? dx : dy;
}

static int positions_adjacent(int ax, int ay, int az, int bx, int by, int bz)
{
    return az == bz && chebyshev_distance(ax, ay, bx, by) == 1;
}

static int is_attack_justified(const GameSession* attacker, const GameSession* victim)
{
    if (!attacker || !victim) return 0;
    if (victim->skull == SKULL_WHITE || victim->skull == SKULL_RED) return 1;
    if (attacker->attacked_by_players_mask & slot_bit(victim->slot)) return 1;
    return 0;
}

static int secure_mode_blocks(GameSession* attacker,
                              const GameSession* victim, int notify)
{
    if (!attacker || !victim || !attacker->secure_mode) {
        return 0;
    }
    if (is_attack_justified(attacker, victim)) {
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

static void broadcast_party_message(GameWorld* world, uint8_t leader_slot, const char* msg)
{
    if (!world || !msg || leader_slot >= world->session_count) return;
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* other = &world->sessions[i];
        if (other->active && other->logged_in && other->party_leader_slot == leader_slot) {
            send_text(other, MESSAGE_EVENT_DEFAULT, msg);
        }
    }
}

static void leave_party_internal(GameSession* s)
{
    if (!s || !s->world) return;
    GameWorld* world = s->world;

    for (int i = 0; i < world->session_count; ++i) {
        GameSession* other = &world->sessions[i];
        other->party_invites_mask &= ~slot_bit(s->slot);
        other->party_invited_by_mask &= ~slot_bit(s->slot);
    }
    s->party_invites_mask = 0;
    s->party_invited_by_mask = 0;

    if (s->party_leader_slot == 0xFF) {
        return;
    }

    if (s->party_leader_slot == s->slot) {
        uint8_t new_leader_slot = 0xFF;
        int other_members = 0;
        for (int i = 0; i < world->session_count; ++i) {
            GameSession* other = &world->sessions[i];
            if (other != s && other->active && other->logged_in && other->party_leader_slot == s->slot) {
                if (new_leader_slot == 0xFF) {
                    new_leader_slot = (uint8_t)i;
                }
                other_members++;
            }
        }
        if (other_members >= 2 && new_leader_slot != 0xFF) {
            for (int i = 0; i < world->session_count; ++i) {
                GameSession* other = &world->sessions[i];
                if (other->active && other->logged_in && other->party_leader_slot == s->slot) {
                    other->party_leader_slot = new_leader_slot;
                }
            }
            broadcast_party_message(world, new_leader_slot, "Party leadership has been transferred.");
        } else {
            broadcast_party_message(world, s->slot, "The party has been disbanded.");
            for (int i = 0; i < world->session_count; ++i) {
                GameSession* other = &world->sessions[i];
                if (other != s && other->active && other->logged_in && other->party_leader_slot == s->slot) {
                    other->party_leader_slot = 0xFF;
                    other->party_shared_exp = 0;
                }
            }
        }
    } else {
        uint8_t leader_slot = s->party_leader_slot;
        s->party_leader_slot = 0xFF;
        s->party_shared_exp = 0;
        int remaining_members = 0;
        for (int i = 0; i < world->session_count; ++i) {
            GameSession* other = &world->sessions[i];
            if (other->active && other->logged_in && other->party_leader_slot == leader_slot) {
                remaining_members++;
                if (other->slot == leader_slot) {
                    char msg[64];
                    snprintf(msg, sizeof(msg), "%s has left the party.", s->name);
                    send_text(other, MESSAGE_EVENT_DEFAULT, msg);
                }
            }
        }
        if (remaining_members <= 1 && leader_slot < world->session_count) {
            GameSession* leader = &world->sessions[leader_slot];
            if (leader->party_invites_mask == 0) {
                leader->party_leader_slot = 0xFF;
                leader->party_shared_exp = 0;
                send_text(leader, MESSAGE_EVENT_DEFAULT, "The party has been disbanded.");
            }
        }
    }
    s->party_leader_slot = 0xFF;
    s->party_shared_exp = 0;
    broadcast_party_shields(world);
}

static void handle_party_invite(GameSession* s, NetMsgReader* r)
{
    uint32_t target_id = nmr_u32(r);
    if (r->error) return;

    GameSession* target = player_by_creature_id(s->world, target_id);
    if (!target || !target->active || !target->logged_in || target == s) {
        send_text(s, MESSAGE_FAILURE, "Player not found.");
        return;
    }

    if (target->party_leader_slot != 0xFF) {
        send_text(s, MESSAGE_FAILURE, "This player is already in a party.");
        return;
    }

    if (s->party_leader_slot != 0xFF && s->party_leader_slot != s->slot) {
        send_text(s, MESSAGE_FAILURE, "Only the party leader can invite players.");
        return;
    }

    if (s->party_leader_slot == 0xFF) {
        s->party_leader_slot = s->slot;
        s->party_shared_exp = 0;
    }

    s->party_invites_mask |= slot_bit(target->slot);
    target->party_invited_by_mask |= slot_bit(s->slot);

    char msg[96];
    snprintf(msg, sizeof(msg), "%s has invited you to their party.", s->name);
    send_text(target, MESSAGE_EVENT_DEFAULT, msg);

    snprintf(msg, sizeof(msg), "You have invited %s to your party.", target->name);
    send_text(s, MESSAGE_EVENT_DEFAULT, msg);

    broadcast_party_shields(s->world);
}

static void handle_party_join(GameSession* s, NetMsgReader* r)
{
    uint32_t leader_id = nmr_u32(r);
    if (r->error) return;

    GameSession* leader = player_by_creature_id(s->world, leader_id);
    if (!leader || !leader->active || !leader->logged_in) {
        send_text(s, MESSAGE_FAILURE, "Leader not found.");
        return;
    }

    if (!(s->party_invited_by_mask & slot_bit(leader->slot))) {
        send_text(s, MESSAGE_FAILURE, "You are not invited to this party.");
        return;
    }

    s->party_leader_slot = leader->slot;
    s->party_invited_by_mask &= ~slot_bit(leader->slot);
    leader->party_invites_mask &= ~slot_bit(s->slot);

    char msg[96];
    snprintf(msg, sizeof(msg), "%s has joined the party.", s->name);
    broadcast_party_message(s->world, leader->slot, msg);
    broadcast_party_shields(s->world);
}

static void handle_party_revoke(GameSession* s, NetMsgReader* r)
{
    uint32_t target_id = nmr_u32(r);
    if (r->error) return;

    GameSession* target = player_by_creature_id(s->world, target_id);
    if (!target) return;

    s->party_invites_mask &= ~slot_bit(target->slot);
    target->party_invited_by_mask &= ~slot_bit(s->slot);

    int member_count = 0;
    for (int i = 0; i < s->world->session_count; ++i) {
        GameSession* other = &s->world->sessions[i];
        if (other != s && other->active && other->logged_in && other->party_leader_slot == s->slot) {
            member_count++;
        }
    }
    if (member_count == 0 && s->party_invites_mask == 0) {
        s->party_leader_slot = 0xFF;
        s->party_shared_exp = 0;
    }

    broadcast_party_shields(s->world);
}

static void handle_party_pass(GameSession* s, NetMsgReader* r)
{
    uint32_t member_id = nmr_u32(r);
    if (r->error) return;

    if (s->party_leader_slot != s->slot) {
        send_text(s, MESSAGE_FAILURE, "Only the party leader can pass leadership.");
        return;
    }

    GameSession* target = player_by_creature_id(s->world, member_id);
    if (!target || target->party_leader_slot != s->slot) {
        send_text(s, MESSAGE_FAILURE, "Player is not in your party.");
        return;
    }

    target->party_shared_exp = s->party_shared_exp;
    s->party_shared_exp = 0;

    for (int i = 0; i < s->world->session_count; ++i) {
        GameSession* other = &s->world->sessions[i];
        if (other->active && other->logged_in && other->party_leader_slot == s->slot) {
            other->party_leader_slot = target->slot;
        }
    }
    char msg[96];
    snprintf(msg, sizeof(msg), "%s is now the party leader.", target->name);
    broadcast_party_message(s->world, target->slot, msg);
    broadcast_party_shields(s->world);
}

static void handle_party_leave(GameSession* s)
{
    if (s->party_leader_slot == 0xFF) return;
    leave_party_internal(s);
}

static void handle_party_shared_exp(GameSession* s, NetMsgReader* r)
{
    uint8_t active = nmr_u8(r);
    if (r->error) return;

    if (s->party_leader_slot != s->slot) {
        send_text(s, MESSAGE_FAILURE, "Only the party leader can toggle shared experience.");
        return;
    }

    s->party_shared_exp = active ? 1 : 0;
    const char* msg = s->party_shared_exp
        ? "Shared Experience has been activated."
        : "Shared Experience has been deactivated.";

    broadcast_party_message(s->world, s->slot, msg);
    broadcast_party_shields(s->world);
}

static void handle_vip_add(GameSession* s, NetMsgReader* r)
{
    char name[32];
    nmr_string(r, name, sizeof(name));
    if (r->error) return;

    if (s->vip_count >= MAX_VIP_ENTRIES) {
        send_text(s, MESSAGE_FAILURE, "You cannot add more buddies.");
        return;
    }

    const AccountRecord* acc = account_by_name(name);
    if (!acc) {
        send_text(s, MESSAGE_FAILURE, "A player with this name does not exist.");
        return;
    }

    for (uint8_t i = 0; i < s->vip_count; ++i) {
        if (s->vip_entries[i].creature_id == acc->creature_id) {
            return;
        }
    }

    s->vip_entries[s->vip_count].creature_id = acc->creature_id;
    snprintf(s->vip_entries[s->vip_count].name, sizeof(s->vip_entries[s->vip_count].name), "%s", acc->character);
    s->vip_count++;

    uint8_t is_online = is_player_online_by_creature_id(s->world, acc->creature_id) ? 1 : 0;
    send_vip_entry(s, acc->creature_id, acc->character, is_online);
    save_character_state(s);
}

static void handle_vip_remove(GameSession* s, NetMsgReader* r)
{
    uint32_t creature_id = nmr_u32(r);
    if (r->error) return;

    for (uint8_t i = 0; i < s->vip_count; ++i) {
        if (s->vip_entries[i].creature_id == creature_id) {
            for (uint8_t j = i; j + 1 < s->vip_count; ++j) {
                s->vip_entries[j] = s->vip_entries[j + 1];
            }
            s->vip_count--;
            save_character_state(s);
            break;
        }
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
    s->follow_target_id = 0;
    s->attack_target_id = id;
    /* Selecting or switching a target must not erase a future attack delay
     * established by a fight-mode change or an earlier swing. */
    if ((int32_t)(now - s->next_attack_ms) >= 0) {
        s->next_attack_ms = now;
    }
    if (player) {
        if (pvp_combat_allowed(s, player)) {
            register_pvp_combat(s, player, now);
        }
    }
}

static int positions_in_attack_range(int ax, int ay, int az,
                                     int bx, int by, int bz,
                                     uint8_t range)
{
    if (az != bz) return 0;
    int distance = chebyshev_distance(ax, ay, bx, by);
    return distance > 0 && distance <= range;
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
    const GameWorld* world = s->world;
    const int base_x = (int)s->x - CHASE_RADIUS;
    const int base_y = (int)s->y - CHASE_RADIUS;
    for (int i = 0; i < world->session_count; ++i) {
        const GameSession* player = &world->sessions[i];
        if (player->logged_in && player->z == s->z) {
            int lx = (int)player->x - base_x;
            int ly = (int)player->y - base_y;
            if ((unsigned)lx < CHASE_DIAMETER && (unsigned)ly < CHASE_DIAMETER) {
                g_chase_visited[ly * CHASE_DIAMETER + lx] = 1;
            }
        }
    }
    int npc_start = 0, npc_end = 0;
    get_npc_x_range(world, s->z, base_x, base_x + CHASE_DIAMETER - 1, &npc_start, &npc_end);
    for (int i = npc_start; i < npc_end; ++i) {
        const Npc* npc = &world->npcs[i];
        if (npc->active && npc->z == s->z) {
            int lx = (int)npc->x - base_x;
            int ly = (int)npc->y - base_y;
            if ((unsigned)lx < CHASE_DIAMETER && (unsigned)ly < CHASE_DIAMETER) {
                g_chase_visited[ly * CHASE_DIAMETER + lx] = 1;
            }
        }
    }
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        const Monster* monster = &world->monsters[i];
        if (monster->active && monster->z == s->z) {
            int lx = (int)monster->x - base_x;
            int ly = (int)monster->y - base_y;
            if ((unsigned)lx < CHASE_DIAMETER && (unsigned)ly < CHASE_DIAMETER) {
                g_chase_visited[ly * CHASE_DIAMETER + lx] = 1;
            }
        }
    }
    uint16_t head = 0;
    uint16_t tail = 0;
    g_chase_queue[tail++] = start;
    g_chase_visited[start] = 1;

    while (head < tail) {
        uint16_t node = g_chase_queue[head++];
        int local_x = node % CHASE_DIAMETER;
        int local_y = node / CHASE_DIAMETER;
        int world_x = base_x + local_x;
        int world_y = base_y + local_y;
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
            g_chase_visited[next] = 1;
            int nx = base_x + next_x;
            int ny = base_y + next_y;
            if (!position_visible(s, nx, ny, s->z) ||
                !tile_walkable_for_creature(world, nx, ny, s->z)) {
                continue;
            }
            g_chase_first_dir[next] = node == start
                ? directions[i] : g_chase_first_dir[node];
            g_chase_queue[tail++] = next;
        }
    }
    return 0;
}

static void process_chase(GameSession* s, uint32_t now)
{
    uint32_t chase_id = s->follow_target_id ? s->follow_target_id
        : (s->chase_mode ? s->attack_target_id : 0);
    if (!chase_id || s->walk_count > 0 ||
        (int32_t)(now - s->next_step_ms) < 0) {
        return;
    }

    int target_x;
    int target_y;
    int target_z;
    GameSession* player = player_by_creature_id(s->world, chase_id);
    if (player) {
        if (player == s ||
            !position_visible(s, player->x, player->y, player->z)) {
            clear_target(s, 1);
            return;
        }
        if (s->attack_target_id != 0 && secure_mode_blocks(s, player, 1)) {
            return;
        }
        target_x = player->x;
        target_y = player->y;
        target_z = player->z;
    } else {
        Monster* monster = monster_by_id(s->world, chase_id, 0);
        if (monster) {
            if (!position_visible(s, monster->x, monster->y, monster->z)) {
                clear_target(s, 1);
                return;
            }
            target_x = monster->x;
            target_y = monster->y;
            target_z = monster->z;
        } else {
            Npc* npc = npc_by_id(s->world, chase_id);
            if (!npc || !position_visible(s, npc->x, npc->y, npc->z)) {
                clear_target(s, 1);
                return;
            }
            target_x = npc->x;
            target_y = npc->y;
            target_z = npc->z;
        }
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

static void handle_follow(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint32_t id = nmr_u32(r);
    if (r->error) {
        return;
    }
    if (id == 0) {
        clear_target(s, 1);
        return;
    }
    GameSession* player = player_by_creature_id(s->world, id);
    int monster_slot = -1;
    Monster* monster = monster_by_id(s->world, id, &monster_slot);
    Npc* npc = npc_by_id(s->world, id);
    int valid = player && player != s &&
        position_visible(s, player->x, player->y, player->z);
    if (!valid && monster) {
        valid = position_visible(s, monster->x, monster->y, monster->z);
    }
    if (!valid && npc) {
        valid = position_visible(s, npc->x, npc->y, npc->z);
    }
    if (!valid) {
        clear_target(s, 1);
        return;
    }
    s->walk_count = 0;
    s->attack_target_id = 0;
    s->follow_target_id = id;
    if ((int32_t)(now - s->next_step_ms) >= 0) {
        process_chase(s, now);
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
                                      uint32_t amount)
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
    uint8_t num_bless = count_blessings(player->blessings);
    uint8_t loss_percent = PLAYER_DEATH_LOSS_PERCENT > num_bless
        ? (uint8_t)(PLAYER_DEATH_LOSS_PERCENT - num_bless) : 0u;
    combat_apply_death_penalty(&level, skills, SKILL_COUNT, loss_percent);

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

    uint8_t num_bless = count_blessings(player->blessings);
    int has_aol = (player->inventory.slots[2].type == ITEM_AMULET_OF_LOSS);
    InventoryItem dropped[INVENTORY_LAST_SLOT];
    uint8_t source_slots[INVENTORY_LAST_SLOT];
    uint8_t count = 0;
    for (uint8_t slot = INVENTORY_FIRST_SLOT;
         slot <= INVENTORY_LAST_SLOT; ++slot) {
        InventoryItem* item = &player->inventory.slots[slot];
        if (item->type == 0) {
            continue;
        }
        int drop_item = 0;
        if (player->skull == SKULL_RED) {
            drop_item = 1;
        } else if (has_aol) {
            drop_item = 0;
        } else if (num_bless >= 5) {
            drop_item = 0;
        } else if (inventory_item_is_container(item)) {
            drop_item = 1;
        } else {
            uint32_t drop_chance_pct = 10u - (uint32_t)num_bless * 2u;
            drop_item = (world_random(world) % 100u) < drop_chance_pct;
        }
        if (drop_item) {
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
    if (has_aol && player->skull != SKULL_RED) {
        clear_inventory_root(&player->inventory.slots[2]);
    }
    player->blessings = BLESSING_NONE;
    if (player->player_index < ACCOUNT_COUNT &&
        player->world->characters[player->player_index].initialized) {
        player->world->characters[player->player_index].blessings = BLESSING_NONE;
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
    if (player->inventory_ready) {
        make_empty_inventory_state(&player->inventory,
                                   &player->world->inventory_store);
        player->inventory_ready = 0;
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
    cancel_trade(victim);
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
    printf("[%s] %s dies at %u,%u,%u\n", victim->peer_ip, victim->name,
           (unsigned)death_x, (unsigned)death_y, (unsigned)death_z);
    send_login_error(victim, "Alas! Brave adventurer, you have met a sad fate.");
    victim->dead = 1;
    victim->invisible_until_ms = 0;
    victim->magic_shield_until_ms = 0;
    victim->paralyze_until_ms = 0;
    victim->haste_until_ms = 0;
    victim->haste_speed_bonus = 0;
    victim->drunk_until_ms = 0;
    victim->burn_ticks = 0;
    victim->poison_ticks = 0;
    victim->energy_ticks = 0;
    victim->death_disconnect_ms = now + 250;
}

static void apply_player_damage(GameSession* victim, uint32_t damage,
                                uint32_t now)
{
    if (!victim || !victim->logged_in || damage == 0) {
        return;
    }
    if (player_has_magic_shield(victim) && victim->mana > 0) {
        uint32_t mana_absorbed = damage < (uint32_t)victim->mana ? damage : (uint32_t)victim->mana;
        victim->mana = (uint16_t)(victim->mana - mana_absorbed);
        damage -= mana_absorbed;
        broadcast_magic_effect(victim, victim->x, victim->y, victim->z, 11);
        send_stats(victim);
        if (damage == 0) {
            return;
        }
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

static void register_pvp_combat(GameSession* attacker, GameSession* victim, uint32_t now)
{
    if (!attacker || !victim || attacker == victim) return;

    attacker->infight_deadline_ms = now + 60000;
    victim->infight_deadline_ms = now + 60000;

    /* If victim is in same party, no skull */
    if (attacker->party_leader_slot != 0xFF &&
        attacker->party_leader_slot == victim->party_leader_slot) {
        return;
    }

    /* If victim is already red or white skulled, attacker defends against / hunts criminal */
    if (victim->skull == SKULL_WHITE || victim->skull == SKULL_RED) {
        victim->attacked_by_players_mask |= slot_bit(attacker->slot);
        send_creature_skull(victim, attacker->creature_id, SKULL_YELLOW);
        return;
    }

    /* If victim previously attacked attacker, attacker is defending */
    if (attacker->attacked_by_players_mask & slot_bit(victim->slot)) {
        return;
    }

    /* Unprovoked attack on innocent player */
    victim->attacked_by_players_mask |= slot_bit(attacker->slot);
    if (attacker->skull == SKULL_NONE) {
        attacker->skull = SKULL_WHITE;
        attacker->skull_deadline_ms = now + 15 * 60 * 1000;
        broadcast_creature_skull(attacker);
    } else if (attacker->skull == SKULL_WHITE) {
        attacker->skull_deadline_ms = now + 15 * 60 * 1000;
    }
}

static void on_player_killed_by_player(GameSession* attacker, GameSession* victim, uint32_t now)
{
    if (!attacker || !victim || attacker == victim) return;

    int unjustified = 1;
    if (is_attack_justified(attacker, victim)) {
        unjustified = 0;
    } else if (attacker->party_leader_slot != 0xFF &&
               attacker->party_leader_slot == victim->party_leader_slot) {
        unjustified = 0;
    }

    if (unjustified) {
        attacker->unjustified_kills++;
        char msg[128];
        snprintf(msg, sizeof(msg),
                 "Warning! The murder of %s was not justified. You have %u unjustified kill%s.",
                 victim->name, (unsigned)attacker->unjustified_kills,
                 attacker->unjustified_kills == 1 ? "" : "s");
        send_text(attacker, MESSAGE_EVENT_DEFAULT, msg);

        if (attacker->unjustified_kills >= 3) {
            attacker->skull = SKULL_RED;
            attacker->skull_deadline_ms = now + 30u * 24u * 3600u * 1000u;
        } else {
            attacker->skull = SKULL_WHITE;
            attacker->skull_deadline_ms = now + 15 * 60 * 1000;
        }
        broadcast_creature_skull(attacker);
        save_character_state(attacker);
    }
}

static void apply_player_damage_from(GameSession* victim, GameSession* attacker,
                                     uint32_t damage, uint32_t now)
{
    if (!victim || !victim->logged_in || damage == 0) return;
    if (attacker && attacker != victim) {
        register_pvp_combat(attacker, victim, now);
    }
    uint16_t old_health = victim->health;
    apply_player_damage(victim, damage, now);
    if (victim->health == 0 && old_health > 0 && attacker && attacker != victim) {
        on_player_killed_by_player(attacker, victim, now);
    }
}

static MonsterHomeRuntime* find_monster_home_runtime(GameWorld* world,
                                                     uint16_t home_index,
                                                     int create)
{
    if (!world || home_index >= world->monster_home_count) {
        return 0;
    }
    int free_slot = -1;
    for (int i = 0; i < MAX_ACTIVE_MONSTER_HOMES; ++i) {
        MonsterHomeRuntime* rt = &world->monster_homes[i];
        if (rt->initialized && rt->home_index == home_index) {
            return rt;
        }
        if (!rt->initialized && free_slot < 0) {
            free_slot = i;
        }
    }
    if (!create || free_slot < 0) {
        return 0;
    }
    MonsterHomeRuntime* rt = &world->monster_homes[free_slot];
    memset(rt, 0, sizeof(*rt));
    rt->home_index = home_index;
    return rt;
}

static void schedule_monster_home_respawn(GameWorld* world,
                                          uint16_t home_index,
                                          uint32_t now)
{
    if (!world || home_index >= world->monster_home_count) {
        return;
    }
    MonsterHomeRuntime* runtime = find_monster_home_runtime(world, home_index, 0);
    const MonsterHomeDefinition* home = monster_home_catalog_at(home_index);
    if (!home || !runtime || !runtime->initialized || runtime->initial_spawns_pending ||
        runtime->active_monsters >= home->maximum ||
        runtime->next_spawn_ms != 0) {
        return;
    }
    uint32_t maximum = (uint32_t)home->regeneration_seconds * 1000u;
    uint32_t minimum = maximum / 2u;
    uint32_t span = maximum - minimum + 1u;
    runtime->next_spawn_ms = now + minimum + world_random(world) % span;
}

static void award_monster_experience(GameWorld* world, GameSession* killer, uint32_t experience)
{
    if (!killer || !killer->active || !killer->logged_in) return;

    /* Check if killer is in a party with shared exp active */
    if (killer->party_leader_slot != 0xFF && killer->party_leader_slot < world->session_count) {
        GameSession* leader = &world->sessions[killer->party_leader_slot];
        if (leader->active && leader->logged_in && leader->party_shared_exp) {
            GameSession* eligible[MAX_GAME_SESSIONS];
            uint8_t count = 0;
            for (int i = 0; i < world->session_count; ++i) {
                GameSession* mem = &world->sessions[i];
                if (mem->active && mem->logged_in && mem->party_leader_slot == killer->party_leader_slot &&
                    mem->z == killer->z &&
                    chebyshev_distance(mem->x, mem->y, killer->x, killer->y) <= 30) {
                    eligible[count++] = mem;
                }
            }

            if (count >= 2) {
                /* 10% bonus experience split among members */
                uint32_t total = (experience * 110u) / 100u;
                uint32_t split = total / count;
                for (uint8_t i = 0; i < count; ++i) {
                    award_experience(eligible[i], split);
                }
                return;
            }
        }
    }

    award_experience(killer, experience);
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
    monster->master_slot = 0xFF;
    monster->master_monster_slot = 0xFF;
    monster->target_slot = 0xFF;
    if (home_index < world->monster_home_count) {
        MonsterHomeRuntime* runtime = find_monster_home_runtime(world, home_index, 0);
        if (runtime) {
            if (runtime->active_monsters > 0) {
                --runtime->active_monsters;
            }
            schedule_monster_home_respawn(world, home_index, now);
        }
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
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster* other = &world->monsters[i];
        if (other->active && other->summon_target_id == id) {
            other->summon_target_id = 0;
        }
        if (other->active && other->master_monster_slot == (uint8_t)slot) {
            broadcast_magic_effect_world(world, other->x, other->y, other->z, EFFECT_PUFF);
            remove_dead_monster(world, i, 0, now);
        }
    }
    if (killer && killer->active && killer->logged_in) {
        award_monster_experience(world, killer, experience);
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

    GameSession* victim = player_by_creature_id(attacker->world, attacker->attack_target_id);
    int monster_slot = -1;
    Monster* monster = victim ? 0 : monster_by_id(attacker->world, attacker->attack_target_id, &monster_slot);
    if (!victim && !monster) {
        clear_target(attacker, 1);
        return;
    }
    int target_x = victim ? victim->x : monster->x;
    int target_y = victim ? victim->y : monster->y;
    int target_z = victim ? victim->z : monster->z;
    if (!position_visible(attacker, target_x, target_y, target_z)) {
        clear_target(attacker, 1);
        return;
    }
    if (victim && (victim == attacker || secure_mode_blocks(attacker, victim, 1))) {
        if (victim == attacker) clear_target(attacker, 1);
        return;
    }
    if (!positions_in_attack_range(attacker->x, attacker->y, attacker->z,
                                   target_x, target_y, target_z, attack_range)) {
        attacker->next_attack_ms = now + COMBAT_RANGE_RETRY_MS;
        return;
    }

    uint8_t missile_type = 0;
    if (attack_stats.range > 1) {
        int is_bow = 0;
        int is_thrown = 0;
        uint8_t thrown_slot = 0;
        for (uint8_t slot = 5; slot <= 6; ++slot) {
            WorldMapEquipmentInfo info;
            if (world_map_item_equipment_info(attacker->inventory.slots[slot].type, &info)) {
                if (info.flags & WORLD_MAP_EQUIPMENT_BOW) {
                    is_bow = 1;
                }
                if (info.flags & WORLD_MAP_EQUIPMENT_THROW) {
                    is_thrown = 1;
                    thrown_slot = slot;
                }
            }
        }
        if (is_bow) {
            if (attacker->inventory.slots[10].type == 0 || attacker->inventory.slots[10].subtype == 0) {
                send_text(attacker, MESSAGE_EVENT_DEFAULT, "You have no ammunition.");
                attacker->next_attack_ms = now + COMBAT_INTERVAL_MS;
                return;
            }
            WorldMapEquipmentInfo ammo;
            world_map_item_equipment_info(attacker->inventory.slots[10].type, &ammo);
            missile_type = (ammo.ammo_type == 2) ? MISSILE_ARROW : MISSILE_BOLT;

            if (attacker->inventory.slots[10].subtype > 1) {
                attacker->inventory.slots[10].subtype--;
            } else {
                attacker->inventory.slots[10].type = 0;
                attacker->inventory.slots[10].subtype = 0;
            }
            NetMsgWriter inv_w;
            out_begin(&inv_w);
            append_container_window_sync(attacker, &inv_w, 1);
            inventory_write_state(&attacker->inventory, &inv_w);
            out_send(attacker, &inv_w);
        } else if (is_thrown) {
            missile_type = MISSILE_SPEAR;
            if (attacker->inventory.slots[thrown_slot].subtype > 1) {
                attacker->inventory.slots[thrown_slot].subtype--;
            } else {
                attacker->inventory.slots[thrown_slot].type = 0;
                attacker->inventory.slots[thrown_slot].subtype = 0;
            }
            if ((rand() % 2) == 0) {
                InventoryItem dropped_spear;
                memset(&dropped_spear, 0, sizeof(dropped_spear));
                dropped_spear.type = 3277;
                dropped_spear.subtype = 1;
                floor_add(attacker->world, target_x, target_y, target_z, dropped_spear);
                broadcast_tile_refresh(attacker->world, target_x, target_y, target_z, 0);
            }
            NetMsgWriter inv_w;
            out_begin(&inv_w);
            append_container_window_sync(attacker, &inv_w, 1);
            inventory_write_state(&attacker->inventory, &inv_w);
            out_send(attacker, &inv_w);
        }
    }

    attacker->next_attack_ms = now + COMBAT_INTERVAL_MS;
    if (missile_type > 0) {
        broadcast_distance_shoot(attacker, attacker->x, attacker->y, attacker->z,
                                 target_x, target_y, target_z, missile_type);
    }

    if (victim) {
        if (!pvp_combat_allowed(attacker, victim)) {
            send_text(attacker, MESSAGE_FAILURE, "You may not attack in a protection zone.");
            clear_target(attacker, 1);
            return;
        }
        register_pvp_combat(attacker, victim, now);

        InventoryCombatStats defense_stats = inventory_combat_stats(&victim->inventory);
        int can_defend = (int32_t)(now - victim->next_defense_ms) >= 0;
        CombatDamageResult result = combat_resolve_melee(
            get_player_effective_skill(attacker, attack_stats.attack_skill), attack_stats.attack,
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
            apply_player_damage_from(victim, attacker, result.damage, now);
        } else {
            broadcast_magic_effect(attacker, victim->x, victim->y, victim->z,
                                   EFFECT_PUFF);
        }
        return;
    }

    if (monster) {
        const MonsterDefinition* type = monster->definition
            ? monster->definition : monster_catalog_fallback();
        uint32_t skill = type->fist_fighting > 0
            ? (uint32_t)type->fist_fighting : 0u;
        uint32_t defense = type->defend > 0 ? (uint32_t)type->defend : 0u;
        uint32_t armor = type->armor > 0 ? (uint32_t)type->armor : 0u;
        CombatDamageResult result = combat_resolve_melee(
            get_player_effective_skill(attacker, attack_stats.attack_skill), attack_stats.attack,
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
            if (monster->target_slot == 0xFF) {
                monster->target_slot = attacker->slot;
            } else if (monster->target_slot != attacker->slot && type->strategy[2] > 0) {
                if (monster->damage_by_slot[attacker->slot] > monster->damage_by_slot[monster->target_slot]) {
                    monster->target_slot = attacker->slot;
                }
            }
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
}

/* ---- remaining 7.7 client commands ----------------------------------------- */

/* Position of any creature the client may name by id (battle list). */
static int creature_position_by_id(GameWorld* world, uint32_t id,
                                   uint16_t* x, uint16_t* y, uint8_t* z)
{
    GameSession* player = player_by_creature_id(world, id);
    if (player) {
        *x = player->x; *y = player->y; *z = player->z;
        return 1;
    }
    int slot = -1;
    Monster* monster = monster_by_id(world, id, &slot);
    if (monster && monster->health > 0) {
        *x = monster->x; *y = monster->y; *z = monster->z;
        return 1;
    }
    Npc* npc = npc_by_id(world, id);
    if (npc) {
        *x = npc->x; *y = npc->y; *z = npc->z;
        return 1;
    }
    return 0;
}

/* 0x84: CipSoft CUseOnCreature -- an item (usually a rune) used on a creature
 * picked from the battle list. It is the same action as a 0x83 use-with whose
 * target is that creature's tile, so it is translated and reused. */
static void handle_use_on_creature(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint16_t from_x = nmr_u16(r);
    uint16_t from_y = nmr_u16(r);
    uint8_t from_z = nmr_u8(r);
    uint16_t sprite_id = nmr_u16(r);
    uint8_t from_stack = nmr_u8(r);
    uint32_t creature_id = nmr_u32(r);
    if (r->error) {
        return;
    }
    uint16_t to_x, to_y;
    uint8_t to_z;
    if (!creature_position_by_id(s->world, creature_id, &to_x, &to_y, &to_z)) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
        return;
    }
    uint8_t buf[19];
    NetMsgWriter w;
    nmw_init(&w, buf, sizeof(buf));
    nmw_u16(&w, from_x);
    nmw_u16(&w, from_y);
    nmw_u8(&w, from_z);
    nmw_u16(&w, sprite_id);
    nmw_u8(&w, from_stack);
    nmw_u16(&w, to_x);
    nmw_u16(&w, to_y);
    nmw_u8(&w, to_z);
    nmw_u16(&w, 99);                        /* creature pseudo item id */
    nmw_u8(&w, 1);
    NetMsgReader translated;
    nmr_init(&translated, buf, w.len);
    handle_use_item_ex(s, &translated, now);
}

/* 0x85: CipSoft CTurnObject -- the "Rotate" context-menu action. */
static void handle_rotate_item(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint16_t x = nmr_u16(r);
    uint16_t y = nmr_u16(r);
    uint8_t z = nmr_u8(r);
    uint16_t sprite_id = nmr_u16(r);
    uint8_t stackpos = nmr_u8(r);
    if (r->error) {
        return;
    }
    if (x == 0xFFFF) {
        InventoryItem* item = inventory_find_mut(&s->inventory, x, y, z);
        if (!item || inventory_client_id(item) != sprite_id ||
            !world_map_item_is_rotatable(item->type) ||
            !world_map_rotate_target(item->type)) {
            send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
            return;
        }
        item->type = world_map_rotate_target(item->type);
        NetMsgWriter w;
        out_begin(&w);
        append_container_window_sync(s, &w, 1);
        inventory_write_state(&s->inventory, &w);
        out_send(s, &w);
        return;
    }
    if (!floor_position_in_reach(s, x, y, z)) {
        send_text(s, MESSAGE_EVENT_DEFAULT, "You are too far away.");
        return;
    }
    uint8_t item_index = 0;
    WorldMapItem map_item;
    if (world_item_resolve(s, x, y, z, stackpos, sprite_id, &item_index, &map_item)) {
        uint16_t target = world_map_item_is_rotatable(map_item.id)
            ? world_map_rotate_target(map_item.id) : 0;
        if (target && transform_world_item(s->world, x, y, z, item_index,
                                           map_item.id, target, now)) {
            broadcast_tile_refresh(s->world, x, y, z, 0);
            return;
        }
    } else {
        int index = floor_resolve(s, x, y, z, stackpos, sprite_id);
        if (index >= 0) {
            InventoryItem* item = &s->world->floor_items[index].item;
            uint16_t target = world_map_item_is_rotatable(item->type)
                ? world_map_rotate_target(item->type) : 0;
            if (target) {
                item->type = target;
                broadcast_tile_refresh(s->world, x, y, z, 0);
                return;
            }
        }
    }
    send_text(s, MESSAGE_EVENT_DEFAULT, "Sorry, not possible.");
}

/* 0xC9: CipSoft CRefreshField -- the client lost track of one tile. */
static void handle_refresh_tile(GameSession* s, NetMsgReader* r)
{
    uint16_t x = nmr_u16(r);
    uint16_t y = nmr_u16(r);
    uint8_t z = nmr_u8(r);
    int dz = (int)z - (int)s->z;
    int visible_floor = s->z <= GROUND_FLOOR ? z <= GROUND_FLOOR
                                              : (dz >= -2 && dz <= 2);
    if (r->error || !visible_floor ||
        (int)x < (int)s->x - 8 + dz || (int)x > (int)s->x + 9 + dz ||
        (int)y < (int)s->y - 6 + dz || (int)y > (int)s->y + 7 + dz) {
        return;
    }
    NetMsgWriter w;
    out_begin(&w);
    add_tile_refresh(&w, s, x, y, z);
    out_send(s, &w);
}

/* 0xE6 / 0xE7 / 0xE8: reports have no in-game GM queue here; they are kept
 * in the server log so an operator can read them. */
static void handle_bug_report(GameSession* s, NetMsgReader* r)
{
    char text[512];
    nmr_string(r, text, sizeof(text));
    if (r->error) {
        return;
    }
    printf("[%s] BUG REPORT from %s at %u,%u,%u: %s\n", s->peer_ip, s->name,
           (unsigned)s->x, (unsigned)s->y, (unsigned)s->z, text);
    send_text(s, MESSAGE_EVENT_DEFAULT, "Your report has been sent to the server operator.");
}

static void handle_rule_violation(GameSession* s, NetMsgReader* r)
{
    char name[32];
    char comment[256];
    nmr_string(r, name, sizeof(name));
    uint8_t reason = nmr_u8(r);
    uint8_t action = nmr_u8(r);
    nmr_string(r, comment, sizeof(comment));
    uint32_t statement_id = nmr_u32(r);
    nmr_u8(r);                              /* IP banishment flag */
    if (r->error) {
        return;
    }
    printf("[%s] RULE VIOLATION report by %s against %s (reason %u, action %u, "
           "statement %u): %s\n", s->peer_ip, s->name, name, (unsigned)reason,
           (unsigned)action, (unsigned)statement_id, comment);
    send_text(s, MESSAGE_FAILURE, "You do not have the right to report rule violations.");
}

static void handle_debug_assert(GameSession* s, NetMsgReader* r)
{
    char line[256], date[64], description[512], comment[256];
    nmr_string(r, line, sizeof(line));
    nmr_string(r, date, sizeof(date));
    nmr_string(r, description, sizeof(description));
    nmr_string(r, comment, sizeof(comment));
    if (r->error) {
        return;
    }
    printf("[%s] CLIENT DEBUG ASSERT from %s (%s): %s | %s | %s\n", s->peer_ip,
           s->name, date, line, description, comment);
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
        /* CipSoft TCreature::LogoutPossible() only looks at the combat
         * timer (EarliestLogoutRound); a skull alone does not keep a
         * player in the game. */
        if (s->infight_deadline_ms && (int32_t)(s->infight_deadline_ms - now) > 0) {
            send_text(s, MESSAGE_FAILURE, "You may not logout during or immediately after a fight!");
            break;
        }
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
        trace("[%s] %s requests autowalk at %u,%u,%u (%d steps queued)\n",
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
        trace("[%s] %s stops walking at %u,%u,%u (%d queued steps cleared)\n",
               s->peer_ip, s->name, (unsigned)s->x, (unsigned)s->y,
               (unsigned)s->z, s->walk_count);
        s->walk_count = 0;
        s->follow_target_id = 0;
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

    case CLIENT_TRADE_REQUEST:
        handle_trade_request(s, &r);
        break;

    case CLIENT_TRADE_LOOK:
        handle_trade_look(s, &r);
        break;

    case CLIENT_TRADE_ACCEPT:
        handle_trade_accept(s);
        break;

    case CLIENT_TRADE_CANCEL:
        handle_trade_cancel(s);
        break;

    case CLIENT_USE_ITEM:
        handle_use_item(s, &r, now);
        break;

    case CLIENT_USE_ITEM_EX:
        /* Extended use (rope on a map target) is handled with the other map
         * interactions below. */
        handle_use_item_ex(s, &r, now);
        break;

    case CLIENT_USE_ON_CREATURE:
        handle_use_on_creature(s, &r, now);
        break;

    case CLIENT_ROTATE_ITEM:
        handle_rotate_item(s, &r, now);
        break;

    case CLIENT_CLOSE_CONTAINER:
        handle_close_container(s, &r);
        break;

    case CLIENT_UP_CONTAINER:
        handle_up_container(s, &r);
        break;

    case CLIENT_EDIT_TEXT:
        handle_edit_text(s, &r);
        break;

    case CLIENT_EDIT_LIST:
        handle_edit_list(s, &r);
        break;

    case CLIENT_LOOK:
        handle_look(s, &r);
        break;

    case CLIENT_SAY:
        handle_say(s, &r);
        break;

    case CLIENT_OPEN_CHANNEL:
        handle_open_channel(s, &r);
        break;

    case CLIENT_CLOSE_CHANNEL:
        handle_close_channel(s, &r);
        break;

    case CLIENT_OPEN_PRIVATELOG:
        handle_open_privatelog(s, &r);
        break;

    case CLIENT_CHANNELS_REQUEST:
        handle_channels_request(s);
        break;

    case CLIENT_CREATE_CHANNEL:
        handle_create_channel(s);
        break;

    case CLIENT_CHANNEL_INVITE:
        handle_channel_invite(s, &r, 1);
        break;

    case CLIENT_CHANNEL_EXCLUDE:
        handle_channel_invite(s, &r, 0);
        break;

    case CLIENT_FIGHT_MODES:
        handle_fight_modes(s, &r, now);
        break;

    case CLIENT_ATTACK:
        handle_attack(s, &r, now);
        break;

    case CLIENT_FOLLOW:
        handle_follow(s, &r, now);
        break;

    case CLIENT_CANCEL_TARGET:
        s->walk_count = 0;
        clear_target(s, 1);
        break;

    case CLIENT_REFRESH_TILE:
        handle_refresh_tile(s, &r);
        break;

    case CLIENT_REFRESH_CONTAINER:
        handle_refresh_container(s, &r);
        break;

    case CLIENT_PROCESS_REPORT:
    case CLIENT_REMOVE_REPORT:
    case CLIENT_CANCEL_REPORT:
        /* GM request-queue commands: no player here holds GM rights. */
        break;

    case CLIENT_BUG_REPORT:
        handle_bug_report(s, &r);
        break;

    case CLIENT_RULE_VIOLATION:
        handle_rule_violation(s, &r);
        break;

    case CLIENT_DEBUG_ASSERT:
        handle_debug_assert(s, &r);
        break;

    case CLIENT_REQUEST_OUTFIT:
        send_outfit_dialog(s);
        break;

    case CLIENT_SET_OUTFIT: {
        uint16_t looktype = nmr_u16(&r);
        uint8_t head = nmr_u8(&r);
        uint8_t body = nmr_u8(&r);
        uint8_t legs = nmr_u8(&r);
        uint8_t feet = nmr_u8(&r);
        if (!r.error && ((looktype >= 128 && looktype <= 134) ||
                         (looktype >= 136 && looktype <= 142))) {
            s->looktype = looktype;
            s->look_head = head;
            s->look_body = body;
            s->look_legs = legs;
            s->look_feet = feet;
            s->illusion_until_ms = 0;
            if (s->player_index < ACCOUNT_COUNT && s->world->characters[s->player_index].initialized) {
                s->world->characters[s->player_index].looktype = s->looktype;
            }
            broadcast_outfit(s);
        }
        break;
    }

    case CLIENT_INVITE_PARTY:
        handle_party_invite(s, &r);
        break;

    case CLIENT_JOIN_PARTY:
        handle_party_join(s, &r);
        break;

    case CLIENT_REVOKE_PARTY:
        handle_party_revoke(s, &r);
        break;

    case CLIENT_PASS_PARTY:
        handle_party_pass(s, &r);
        break;

    case CLIENT_LEAVE_PARTY:
        handle_party_leave(s);
        break;

    case CLIENT_SHARED_EXP:
        handle_party_shared_exp(s, &r);
        break;

    case CLIENT_VIP_ADD:
        handle_vip_add(s, &r);
        break;

    case CLIENT_VIP_REMOVE:
        handle_vip_remove(s, &r);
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
    s->trade_partner_slot = 0xFF;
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
    world->npc_count = (uint16_t)npc_catalog_count();
    for (int z = 0; z < 16; ++z) {
        world->npc_z_start[z] = world->npc_count;
        world->npc_z_end[z] = world->npc_count;
    }
    for (uint16_t i = 0; i < world->npc_count; ++i) {
        const NpcDefinition* definition = npc_catalog_at(i);
        int in_rook = definition &&
                      definition->home_x >= ROOKGAARD_MIN_X &&
                      definition->home_x <= ROOKGAARD_MAX_X &&
                      definition->home_y >= ROOKGAARD_MIN_Y &&
                      definition->home_y <= ROOKGAARD_MAX_Y;
        if (!definition ||
            (in_rook && !tile_can_show_creature(world, definition->home_x,
                                                definition->home_y,
                                                definition->home_z))) {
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
        if (npc->z < 16) {
            if (world->npc_z_start[npc->z] == world->npc_count) {
                world->npc_z_start[npc->z] = i;
            }
            world->npc_z_end[npc->z] = (uint16_t)(i + 1);
        }
    }
    for (uint8_t i = 0; i < world->session_count; ++i) {
        game_session_init(&sessions[i], world, i);
    }
    for (int h = 0; h < houses_count(); ++h) {
        House* house = house_get_by_index(h);
        if (!house) continue;
        for (int d = 0; d < house->door_count; ++d) {
            if (house->doors[d].closed_id == 0) continue;
            WorldMapTile tile;
            int found_door = 0;
            if (get_tile(world, house->doors[d].x, house->doors[d].y, house->doors[d].z, &tile)) {
                for (int it = 0; it < tile.count; ++it) {
                    if (tile.items[it].id == house->doors[d].closed_id ||
                        tile.items[it].id == house->doors[d].open_id) {
                        found_door = 1;
                        break;
                    }
                }
            }
            if (!found_door && world->floor_count < FLOOR_ITEM_CAPACITY) {
                FloorItem* fl = &world->floor_items[world->floor_count++];
                memset(fl, 0, sizeof(*fl));
                fl->x = house->doors[d].x;
                fl->y = house->doors[d].y;
                fl->z = house->doors[d].z;
                fl->item.type = house->doors[d].closed_id;
                fl->item.container = INVENTORY_NO_CONTAINER;
            }
        }
    }
    player_store_load_house_items(world);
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

int game_login_waiting_list(const uint8_t* in, int inlen, uint8_t* out,
                            int outcap, const char* peer_ip)
{
    /* Same two layouts as handle_game_login: 0x0A [u16 OS, u16 version]
     * followed by the RSA block whose first 16 bytes after the 0x00 are
     * the XTEA key. */
    int plain_len = inlen - 1 - RSA_BLOCK_SIZE;
    if (inlen < 1 || in[0] != CLIENT_GAME_LOGIN || (plain_len != 0 && plain_len != 4)) {
        return 0;
    }
    uint8_t block[RSA_BLOCK_SIZE];
    memcpy(block, in + 1 + plain_len, RSA_BLOCK_SIZE);
    if (!rsa_decrypt(block) || block[0] != 0) {
        return 0;
    }
    NetMsgReader b;
    nmr_init(&b, block + 1, RSA_BLOCK_SIZE - 1);
    uint32_t key[4];
    for (int i = 0; i < 4; ++i) {
        key[i] = nmr_u32(&b);
    }
    NetMsgWriter w;
    nmw_init(&w, out + FRAME_HEADER_BYTES, outcap - FRAME_HEADER_BYTES - FRAME_PADDING_BYTES);
    nmw_u8(&w, SERVER_WAITING_LIST);
    nmw_string(&w, "Too many players online.\nYou are at place 1 on the waiting list.");
    nmw_u8(&w, WAITING_LIST_RETRY_SECONDS);
    if (w.error) {
        return 0;
    }
    printf("[%s] game login put on the waiting list: player pool full\n", peer_ip);
    return frame_seal(out, w.len, key);
}

void game_world_flush(GameWorld* world)
{
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* s = &world->sessions[i];
        if (s->out_pending_len) {
            flush_session_output(s);
        }
    }
}

void game_session_close(GameSession* s)
{
    cancel_trade(s);
    if (!s->active && !s->logged_in) {
        return;
    }
    if (s->logged_in) {
        broadcast_vip_logout(s);
        leave_party_internal(s);
        leave_all_channels(s);
        leave_game_world(s, 1);
    }
    if (s->active) {
        /* Deliver what is still queued (login errors, the logout map
         * removal ...) before the socket goes away. */
        flush_session_output(s);
    }
    s->out_pending_len = 0;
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
    uint32_t t0 = perf_now_us();
    handle_packet(s, payload, n, now);
    uint32_t elapsed = perf_now_us() - t0;
    perf_add(PERF_PACKETS, elapsed);
    if (n > 0) {
        char detail[64];
        detail[0] = 0;
        if (elapsed >= PERF_SLOW_US && payload[0] == CLIENT_SAY && n > 4) {
            /* the spoken text tells NPC dialogue, spells and commands apart */
            int len = payload[2] | (payload[3] << 8);
            if (len > n - 4) len = n - 4;
            if (len > 60) len = 60;
            memcpy(detail, payload + 4, (size_t)len);
            detail[len] = 0;
        }
        perf_add_opcode(payload[0], elapsed, detail[0] ? detail : 0);
    }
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

static void process_player_conditions(GameSession* s, uint32_t now)
{
    if (!s->active || !s->logged_in || s->dead) return;

    /* Burn condition */
    if (s->burn_ticks > 0 && (int32_t)(now - s->next_burn_ms) >= 0) {
        s->burn_ticks--;
        s->next_burn_ms = now + 3000;
        broadcast_magic_effect(s, s->x, s->y, s->z, EFFECT_FIRE_AREA);
        apply_player_damage(s, s->burn_damage, now);
        if (s->dead) return;
    }

    /* Poison condition */
    if (s->poison_ticks > 0 && (int32_t)(now - s->next_poison_ms) >= 0) {
        s->poison_ticks--;
        s->next_poison_ms = now + 4000;
        broadcast_magic_effect(s, s->x, s->y, s->z, 14); /* poison rings */
        apply_player_damage(s, s->poison_damage, now);
        if (s->poison_ticks % 2 == 0 && s->poison_damage > 1) {
            s->poison_damage--;
        }
        if (s->dead) return;
    }

    /* Energy condition */
    if (s->energy_ticks > 0 && (int32_t)(now - s->next_energy_ms) >= 0) {
        s->energy_ticks--;
        s->next_energy_ms = now + 2500;
        broadcast_magic_effect(s, s->x, s->y, s->z, 11); /* energy sparkles */
        apply_player_damage(s, s->energy_damage, now);
        if (s->dead) return;
    }

    /* Invisibility condition expiration */
    if (s->invisible_until_ms && (int32_t)(now - s->invisible_until_ms) >= 0) {
        s->invisible_until_ms = 0;
        broadcast_outfit(s);
    }

    /* Creature/Item Illusion condition expiration */
    if (s->illusion_until_ms && (int32_t)(now - s->illusion_until_ms) >= 0) {
        s->illusion_until_ms = 0;
        s->illusion_looktype = 0;
        s->illusion_lookitem = 0;
        broadcast_outfit(s);
    }

    /* Magic Shield condition expiration */
    if (s->magic_shield_until_ms && (int32_t)(now - s->magic_shield_until_ms) >= 0) {
        s->magic_shield_until_ms = 0;
        send_icons(s);
    }

    /* Paralyze condition expiration */
    if (s->paralyze_until_ms && (int32_t)(now - s->paralyze_until_ms) >= 0) {
        s->paralyze_until_ms = 0;
        uint16_t old_speed = s->speed;
        s->speed = calculate_player_speed(s);
        if (s->speed != old_speed) {
            broadcast_speed(s);
        }
        send_icons(s);
    }

    /* Haste condition expiration */
    if (s->haste_until_ms && (int32_t)(now - s->haste_until_ms) >= 0) {
        s->haste_until_ms = 0;
        s->haste_speed_bonus = 0;
        uint16_t old_speed = s->speed;
        s->speed = calculate_player_speed(s);
        if (s->speed != old_speed) {
            broadcast_speed(s);
        }
        send_icons(s);
    }

    /* Drunk condition expiration or dwarven ring cure */
    if (s->drunk_until_ms && ((int32_t)(now - s->drunk_until_ms) >= 0 || s->inventory.slots[9].type == ITEM_DWARVEN_RING_ACTIVE)) {
        s->drunk_until_ms = 0;
        send_icons(s);
    }
}

static void process_monster_conditions(GameWorld* world, int slot, uint32_t now)
{
    Monster* m = &world->monsters[slot];
    if (!m->active) return;

    if (m->burn_ticks > 0 && (int32_t)(now - m->next_burn_ms) >= 0) {
        m->burn_ticks--;
        m->next_burn_ms = now + 3000;
        broadcast_magic_effect_world(world, m->x, m->y, m->z, EFFECT_FIRE_AREA);
        uint32_t dmg = m->burn_damage < m->health ? m->burn_damage : m->health;
        m->health -= dmg;
        broadcast_monster_health(world, m);
        broadcast_animated_damage(world, m->x, m->y, m->z, dmg);
        if (m->health == 0) {
            remove_dead_monster(world, slot, 0, now);
            return;
        }
    }

    if (m->poison_ticks > 0 && (int32_t)(now - m->next_poison_ms) >= 0) {
        m->poison_ticks--;
        m->next_poison_ms = now + 4000;
        broadcast_magic_effect_world(world, m->x, m->y, m->z, 14);
        uint32_t dmg = m->poison_damage < m->health ? m->poison_damage : m->health;
        m->health -= dmg;
        if (m->poison_ticks % 2 == 0 && m->poison_damage > 1) {
            m->poison_damage--;
        }
        broadcast_monster_health(world, m);
        broadcast_animated_damage(world, m->x, m->y, m->z, dmg);
        if (m->health == 0) {
            remove_dead_monster(world, slot, 0, now);
            return;
        }
    }

    if (m->energy_ticks > 0 && (int32_t)(now - m->next_energy_ms) >= 0) {
        m->energy_ticks--;
        m->next_energy_ms = now + 2500;
        broadcast_magic_effect_world(world, m->x, m->y, m->z, 11);
        uint32_t dmg = m->energy_damage < m->health ? m->energy_damage : m->health;
        m->health -= dmg;
        broadcast_monster_health(world, m);
        broadcast_animated_damage(world, m->x, m->y, m->z, dmg);
        if (m->health == 0) {
            remove_dead_monster(world, slot, 0, now);
            return;
        }
    }

    if (m->paralyze_until_ms && (int32_t)(now - m->paralyze_until_ms) >= 0) {
        m->paralyze_until_ms = 0;
    }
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

static void turn_monster_toward_pos(GameWorld* world, int slot, int tx, int ty)
{
    Monster* monster = &world->monsters[slot];
    uint8_t dir = calculate_dir_toward(monster->x, monster->y, tx, ty, monster->dir);
    if (monster->dir != dir) {
        monster->dir = dir;
        broadcast_monster_turn(world, slot, dir);
    }
}

static void turn_monster_toward(GameWorld* world, int slot,
                                const GameSession* target)
{
    if (target) {
        turn_monster_toward_pos(world, slot, target->x, target->y);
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
                if ((hide_from_players &&
                     tile_visible_to_any_player(world, x, y, home->z)) ||
                    !tile_walkable_for_creature(world, x, y, home->z) ||
                    tile_has_creature(world, x, y, home->z)) {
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
        MonsterHomeRuntime* runtime = find_monster_home_runtime(world, home_index, 0);
        if (runtime) {
            if (runtime->active_monsters > 0) {
                --runtime->active_monsters;
            }
            if (runtime->active_monsters == 0) {
                memset(runtime, 0, sizeof(*runtime));
            }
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

    /* Reclaim empty active-home slots that are now out of unload range */
    for (int slot = 0; slot < MAX_ACTIVE_MONSTER_HOMES; ++slot) {
        MonsterHomeRuntime* runtime = &world->monster_homes[slot];
        if (!runtime->initialized || runtime->active_monsters > 0) {
            continue;
        }
        const MonsterHomeDefinition* home = monster_home_catalog_at(runtime->home_index);
        if (!home || monster_home_player_distance(
                world, home, MONSTER_HOME_UNLOAD_RANGE) >
                MONSTER_HOME_UNLOAD_RANGE) {
            memset(runtime, 0, sizeof(*runtime));
        }
    }

    /* Activate nearby homes for each online player using O(log N) spatial index */
    for (int p = 0; p < world->session_count; ++p) {
        const GameSession* player = &world->sessions[p];
        if (!player->active || !player->logged_in || player->dead) {
            continue;
        }
        uint16_t min_x = player->x > MONSTER_HOME_ACTIVATION_RANGE
            ? (uint16_t)(player->x - MONSTER_HOME_ACTIVATION_RANGE) : 0;
        uint16_t max_x = (uint16_t)(player->x + MONSTER_HOME_ACTIVATION_RANGE);
        unsigned end_idx = 0;
        unsigned start_idx = monster_home_catalog_z_range(player->z, min_x, max_x, &end_idx);
        for (unsigned i = start_idx; i < end_idx; ++i) {
            const MonsterHomeDefinition* home = monster_home_catalog_at(i);
            if (!home) continue;
            int dy = (int)player->y - (int)home->y;
            if (dy < 0) dy = -dy;
            if (dy > MONSTER_HOME_ACTIVATION_RANGE) {
                continue;
            }
            MonsterHomeRuntime* runtime = find_monster_home_runtime(world, (uint16_t)i, 1);
            if (runtime && !runtime->initialized) {
                runtime->initialized = 1;
                runtime->home_index = (uint16_t)i;
                runtime->initial_spawns_pending = home->maximum;
                runtime->next_spawn_ms = now;
            }
        }
    }

    int16_t rt_distance[MAX_ACTIVE_MONSTER_HOMES];
    for (int r = 0; r < MAX_ACTIVE_MONSTER_HOMES; ++r) {
        MonsterHomeRuntime* runtime = &world->monster_homes[r];
        if (!runtime->initialized) {
            rt_distance[r] = MONSTER_HOME_ACTIVATION_RANGE + 1;
            continue;
        }
        const MonsterHomeDefinition* home = monster_home_catalog_at(runtime->home_index);
        rt_distance[r] = home
            ? (int16_t)monster_home_player_distance(world, home, MONSTER_HOME_ACTIVATION_RANGE)
            : (int16_t)(MONSTER_HOME_ACTIVATION_RANGE + 1);
    }

    int nat_count = natural_monster_count(world);
    int search_slot = 0;
    int spawned_this_tick = 0;
    int failures_this_tick = 0;
    while (nat_count < MAX_NATURAL_MONSTERS && spawned_this_tick < 24) {
        while (search_slot < MAX_MONSTERS && world->monsters[search_slot].active) {
            ++search_slot;
        }
        if (search_slot >= MAX_MONSTERS) {
            break;
        }
        int slot = search_slot;
        int best_rt_slot = -1;
        int best_distance = MONSTER_HOME_ACTIVATION_RANGE + 1;
        for (int r = 0; r < MAX_ACTIVE_MONSTER_HOMES; ++r) {
            int distance = rt_distance[r];
            if (distance > MONSTER_HOME_ACTIVATION_RANGE || distance >= best_distance) {
                continue;
            }
            MonsterHomeRuntime* runtime = &world->monster_homes[r];
            const MonsterHomeDefinition* home = monster_home_catalog_at(runtime->home_index);
            if (!home ||
                runtime->active_monsters >= home->maximum ||
                (runtime->initial_spawns_pending == 0 &&
                 runtime->next_spawn_ms == 0) ||
                (runtime->next_spawn_ms != 0 &&
                 (int32_t)(now - runtime->next_spawn_ms) < 0)) {
                continue;
            }
            best_rt_slot = r;
            best_distance = distance;
        }
        if (best_rt_slot < 0) {
            break;
        }

        MonsterHomeRuntime* runtime = &world->monster_homes[best_rt_slot];
        uint16_t best_home = runtime->home_index;
        const MonsterHomeDefinition* home = monster_home_catalog_at(best_home);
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
                    world, best_home, now);
            }
            if (++failures_this_tick >= 4) {
                break;
            }
            continue;
        }
        initialize_monster_at(world, (uint8_t)slot, type, x, y, home->z,
                              best_home, now);
        ++nat_count;
        ++search_slot;
        ++spawned_this_tick;
        ++runtime->active_monsters;
        if (initial) {
            --runtime->initial_spawns_pending;
            runtime->next_spawn_ms = runtime->initial_spawns_pending
                ? now : 0;
            if (runtime->initial_spawns_pending == 0) {
                schedule_monster_home_respawn(
                    world, best_home, now);
            }
        } else {
            runtime->next_spawn_ms = 0;
            schedule_monster_home_respawn(world, best_home, now);
        }
        trace("monster home %u spawns %s (%u) at %u,%u,%u\n",
               (unsigned)best_home, type->name,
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
    const MonsterDefinition* type = monster && monster->definition
        ? monster->definition : monster_catalog_fallback();
    if (player_is_invisible(player)) {
        if (!type || !type->see_invisible) {
            return 0;
        }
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
            if (value == 0 && best_value == 0) {
                if (best == 0xFF || (uint32_t)(dx + dy) < (uint32_t)(abs((int)monster->x - (int)world->sessions[best].x) + abs((int)monster->y - (int)world->sessions[best].y))) {
                    best = (uint8_t)i;
                }
                continue;
            }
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

static void move_monster_towards_impl(GameWorld* world, int slot,
                                 int target_x, int target_y, int target_z,
                                 uint32_t now, int fleeing);

static void move_monster_towards(GameWorld* world, int slot,
                                 int target_x, int target_y, int target_z,
                                 uint32_t now, int fleeing)
{
    uint32_t t0 = perf_now_us();
    move_monster_towards_impl(world, slot, target_x, target_y, target_z, now, fleeing);
    perf_add(PERF_PATHFIND, perf_now_us() - t0);
}

static void move_monster_towards_impl(GameWorld* world, int slot,
                                 int target_x, int target_y, int target_z,
                                 uint32_t now, int fleeing)
{
    Monster* monster = &world->monsters[slot];
    if ((int32_t)(now - monster->next_step_ms) < 0) {
        return;
    }
    uint32_t step_delay = MONSTER_STEP_MS;
    if (monster->paralyze_until_ms && (int32_t)(monster->paralyze_until_ms - now) > 0) {
        step_delay = MONSTER_STEP_MS * 4u;
    }
    monster->next_step_ms = now + step_delay;
    const MonsterDefinition* type = monster->definition
        ? monster->definition : monster_catalog_fallback();
    int is_distance_fighter = type->distance_fighting;
    if (!fleeing && !is_distance_fighter &&
        positions_adjacent(monster->x, monster->y, monster->z,
                           target_x, target_y, target_z)) {
        turn_monster_toward_pos(world, slot, target_x, target_y);
        return;
    }
    if (monster->z != target_z) {
        return;
    }

    static const int8_t candidates[4][2] = {
        {0, -1}, {1, 0}, {0, 1}, {-1, 0}
    };
    int current_x = monster->x > target_x
        ? monster->x - target_x : target_x - monster->x;
    int current_y = monster->y > target_y
        ? monster->y - target_y : target_y - monster->y;
    int current_distance = current_x > current_y ? current_x : current_y;
    if (!fleeing && is_distance_fighter && current_distance >= 2 && current_distance <= 4) {
        turn_monster_toward_pos(world, slot, target_x, target_y);
        return;
    }
    int keep_away = fleeing || (is_distance_fighter && current_distance <= 1);
    int selected = -1;
    int current_metric = current_x * current_x + current_y * current_y;
    int selected_metric = keep_away ? current_metric : 0x7FFFFFFF;
    const MonsterHomeDefinition* home =
        (monster->home_index < world->monster_home_count)
            ? monster_home_catalog_at(monster->home_index) : 0;

    /* When approaching a target (!keep_away), use a bounded 21x21 BFS around
     * obstacles (boulders, pillars, tables, cave walls) so monsters naturally
     * route around 1- or multi-tile obstacles when a walkable path exists. */
    if (!keep_away) {
        enum { BFS_R = 10, BFS_DIM = 21, BFS_CAP = 441 };
        int8_t first_dir[BFS_DIM][BFS_DIM];
        memset(first_dir, -1, sizeof(first_dir));
        first_dir[BFS_R][BFS_R] = -2;

        int dir_order[4] = {0, 1, 2, 3};
        int dir_dist[4];
        for (int i = 0; i < 4; ++i) {
            int nx = (int)monster->x + candidates[i][0];
            int ny = (int)monster->y + candidates[i][1];
            int dx = nx - target_x;
            int dy = ny - target_y;
            dir_dist[i] = dx * dx + dy * dy;
        }
        for (int i = 0; i < 3; ++i) {
            for (int j = i + 1; j < 4; ++j) {
                if (dir_dist[dir_order[j]] < dir_dist[dir_order[i]]) {
                    int tmp = dir_order[i];
                    dir_order[i] = dir_order[j];
                    dir_order[j] = tmp;
                }
            }
        }

        int pursuit_r = home ? (home->radius > 4 ? (int)home->radius * 3 : 14) : 65535;
        int8_t qx[BFS_CAP];
        int8_t qy[BFS_CAP];
        int qhead = 0, qtail = 0;

        for (int oi = 0; oi < 4; ++oi) {
            int d = dir_order[oi];
            int rx = candidates[d][0];
            int ry = candidates[d][1];
            int nx = (int)monster->x + rx;
            int ny = (int)monster->y + ry;
            if (home) {
                int hdx = abs(nx - (int)home->x);
                int hdy = abs(ny - (int)home->y);
                if (hdx > pursuit_r || hdy > pursuit_r) continue;
            }
            if (!tile_walkable_for_creature(world, nx, ny, monster->z) ||
                tile_has_creature(world, nx, ny, monster->z)) {
                continue;
            }
            int gdx = abs(nx - target_x);
            int gdy = abs(ny - target_y);
            int gdist = gdx > gdy ? gdx : gdy;
            if ((!is_distance_fighter && gdist <= 1) ||
                (is_distance_fighter && gdist >= 2 && gdist <= 4)) {
                selected = d;
                break;
            }
            first_dir[BFS_R + ry][BFS_R + rx] = (int8_t)d;
            qx[qtail] = (int8_t)rx;
            qy[qtail] = (int8_t)ry;
            ++qtail;
        }

        while (qhead < qtail && selected < 0) {
            int rx = qx[qhead];
            int ry = qy[qhead];
            ++qhead;
            int8_t root_dir = first_dir[BFS_R + ry][BFS_R + rx];
            for (int oi = 0; oi < 4; ++oi) {
                int d = dir_order[oi];
                int nrx = rx + candidates[d][0];
                int nry = ry + candidates[d][1];
                if (nrx < -BFS_R || nrx > BFS_R || nry < -BFS_R || nry > BFS_R) {
                    continue;
                }
                if (first_dir[BFS_R + nry][BFS_R + nrx] != -1) {
                    continue;
                }
                int nx = (int)monster->x + nrx;
                int ny = (int)monster->y + nry;
                if (home) {
                    int hdx = abs(nx - (int)home->x);
                    int hdy = abs(ny - (int)home->y);
                    if (hdx > pursuit_r || hdy > pursuit_r) continue;
                }
                if (!tile_walkable_for_creature(world, nx, ny, monster->z) ||
                    tile_has_creature(world, nx, ny, monster->z)) {
                    continue;
                }
                int gdx = abs(nx - target_x);
                int gdy = abs(ny - target_y);
                int gdist = gdx > gdy ? gdx : gdy;
                if ((!is_distance_fighter && gdist <= 1) ||
                    (is_distance_fighter && gdist >= 2 && gdist <= 4)) {
                    selected = (int)root_dir;
                    break;
                }
                first_dir[BFS_R + nry][BFS_R + nrx] = root_dir;
                if (qtail < BFS_CAP) {
                    qx[qtail] = (int8_t)nrx;
                    qy[qtail] = (int8_t)nry;
                    ++qtail;
                }
            }
        }
    }

    if (selected < 0) {
        for (int i = 0; i < 4; ++i) {
            int nx = monster->x + candidates[i][0];
            int ny = monster->y + candidates[i][1];
            if (home) {
                int home_dx = nx - (int)home->x;
                int home_dy = ny - (int)home->y;
                if (home_dx < 0) home_dx = -home_dx;
                if (home_dy < 0) home_dy = -home_dy;
                if (home_dx > home->radius || home_dy > home->radius) {
                    continue;
                }
            }
            if (!tile_walkable_for_creature(world, nx, ny, monster->z) ||
                tile_has_creature(world, nx, ny, monster->z)) {
                continue;
            }
            int distance_x = nx > target_x ? nx - target_x : target_x - nx;
            int distance_y = ny > target_y ? ny - target_y : target_y - ny;
            int metric = distance_x * distance_x + distance_y * distance_y;
            if ((!keep_away && metric < selected_metric) ||
                (keep_away && metric > selected_metric)) {
                selected = i;
                selected_metric = metric;
            }
        }
        if (selected < 0 ||
            (!keep_away && selected_metric >= current_metric)) {
            return;
        }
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

    WorldMapTile m_dest;
    if (get_tile(world, nx, ny, oz, &m_dest)) {
        for (int i = 0; i < m_dest.count; ++i) {
            if (m_dest.items[i].id == 3482) {
                transform_world_item(world, nx, ny, oz, (uint8_t)i, 3482, 3481, now);
                broadcast_tile_refresh(world, nx, ny, oz, 0);
                broadcast_animated_damage(world, nx, ny, oz, 30);
                if (monster->health <= 30) {
                    remove_dead_monster(world, slot, 0, now);
                    return;
                }
                monster->health = (uint16_t)(monster->health - 30);
                break;
            }
            uint16_t tid = m_dest.items[i].id;
            if ((tid >= 2118 && tid <= 2120) || (tid >= 1487 && tid <= 1495)) {
                if (!type->immune_fire) {
                    monster->burn_ticks = 5;
                    monster->burn_damage = 10;
                    monster->next_burn_ms = now + 3000;
                }
            } else if ((tid >= 2123 && tid <= 2125) || (tid >= 1496 && tid <= 1504)) {
                if (!type->immune_poison) {
                    monster->poison_ticks = 8;
                    monster->poison_damage = 5;
                    monster->next_poison_ms = now + 4000;
                }
            } else if (tid == 2127 || (tid >= 1505 && tid <= 1510)) {
                if (!type->immune_energy) {
                    monster->energy_ticks = 4;
                    monster->energy_damage = 25;
                    monster->next_energy_ms = now + 2500;
                }
            }
        }
    }

    for (int fi = 0; fi < world->floor_count; ++fi) {
        if (floor_item_at(&world->floor_items[fi], nx, ny, oz)) {
            uint16_t fid = world->floor_items[fi].item.type;
            if (fid == 3482) {
                world->floor_items[fi].item.type = 3481;
                broadcast_tile_refresh(world, nx, ny, oz, 0);
                broadcast_animated_damage(world, nx, ny, oz, 30);
                if (monster->health <= 30) {
                    remove_dead_monster(world, slot, 0, now);
                    return;
                }
                monster->health = (uint16_t)(monster->health - 30);
                break;
            } else if ((fid >= 2118 && fid <= 2120) || (fid >= 1487 && fid <= 1495)) {
                if (!type->immune_fire) {
                    monster->burn_ticks = 5;
                    monster->burn_damage = 10;
                    monster->next_burn_ms = now + 3000;
                }
            } else if ((fid >= 2123 && fid <= 2125) || (fid >= 1496 && fid <= 1504)) {
                if (!type->immune_poison) {
                    monster->poison_ticks = 8;
                    monster->poison_damage = 5;
                    monster->next_poison_ms = now + 4000;
                }
            } else if (fid == 2127 || (fid >= 1505 && fid <= 1510)) {
                if (!type->immune_energy) {
                    monster->energy_ticks = 4;
                    monster->energy_damage = 25;
                    monster->next_energy_ms = now + 2500;
                }
            }
        }
    }

    if (!fleeing && positions_adjacent(nx, ny, oz, target_x, target_y, target_z)) {
        turn_monster_toward_pos(world, slot, target_x, target_y);
    }
}

static void move_monster_for_target(GameWorld* world, int slot,
                                    GameSession* target, uint32_t now,
                                    int fleeing)
{
    if (target) {
        move_monster_towards(world, slot, target->x, target->y, target->z, now, fleeing);
    }
}

static void monster_attack_monster(GameWorld* world, int attacker_slot,
                                   int victim_slot, uint32_t now)
{
    Monster* attacker = &world->monsters[attacker_slot];
    Monster* victim = &world->monsters[victim_slot];
    if (!attacker->active || !victim->active || attacker->z != victim->z) {
        return;
    }
    if ((int32_t)(now - attacker->next_attack_ms) < 0) {
        return;
    }
    if (!positions_adjacent(attacker->x, attacker->y, attacker->z,
                            victim->x, victim->y, victim->z)) {
        attacker->next_attack_ms = now + MONSTER_STEP_MS;
        return;
    }
    turn_monster_toward_pos(world, attacker_slot, victim->x, victim->y);
    attacker->next_attack_ms = now + COMBAT_INTERVAL_MS;
    const MonsterDefinition* a_type = attacker->definition
        ? attacker->definition : monster_catalog_fallback();
    const MonsterDefinition* v_type = victim->definition
        ? victim->definition : monster_catalog_fallback();
    uint32_t skill = a_type->fist_fighting > 0 ? (uint32_t)a_type->fist_fighting : 0u;
    uint32_t attack = a_type->attack > 0 ? (uint32_t)a_type->attack : 0u;
    uint32_t v_defense = v_type->defend > 0 ? (uint32_t)v_type->defend : 0u;
    uint32_t v_armor = v_type->armor > 0 ? (uint32_t)v_type->armor : 0u;

    CombatDamageResult result = combat_resolve_melee(
        skill, attack, COMBAT_FIGHT_BALANCED,
        v_defense, v_defense + 1u,
        COMBAT_FIGHT_BALANCED, v_armor, 0,
        combat_random_rolls(world));

    if (result.damage > 0) {
        if (attacker->master_slot < world->session_count) {
            victim->damage_by_slot[attacker->master_slot] += result.damage;
        }
        broadcast_magic_effect_world(world, victim->x, victim->y, victim->z, EFFECT_BLOOD);
        broadcast_animated_damage(world, victim->x, victim->y, victim->z, result.damage);
        if (result.damage >= victim->health) {
            GameSession* killer = (attacker->master_slot < world->session_count)
                ? &world->sessions[attacker->master_slot] : 0;
            remove_dead_monster(world, victim_slot, killer, now);
            attacker->summon_target_id = 0;
        } else {
            victim->health -= result.damage;
            broadcast_monster_health(world, victim);
        }
    } else {
        broadcast_magic_effect_world(world, victim->x, victim->y, victim->z, EFFECT_PUFF);
    }
}

static int has_clear_line_of_sight(const GameWorld* world, int x0, int y0, int x1, int y1, int z)
{
    if (x0 == x1 && y0 == y1) return 1;
    int dx = abs(x1 - x0);
    int dy = abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;

    int cur_x = x0;
    int cur_y = y0;

    while (cur_x != x1 || cur_y != y1) {
        int e2 = 2 * err;
        if (e2 > -dy) {
            err -= dy;
            cur_x += sx;
        }
        if (e2 < dx) {
            err += dx;
            cur_y += sy;
        }
        if (cur_x == x1 && cur_y == y1) {
            break;
        }
        if (!tile_is_walkable(world, cur_x, cur_y, z)) {
            return 0;
        }
    }
    return 1;
}

static void apply_monster_spell_damage_at(GameWorld* world, Monster* caster,
                                         int x, int y, int z,
                                         uint32_t damage, uint16_t damage_type,
                                         uint32_t now)
{
    if (!world || damage == 0) return;
    if (tile_is_protection_zone(world, x, y, z)) return;

    GameSession* victim_p = find_player_at(world, x, y, z);
    if (victim_p && victim_p->active && victim_p->logged_in && !victim_p->dead) {
        uint32_t final_dmg = damage;
        if (damage_type == 1) {
            InventoryCombatStats def_stats = inventory_combat_stats(&victim_p->inventory);
            if (def_stats.armor > 0 && final_dmg > 0) {
                uint32_t arm_red = (def_stats.armor / 2u) + (world_random(world) % (def_stats.armor / 2u + 1u));
                final_dmg = (final_dmg > arm_red) ? (final_dmg - arm_red) : 0u;
            }
        }
        if (final_dmg > 0) {
            apply_player_damage(victim_p, final_dmg, now);
        } else {
            broadcast_magic_effect(victim_p, victim_p->x, victim_p->y, victim_p->z, EFFECT_PUFF);
        }
        return;
    }
    int mslot = -1;
    Monster* victim_m = find_monster_at(world, x, y, z, &mslot);
    if (victim_m && victim_m != caster && victim_m->active) {
        if (victim_m->master_slot < world->session_count) {
            uint32_t dealt = damage < victim_m->health ? damage : victim_m->health;
            victim_m->health -= dealt;
            broadcast_monster_health(world, victim_m);
            broadcast_animated_damage(world, victim_m->x, victim_m->y, victim_m->z, dealt);
            if (victim_m->health == 0) {
                remove_dead_monster(world, mslot, 0, now);
            }
        }
    }
}

static void spawn_magic_field(GameWorld* world, int x, int y, int z, uint16_t field_id)
{
    if (tile_is_protection_zone(world, x, y, z) || !tile_is_walkable(world, x, y, z)) {
        return;
    }
    for (int fi = 0; fi < world->floor_count; ++fi) {
        if (floor_item_at(&world->floor_items[fi], x, y, z)) {
            uint16_t tid = world->floor_items[fi].item.type;
            if ((tid >= 1487 && tid <= 1510) || (tid >= 2118 && tid <= 2127)) {
                world->floor_items[fi].item.type = field_id;
                world->floor_items[fi].item.subtype = 0;
                broadcast_tile_refresh(world, x, y, z, 0);
                return;
            }
        }
    }
    if (world->floor_count < FLOOR_ITEM_CAPACITY) {
        FloorItem* fi = &world->floor_items[world->floor_count++];
        fi->x = (uint16_t)x;
        fi->y = (uint16_t)y;
        fi->z = (uint8_t)z;
        fi->item.type = field_id;
        fi->item.subtype = 0;
        fi->item.container = INVENTORY_NO_CONTAINER;
        fi->item.expires_at_ms = 0;
        fi->item.action_id = 0;
        if (z >= 0 && z < 16) {
            world->floor_z_mask |= (uint16_t)(1u << z);
            world->floor_hash_mask |= spatial_tile_bit(x, y);
        }
        broadcast_tile_refresh(world, x, y, z, 0);
    }
}

static void apply_monster_spell_conditions_to_player(GameSession* target_p,
                                                     const MonsterSpellDefinition* spell,
                                                     uint32_t now)
{
    if (!target_p || !target_p->active || !target_p->logged_in || target_p->dead || !spell) {
        return;
    }
    if (tile_is_protection_zone(target_p->world, target_p->x, target_p->y, target_p->z)) {
        return;
    }
    uint32_t dur_ms = (uint32_t)(spell->duration_sec ? spell->duration_sec : 10u) * 1000u;
    if (spell->speed_delta < 0) {
        target_p->paralyze_until_ms = now + dur_ms;
        target_p->haste_until_ms = 0;
        target_p->haste_speed_bonus = 0;
        target_p->speed = calculate_player_speed(target_p);
        broadcast_speed(target_p);
        send_icons(target_p);
    }
    if (spell->is_drunken) {
        if (target_p->inventory.slots[9].type != ITEM_DWARVEN_RING_ACTIVE) {
            target_p->drunk_until_ms = now + dur_ms;
            send_icons(target_p);
        }
    }
    if (spell->is_outfit && (spell->outfit_looktype != 0 || spell->outfit_lookitem != 0)) {
        target_p->illusion_until_ms = now + dur_ms;
        target_p->illusion_looktype = spell->outfit_looktype;
        target_p->illusion_lookitem = spell->outfit_lookitem;
        memset(target_p->illusion_colors, 0, sizeof(target_p->illusion_colors));
        broadcast_outfit(target_p);
    }
}

static void monster_act(GameWorld* world, Monster* monster,
                        GameSession* victim, uint32_t now, int fleeing)
{
    if ((int32_t)(now - monster->next_attack_ms) < 0) {
        return;
    }
    const MonsterDefinition* type = monster->definition
        ? monster->definition : monster_catalog_fallback();
    int slot = (int)(monster - world->monsters);

    /* 1. Self-healing and Actor condition spells (haste/outfit/invisibility) */
    for (int s = 0; s < type->spell_count; ++s) {
        const MonsterSpellDefinition* spell = &type->spells[s];
        if (spell->target_type == MONSTER_SPELL_TARGET_ACTOR) {
            if (spell->is_healing && monster->health < (uint32_t)type->hit_points) {
                if ((world_random(world) % (spell->chance > 0 ? spell->chance : 1u)) == 0) {
                    uint32_t heal = spell->min_value;
                    if (spell->max_value > spell->min_value) {
                        heal += world_random(world) % (spell->max_value - spell->min_value + 1u);
                    }
                    monster->health += heal;
                    if (monster->health > (uint32_t)type->hit_points) {
                        monster->health = (uint32_t)type->hit_points;
                    }
                    if (spell->effect != 0) {
                        broadcast_magic_effect_world(world, monster->x, monster->y, monster->z, spell->effect);
                    }
                    broadcast_monster_health(world, monster);
                    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
                    return;
                }
            } else if (!spell->is_healing && (spell->speed_delta > 0 || spell->is_outfit)) {
                if ((world_random(world) % (spell->chance > 0 ? spell->chance : 1u)) == 0) {
                    if (spell->effect != 0) {
                        broadcast_magic_effect_world(world, monster->x, monster->y, monster->z, spell->effect);
                    }
                    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
                    return;
                }
            }
        }
    }

    /* 2. Monster Summons (Origin -> Summon) */
    if (!fleeing && victim) {
        for (int s = 0; s < type->spell_count; ++s) {
            const MonsterSpellDefinition* spell = &type->spells[s];
            if (spell->target_type == MONSTER_SPELL_TARGET_ORIGIN && spell->is_summon) {
                uint8_t current_count = 0;
                for (int sm = 0; sm < MAX_MONSTERS; ++sm) {
                    if (world->monsters[sm].active &&
                        world->monsters[sm].master_monster_slot == (uint8_t)slot &&
                        world->monsters[sm].definition &&
                        world->monsters[sm].definition->race_number == spell->summon_race) {
                        current_count++;
                    }
                }
                if (current_count < spell->summon_max && ((world_random(world) % (spell->chance > 0 ? spell->chance : 1u)) == 0)) {
                    int free_slot = -1;
                    for (int sm = 0; sm < MAX_MONSTERS; ++sm) {
                        if (!world->monsters[sm].active) {
                            free_slot = sm;
                            break;
                        }
                    }
                    if (free_slot >= 0) {
                        uint16_t sx = monster->x;
                        uint16_t sy = monster->y;
                        if (find_adjacent_walkable(world, monster->x, monster->y, monster->z, &sx, &sy)) {
                            const MonsterDefinition* sdef = monster_catalog_find_race(spell->summon_race);
                            if (!sdef) sdef = monster_catalog_fallback();
                            initialize_monster_at(world, (uint8_t)free_slot, sdef, sx, sy, monster->z, MONSTER_HOME_NONE, now);
                            world->monsters[free_slot].master_slot = 0xFF;
                            world->monsters[free_slot].master_monster_slot = (uint8_t)slot;
                            world->monsters[free_slot].target_slot = monster->target_slot;
                            broadcast_magic_effect_world(world, sx, sy, monster->z, spell->effect ? spell->effect : 13);
                            monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
                            return;
                        }
                    }
                }
            }
        }
    }

    /* Fleeing creatures do not perform offensive attacks */
    if (fleeing || !victim) {
        monster->next_attack_ms = now + MONSTER_STEP_MS;
        return;
    }

    int cur_dx = monster->x > victim->x ? monster->x - victim->x : victim->x - monster->x;
    int cur_dy = monster->y > victim->y ? monster->y - victim->y : victim->y - monster->y;
    int dist = cur_dx > cur_dy ? cur_dx : cur_dy;
    int adjacent = positions_adjacent(monster->x, monster->y, monster->z,
                                      victim->x, victim->y, victim->z);

    /* 3. Offensive spells and ranged attacks (Victim, Destination, Angle, Origin) */
    for (int s = 0; s < type->spell_count; ++s) {
        const MonsterSpellDefinition* spell = &type->spells[s];
        if (spell->target_type == MONSTER_SPELL_TARGET_VICTIM) {
            if (dist <= spell->range && dist > 0 &&
                has_clear_line_of_sight(world, monster->x, monster->y, victim->x, victim->y, monster->z)) {
                int should_shoot = (type->distance_fighting && dist > 1) || ((world_random(world) % (spell->chance > 0 ? spell->chance : 1u)) == 0);
                if (should_shoot) {
                    turn_monster_toward(world, slot, victim);
                    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
                    if (spell->missile != 0) {
                        broadcast_distance_shoot_world(world, monster->x, monster->y, monster->z,
                                                        victim->x, victim->y, victim->z, spell->missile);
                    }
                    if (spell->effect != 0) {
                        broadcast_magic_effect_world(world, victim->x, victim->y, victim->z, spell->effect);
                    }
                    apply_monster_spell_conditions_to_player(victim, spell, now);
                    if (spell->max_value > 0) {
                        uint32_t dmg = spell->min_value;
                        if (spell->max_value > spell->min_value) {
                            dmg += world_random(world) % (spell->max_value - spell->min_value + 1u);
                        }
                        apply_monster_spell_damage_at(world, monster, victim->x, victim->y, victim->z, dmg, spell->damage_type, now);
                    }
                    return;
                }
            }
        } else if (spell->target_type == MONSTER_SPELL_TARGET_DESTINATION) {
            if (dist <= spell->range && dist > 0 &&
                has_clear_line_of_sight(world, monster->x, monster->y, victim->x, victim->y, monster->z)) {
                if ((world_random(world) % (spell->chance > 0 ? spell->chance : 1u)) == 0) {
                    turn_monster_toward(world, slot, victim);
                    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
                    if (spell->missile != 0) {
                        broadcast_distance_shoot_world(world, monster->x, monster->y, monster->z,
                                                        victim->x, victim->y, victim->z, spell->missile);
                    }
                    if (spell->effect != 0) {
                        broadcast_magic_effect_world(world, victim->x, victim->y, victim->z, spell->effect);
                    }
                    if (spell->is_field) {
                        uint16_t fid = (spell->field_type == 1) ? 1487 : ((spell->field_type == 2) ? 1496 : 1505);
                        spawn_magic_field(world, victim->x, victim->y, victim->z, fid);
                    }
                    if (spell->max_value > 0) {
                        uint32_t dmg = spell->min_value;
                        if (spell->max_value > spell->min_value) {
                            dmg += world_random(world) % (spell->max_value - spell->min_value + 1u);
                        }
                        if (spell->radius > 0) {
                            for (int dy = -1; dy <= 1; ++dy) {
                                for (int dx = -1; dx <= 1; ++dx) {
                                    int tx = victim->x + dx;
                                    int ty = victim->y + dy;
                                    if (tile_is_walkable(world, tx, ty, monster->z)) {
                                        apply_monster_spell_damage_at(world, monster, tx, ty, monster->z, dmg, spell->damage_type, now);
                                    }
                                }
                            }
                        } else {
                            apply_monster_spell_damage_at(world, monster, victim->x, victim->y, victim->z, dmg, spell->damage_type, now);
                        }
                    }
                    return;
                }
            }
        } else if (spell->target_type == MONSTER_SPELL_TARGET_ANGLE) {
            if (dist <= spell->range && dist > 0) {
                if ((world_random(world) % (spell->chance > 0 ? spell->chance : 1u)) == 0) {
                    turn_monster_toward(world, slot, victim);
                    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
                    int dir = monster->dir;
                    int fwd_x = (dir == DIR_EAST) ? 1 : ((dir == DIR_WEST) ? -1 : 0);
                    int fwd_y = (dir == DIR_SOUTH) ? 1 : ((dir == DIR_NORTH) ? -1 : 0);
                    int side_x = (dir == DIR_NORTH || dir == DIR_SOUTH) ? 1 : 0;
                    int side_y = (dir == DIR_EAST || dir == DIR_WEST) ? 1 : 0;
                    int max_range = spell->range > 0 ? (spell->range > 6 ? 6 : spell->range) : 4;
                    for (int step = 1; step <= max_range; ++step) {
                        int cx = monster->x + fwd_x * step;
                        int cy = monster->y + fwd_y * step;
                        if (!tile_is_walkable(world, cx, cy, monster->z)) {
                            break;
                        }
                        if (spell->effect != 0) {
                            broadcast_magic_effect_world(world, cx, cy, monster->z, spell->effect);
                        }
                        GameSession* vp = find_player_at(world, cx, cy, monster->z);
                        if (vp) {
                            apply_monster_spell_conditions_to_player(vp, spell, now);
                        }
                        if (spell->max_value > 0) {
                            uint32_t dmg = spell->min_value;
                            if (spell->max_value > spell->min_value) {
                                dmg += world_random(world) % (spell->max_value - spell->min_value + 1u);
                            }
                            apply_monster_spell_damage_at(world, monster, cx, cy, monster->z, dmg, spell->damage_type, now);
                        }

                        if (step >= 2) {
                            for (int sign = -1; sign <= 1; sign += 2) {
                                int sx = cx + side_x * sign;
                                int sy = cy + side_y * sign;
                                if (tile_is_walkable(world, sx, sy, monster->z)) {
                                    if (spell->effect != 0) {
                                        broadcast_magic_effect_world(world, sx, sy, monster->z, spell->effect);
                                    }
                                    GameSession* svp = find_player_at(world, sx, sy, monster->z);
                                    if (svp) {
                                        apply_monster_spell_conditions_to_player(svp, spell, now);
                                    }
                                    if (spell->max_value > 0) {
                                        uint32_t dmg = spell->min_value;
                                        if (spell->max_value > spell->min_value) {
                                            dmg += world_random(world) % (spell->max_value - spell->min_value + 1u);
                                        }
                                        apply_monster_spell_damage_at(world, monster, sx, sy, monster->z, dmg, spell->damage_type, now);
                                    }
                                }
                            }
                        }
                    }
                    return;
                }
            }
        } else if (spell->target_type == MONSTER_SPELL_TARGET_ORIGIN && !spell->is_summon) {
            if (dist <= spell->range) {
                if ((world_random(world) % (spell->chance > 0 ? spell->chance : 1u)) == 0) {
                    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
                    int rad = spell->range > 0 ? (spell->range > 4 ? 4 : spell->range) : 1;
                    if (spell->effect != 0) {
                        broadcast_magic_effect_world(world, monster->x, monster->y, monster->z, spell->effect);
                    }
                    for (int dy = -rad; dy <= rad; ++dy) {
                        for (int dx = -rad; dx <= rad; ++dx) {
                            if (dx == 0 && dy == 0) continue;
                            int tx = monster->x + dx;
                            int ty = monster->y + dy;
                            if (tile_is_walkable(world, tx, ty, monster->z) &&
                                (dx * dx + dy * dy <= rad * rad)) {
                                if (spell->effect != 0) {
                                    broadcast_magic_effect_world(world, tx, ty, monster->z, spell->effect);
                                }
                                GameSession* vp = find_player_at(world, tx, ty, monster->z);
                                if (vp) {
                                    apply_monster_spell_conditions_to_player(vp, spell, now);
                                }
                                if (spell->max_value > 0) {
                                    uint32_t dmg = spell->min_value;
                                    if (spell->max_value > spell->min_value) {
                                        dmg += world_random(world) % (spell->max_value - spell->min_value + 1u);
                                    }
                                    apply_monster_spell_damage_at(world, monster, tx, ty, monster->z, dmg, spell->damage_type, now);
                                }
                            }
                        }
                    }
                    return;
                }
            }
        }
    }

    /* 4. Melee combat if adjacent */
    if (!adjacent) {
        monster->next_attack_ms = now + MONSTER_STEP_MS;
        return;
    }
    turn_monster_toward(world, slot, victim);
    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
    if (type->fist_fighting <= 0) {
        return;
    }
    uint32_t skill = (uint32_t)type->fist_fighting;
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

struct RaidMonsterSpawn {
    const char* name;
    int count;
};

struct RaidDefinition {
    const char* name;
    const char* warning_text;
    uint16_t center_x;
    uint16_t center_y;
    uint8_t center_z;
    RaidMonsterSpawn spawns[6];
};

static const RaidDefinition g_world_raids[] = {
    {
        "rats",
        "Rat Plague! The sewers and streets are overrun with hungry rats!",
        32360, 32215, 7,
        {
            {"cave rat", 4},
            {"rat", 4},
            {0, 0},
            {0, 0},
            {0, 0},
            {0, 0}
        }
    },
    {
        "orcs",
        "Orc Invasion! War horns echo as the orc horde advances!",
        32390, 32280, 7,
        {
            {"orc", 2},
            {"orc spearman", 2},
            {"orc warrior", 2},
            {"orc berserker", 1},
            {"orc shaman", 1},
            {"orc warlord", 1}
        }
    },
    {
        "undead",
        "The Undead Army arises! Restless bones stir in the shadows!",
        32420, 32080, 7,
        {
            {"skeleton", 3},
            {"ghoul", 2},
            {"crypt shambler", 1},
            {"mummy", 1},
            {"demon skeleton", 1},
            {0, 0}
        }
    },
    {
        "demodras",
        "The ancient dragon Demodras has awakened!",
        32750, 32250, 7,
        {
            {"demodras", 1},
            {"dragon", 2},
            {0, 0},
            {0, 0},
            {0, 0},
            {0, 0}
        }
    },
    {
        "orshabaal",
        "Orshabaal has been summoned from the dark depths!",
        32780, 32280, 7,
        {
            {"orshabaal", 1},
            {"demon", 2},
            {0, 0},
            {0, 0},
            {0, 0},
            {0, 0}
        }
    }
};

static int trigger_evt_raid(GameWorld* world, const char* name, uint32_t now)
{
    if (!name || !name[0]) return 0;
    for (const char* p = name; *p; ++p) {
        if (*p == '/' || *p == '\\' || *p == '.') return 0;
    }
    char path[256];
    snprintf(path, sizeof(path), "data/realots-map/mon/%s.evt", name);
    FILE* f = fopen(path, "rb");
    if (!f) {
        snprintf(path, sizeof(path), "../data/realots-map/mon/%s.evt", name);
        f = fopen(path, "rb");
    }
    if (!f) return 0;

    char line[512];
    uint16_t cur_x = 0, cur_y = 0;
    uint8_t cur_z = 7;
    int spread = 6;
    int cur_race = 0;
    int broadcast_sent = 0;
    int spawned_total = 0;

    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '#' || *p == '\r' || *p == '\n' || *p == 0) continue;

        if (strncmp(p, "Message", 7) == 0) {
            const char* q1 = strchr(p, '"');
            if (q1) {
                ++q1;
                const char* q2 = strchr(q1, '"');
                if (q2 && q2 > q1) {
                    char msg[256];
                    size_t len = (size_t)(q2 - q1);
                    if (len >= sizeof(msg)) len = sizeof(msg) - 1;
                    memcpy(msg, q1, len);
                    msg[len] = 0;
                    broadcast_server_message(world, 0x12, msg);
                    broadcast_sent = 1;
                }
            }
        } else if (strncmp(p, "Position", 8) == 0) {
            const char* br = strchr(p, '[');
            unsigned px = 0, py = 0, pz = 7;
            if (br && sscanf(br, "[%u,%u,%u]", &px, &py, &pz) == 3) {
                cur_x = (uint16_t)px;
                cur_y = (uint16_t)py;
                cur_z = (uint8_t)pz;
            }
        } else if (strncmp(p, "Spread", 6) == 0) {
            const char* eq = strchr(p, '=');
            if (eq) {
                spread = atoi(eq + 1);
                if (spread < 1) spread = 1;
                if (spread > 15) spread = 15;
            }
        } else if (strncmp(p, "Race", 4) == 0) {
            const char* eq = strchr(p, '=');
            if (eq) cur_race = atoi(eq + 1);
        } else if (strncmp(p, "Count", 5) == 0) {
            const char* eq = strchr(p, '=');
            int cmin = 1, cmax = 1;
            if (eq) {
                const char* par = strchr(eq, '(');
                if (par && sscanf(par, "(%d,%d)", &cmin, &cmax) == 2) {
                    if (cmax < cmin) cmax = cmin;
                } else {
                    cmin = cmax = atoi(eq + 1);
                }
            }
            if (cur_race > 0 && cur_x > 0 && cur_y > 0) {
                const MonsterDefinition* mdef = monster_catalog_find_race((uint16_t)cur_race);
                if (mdef) {
                    int count = cmin;
                    if (cmax > cmin) {
                        count = cmin + (int)(world_random(world) % (uint32_t)(cmax - cmin + 1));
                    }
                    if (count > 8) count = 8;
                    for (int c = 0; c < count; ++c) {
                        int free_slot = -1;
                        for (int m = 0; m < MAX_MONSTERS; ++m) {
                            if (!world->monsters[m].active) {
                                free_slot = m;
                                break;
                            }
                        }
                        if (free_slot < 0) break;
                        for (int attempt = 0; attempt < 24; ++attempt) {
                            int dx = (int)(world_random(world) % (uint32_t)(spread * 2 + 1)) - spread;
                            int dy = (int)(world_random(world) % (uint32_t)(spread * 2 + 1)) - spread;
                            int tx = (int)cur_x + dx;
                            int ty = (int)cur_y + dy;
                            if (tx >= 0 && tx <= 65535 && ty >= 0 && ty <= 65535 &&
                                tile_is_walkable(world, tx, ty, cur_z) &&
                                !tile_has_creature_at(world, tx, ty, cur_z) &&
                                !tile_is_protection_zone(world, tx, ty, cur_z)) {
                                initialize_monster_at(world, (uint8_t)free_slot, mdef, (uint16_t)tx, (uint16_t)ty, cur_z, MONSTER_HOME_NONE, now);
                                broadcast_magic_effect_world(world, (uint16_t)tx, (uint16_t)ty, cur_z, EFFECT_PUFF);
                                spawned_total++;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    fclose(f);
    if (spawned_total > 0 && !broadcast_sent) {
        char msg[128];
        snprintf(msg, sizeof(msg), "Raid event '%s' has begun!", name);
        broadcast_server_message(world, 0x12, msg);
    }
    return spawned_total > 0;
}

int trigger_world_raid(GameWorld* world, const char* name, uint32_t now)
{
    if (!world) return 0;
    const RaidDefinition* raid = 0;
    if (!name || strcmp(name, "random") == 0) {
        size_t count = sizeof(g_world_raids) / sizeof(g_world_raids[0]);
        raid = &g_world_raids[world_random(world) % count];
    } else {
        for (size_t i = 0; i < sizeof(g_world_raids) / sizeof(g_world_raids[0]); ++i) {
            if (strcasecmp(g_world_raids[i].name, name) == 0) {
                raid = &g_world_raids[i];
                break;
            }
        }
        if (!raid) {
            return trigger_evt_raid(world, name, now);
        }
    }
    if (!raid) return 0;

    uint16_t cx = raid->center_x;
    uint16_t cy = raid->center_y;
    uint8_t cz = raid->center_z;

    broadcast_server_message(world, 0x12, raid->warning_text);

    int spawned_total = 0;
    for (size_t s = 0; s < 6; ++s) {
        if (!raid->spawns[s].name) break;
        const MonsterDefinition* mdef = monster_catalog_find_name(raid->spawns[s].name);
        if (!mdef && (strcasecmp(raid->spawns[s].name, "rat") == 0 ||
                      strcasecmp(raid->spawns[s].name, "cave rat") == 0)) {
            mdef = monster_catalog_fallback();
        }
        if (!mdef) continue;

        for (int c = 0; c < raid->spawns[s].count; ++c) {
            int free_slot = -1;
            for (int m = 0; m < MAX_MONSTERS; ++m) {
                if (!world->monsters[m].active) {
                    free_slot = m;
                    break;
                }
            }
            if (free_slot < 0) break;

            uint16_t sx = cx, sy = cy;
            int found_pos = 0;
            for (int attempt = 0; attempt < 32; ++attempt) {
                int dx = (int)(world_random(world) % 15) - 7;
                int dy = (int)(world_random(world) % 15) - 7;
                int tx = (int)cx + dx;
                int ty = (int)cy + dy;
                if (tx >= 0 && tx <= 65535 && ty >= 0 && ty <= 65535 &&
                    tile_is_walkable(world, tx, ty, cz) &&
                    !tile_has_creature_at(world, tx, ty, cz) &&
                    !tile_is_protection_zone(world, tx, ty, cz)) {
                    sx = (uint16_t)tx;
                    sy = (uint16_t)ty;
                    found_pos = 1;
                    break;
                }
            }
            if (found_pos) {
                initialize_monster_at(world, (uint8_t)free_slot, mdef, sx, sy, cz, MONSTER_HOME_NONE, now);
                broadcast_magic_effect_world(world, sx, sy, cz, EFFECT_PUFF);
                spawned_total++;
            }
        }
    }
    return spawned_total > 0;
}

static uint32_t g_perf_monster_ai_start;

static void game_world_tick_impl(GameWorld* world, uint32_t now);

void game_world_tick(GameWorld* world, uint32_t now)
{
    uint32_t t0 = perf_now_us();
    g_perf_monster_ai_start = 0;
    game_world_tick_impl(world, now);
    uint32_t t1 = perf_now_us();
    if (g_perf_monster_ai_start) {
        perf_add(PERF_MONSTER_AI, t1 - g_perf_monster_ai_start);
        if (g_perf_monster_ai_start - t0 >= PERF_SLOW_US) {
            printf("[PERF] slow world tick: %lu ms before monster AI (homes/decay)\n",
                   (unsigned long)((g_perf_monster_ai_start - t0) / 1000u));
        }
    }
    if (t1 - t0 >= PERF_SLOW_US) {
        printf("[PERF] slow world tick: %lu ms total\n", (unsigned long)((t1 - t0) / 1000u));
    }
    perf_add(PERF_WORLD_TICK, t1 - t0);
}

static void game_world_tick_impl(GameWorld* world, uint32_t now)
{
    if (!world) {
        return;
    }
    if (world->next_raid_ms && (int32_t)(now - world->next_raid_ms) >= 0) {
        world->next_raid_ms = now + (30 * 60 * 1000);
        trigger_world_raid(world, "random", now);
    }
    static uint32_t s_last_npc_focus_ms = 0;
    if ((int32_t)(now - s_last_npc_focus_ms) >= 500) {
        s_last_npc_focus_ms = now;
        release_stale_npc_focus(world, now);
    }
    process_item_decay(world, now);
    int item_change_cleared = 0;
    for (int i = 0; i < (int)world->item_change_limit; ++i) {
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
            item_change_cleared = 1;
        } else {
            change->current_id = target;
            change->expires_at_ms = world_item_change_deadline(
                now, world_map_total_expire_time(target));
        }
        broadcast_tile_refresh(world, x, y, z, 0);
    }
    if (item_change_cleared) {
        recalc_item_change_limit(world);
    }
    process_monster_homes(world, now);

    uint16_t active_player_z_mask = 0;
    for (int pi = 0; pi < world->session_count; ++pi) {
        const GameSession* p = &world->sessions[pi];
        if (p->active && p->logged_in && !p->dead && p->z < 16) {
            active_player_z_mask |= (uint16_t)(1u << p->z);
        }
    }

    g_perf_monster_ai_start = perf_now_us();
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster* monster = &world->monsters[i];
        if (!monster->active) {
            continue;
        }
        process_monster_conditions(world, i, now);
        if (!monster->active) {
            continue;
        }
        if (monster->master_slot == 0xFF && monster->master_monster_slot == 0xFF &&
            monster->z < 16 && !(active_player_z_mask & (1u << monster->z))) {
            monster->target_slot = 0xFF;
            if ((int32_t)(now - monster->next_ai_ms) >= 0) {
                monster->next_ai_ms = now + MONSTER_AI_INTERVAL_MS;
            }
            continue;
        }
        const MonsterDefinition* m_type = monster->definition
            ? monster->definition : monster_catalog_fallback();
        if (m_type->talk_count > 0 && (int32_t)(now - monster->next_yell_ms) >= 0) {
            monster->next_yell_ms = now + 3000u + (world_random(world) % 2500u);
            uint8_t talk_idx = (uint8_t)(world_random(world) % m_type->talk_count);
            broadcast_monster_speech(world, monster, m_type->talk_words[talk_idx], m_type->talk_is_yell[talk_idx]);
        }
        if (monster->master_slot != 0xFF) {
            /* Summon AI: follow master, attack master's target or enemies attacking master */
            if (monster->master_slot >= world->session_count) {
                remove_dead_monster(world, i, 0, now);
                continue;
            }
            GameSession* master = &world->sessions[monster->master_slot];
            if (!master->active || !master->logged_in || master->dead) {
                remove_dead_monster(world, i, 0, now);
                continue;
            }
            if ((int32_t)(now - monster->next_ai_ms) >= 0) {
                monster->next_ai_ms = now + MONSTER_AI_INTERVAL_MS;
            }
            int m_dist_x = monster->x > master->x ? monster->x - master->x : master->x - monster->x;
            int m_dist_y = monster->y > master->y ? monster->y - master->y : master->y - monster->y;
            if (monster->z != master->z || m_dist_x > 15 || m_dist_y > 15) {
                uint16_t adj_x = master->x, adj_y = master->y;
                find_adjacent_walkable(world, master->x, master->y, master->z, &adj_x, &adj_y);
                teleport_monster(world, i, adj_x, adj_y, master->z);
                continue;
            }
            if ((int32_t)(now - monster->next_step_ms) < 0 &&
                (int32_t)(now - monster->next_attack_ms) < 0) {
                continue;
            }
            if (master->attack_target_id != 0) {
                monster->summon_target_id = master->attack_target_id;
            }
            int enemy_slot = -1;
            if (monster->summon_target_id != 0) {
                for (int j = 0; j < MAX_MONSTERS; ++j) {
                    if (world->monsters[j].active && world->monsters[j].id == monster->summon_target_id) {
                        if (world->monsters[j].z == monster->z) {
                            enemy_slot = j;
                        }
                        break;
                    }
                }
                if (enemy_slot < 0) {
                    monster->summon_target_id = 0;
                }
            }
            if (monster->summon_target_id == 0) {
                for (int j = 0; j < MAX_MONSTERS; ++j) {
                    Monster* other = &world->monsters[j];
                    if (other->active && other->master_slot == 0xFF && other->z == monster->z &&
                        other->target_slot == monster->master_slot) {
                        enemy_slot = j;
                        monster->summon_target_id = other->id;
                        break;
                    }
                }
            }
            if (enemy_slot >= 0) {
                Monster* enemy = &world->monsters[enemy_slot];
                move_monster_towards(world, i, enemy->x, enemy->y, enemy->z, now, 0);
                const MonsterDefinition* type = monster->definition
                    ? monster->definition : monster_catalog_fallback();
                if (monster->active && type->fist_fighting > 0) {
                    monster_attack_monster(world, i, enemy_slot, now);
                }
            } else {
                if ((int32_t)(now - monster->next_attack_ms) >= 0) {
                    monster->next_attack_ms = now + COMBAT_INTERVAL_MS;
                }
                if (!positions_adjacent(monster->x, monster->y, monster->z,
                                        master->x, master->y, master->z)) {
                    move_monster_towards(world, i, master->x, master->y, master->z, now, 0);
                } else {
                    turn_monster_toward(world, i, master);
                    if ((int32_t)(now - monster->next_step_ms) >= 0) {
                        monster->next_step_ms = now + MONSTER_STEP_MS;
                    }
                }
            }
            continue;
        }

        if (monster->master_monster_slot != 0xFF) {
            /* Monster minion AI: follow master monster and attack master's target */
            if (monster->master_monster_slot >= MAX_MONSTERS ||
                !world->monsters[monster->master_monster_slot].active) {
                broadcast_magic_effect_world(world, monster->x, monster->y, monster->z, EFFECT_PUFF);
                remove_dead_monster(world, i, 0, now);
                continue;
            }
            if ((int32_t)(now - monster->next_ai_ms) >= 0) {
                monster->next_ai_ms = now + MONSTER_AI_INTERVAL_MS;
            }
            Monster* master_m = &world->monsters[monster->master_monster_slot];
            if (master_m->target_slot < world->session_count) {
                monster->target_slot = master_m->target_slot;
            } else {
                monster->target_slot = 0xFF;
            }
            if (monster->target_slot < world->session_count &&
                monster_can_target_player(monster, &world->sessions[monster->target_slot])) {
                GameSession* target = &world->sessions[monster->target_slot];
                int fleeing = monster_is_fleeing(monster);
                move_monster_for_target(world, i, target, now, fleeing);
                if (monster->active) {
                    monster_act(world, monster, target, now, fleeing);
                }
            } else {
                int mm_dist_x = monster->x > master_m->x ? monster->x - master_m->x : master_m->x - monster->x;
                int mm_dist_y = monster->y > master_m->y ? monster->y - master_m->y : master_m->y - monster->y;
                if (monster->z != master_m->z || mm_dist_x > 15 || mm_dist_y > 15) {
                    uint16_t adj_x = master_m->x, adj_y = master_m->y;
                    find_adjacent_walkable(world, master_m->x, master_m->y, master_m->z, &adj_x, &adj_y);
                    teleport_monster(world, i, adj_x, adj_y, master_m->z);
                } else if (!positions_adjacent(monster->x, monster->y, monster->z, master_m->x, master_m->y, master_m->z)) {
                    move_monster_towards(world, i, master_m->x, master_m->y, master_m->z, now, 0);
                } else {
                    turn_monster_toward_pos(world, i, master_m->x, master_m->y);
                }
            }
            continue;
        }

        /* Wild monster AI */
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
        if (monster->target_slot >= world->session_count) {
            continue;
        }
        GameSession* target = &world->sessions[monster->target_slot];
        int fleeing = monster_is_fleeing(monster);
        move_monster_for_target(world, i, target, now, fleeing);
        if (monster->active) {
            monster_act(world, monster, target, now, fleeing);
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
    for (int i = 0; i < (int)world->item_change_limit; ++i) {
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
        if (monster->target_slot < world->session_count || monster->master_slot != 0xFF) {
            int32_t step = (int32_t)(monster->next_step_ms - now);
            if (step < wait) wait = step;
            const MonsterDefinition* type = monster->definition
                ? monster->definition : monster_catalog_fallback();
            if (!monster_is_fleeing(monster) && type->fist_fighting > 0) {
                int32_t attack = (int32_t)(monster->next_attack_ms - now);
                if (attack < wait) wait = attack;
            }
        }
    }
    return wait < 0 ? 0 : wait;
}

static void game_session_tick_impl(GameSession* s, uint32_t now);

void game_session_tick(GameSession* s, uint32_t now)
{
    if (!s->active) {
        return;
    }
    uint32_t t0 = perf_now_us();
    game_session_tick_impl(s, now);
    perf_add(PERF_SESSION_TICK, perf_now_us() - t0);
}

static void game_session_tick_impl(GameSession* s, uint32_t now)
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
    process_player_conditions(s, now);
    if (!s->active || !s->logged_in) {
        return;
    }
    process_active_rings(s, now);
    if (!s->active || !s->logged_in) {
        return;
    }
    player_attack_target(s, now);
    if (!s->active || !s->logged_in) {
        return;
    }
    if (s->skull != SKULL_NONE && s->skull_deadline_ms != 0) {
        if ((int32_t)(now - s->skull_deadline_ms) >= 0) {
            if (s->skull == SKULL_RED) {
                s->unjustified_kills = 0;
            }
            s->skull = SKULL_NONE;
            s->skull_deadline_ms = 0;
            broadcast_creature_skull(s);
            send_text(s, MESSAGE_EVENT_DEFAULT, "Your skull has vanished.");
        }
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
    if (s->walk_count > 0 || s->follow_target_id != 0 ||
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
    if (s->inventory.slots[9].type != 0 && s->inventory.slots[9].expires_at_ms != 0) {
        int32_t ring = (int32_t)(s->inventory.slots[9].expires_at_ms - now);
        if (ring < wait) {
            wait = ring;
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

void broadcast_server_message(GameWorld* world, uint8_t type, const char* text)
{
    if (!world || !world->sessions || !text) {
        return;
    }
    uint8_t raw_pkt[512];
    NetMsgWriter rw;
    nmw_init(&rw, raw_pkt, sizeof(raw_pkt));
    if (type == 0xFF) {
        nmw_u8(&rw, SERVER_TEXT_MESSAGE);
        nmw_u8(&rw, 0x12);
        nmw_string(&rw, text);
        nmw_u8(&rw, SERVER_TEXT_MESSAGE);
        nmw_u8(&rw, 0x14);
        nmw_string(&rw, text);
    } else {
        nmw_u8(&rw, SERVER_TEXT_MESSAGE);
        nmw_u8(&rw, type);
        nmw_string(&rw, text);
    }
    if (rw.error) {
        return;
    }
    for (int i = 0; i < world->session_count; ++i) {
        GameSession* s = &world->sessions[i];
        if (s->active && s->logged_in && !s->dead) {
            NetMsgWriter w;
            out_begin(&w);
            memcpy(w.buf, raw_pkt, (size_t)rw.len);
            w.len = rw.len;
            out_send(s, &w);
        }
    }
}

int game_world_admin_update_player(GameWorld* world, const char* name,
                                   int level, int vocation,
                                   int64_t bank_balance,
                                   int x, int y, int z)
{
    if (!world || !name || !name[0]) {
        return 0;
    }
    const AccountRecord* acc = account_by_name(name);
    int player_index = acc ? (int)acc->player_index : -1;
    GameSession* online = find_online_player_by_name(world, name);
    if (online) {
        if (vocation >= 0 && vocation <= 8) {
            online->vocation = (uint8_t)vocation;
        }
        if (level >= 1 && level <= 500) {
            online->level = (uint16_t)level;
            uint64_t exp = combat_experience_for_level((uint32_t)level);
            online->experience = (uint32_t)(exp > 0xFFFFFFFFu ? 0xFFFFFFFFu : exp);
            online->level_percent = 0;
            online->max_health = (uint16_t)(100 + (level - 1) * 15);
            online->health = online->max_health;
            online->max_mana = (uint16_t)((level > 1) ? (level - 1) * 30 : 0);
            online->mana = online->max_mana;
            online->speed = calculate_player_speed(online);
            broadcast_speed(online);
            broadcast_health(online);
        }
        if (bank_balance >= 0) {
            online->bank_balance = (uint32_t)bank_balance;
        }
        if (x > 0 && y > 0 && z >= 0 && z <= 15) {
            teleport_player(online, x, y, z);
        }
        send_stats(online);
        save_character_state(online);
        return 1;
    }
    if (player_index >= 0 && player_index < ACCOUNT_COUNT) {
        initialize_character(world, (uint8_t)player_index);
        CharacterRuntimeState* st = &world->characters[player_index];
        if (vocation >= 0 && vocation <= 8) {
            st->vocation = (uint8_t)vocation;
        }
        if (level >= 1 && level <= 500) {
            st->level = (uint16_t)level;
            uint64_t exp = combat_experience_for_level((uint32_t)level);
            st->experience = (uint32_t)(exp > 0xFFFFFFFFu ? 0xFFFFFFFFu : exp);
            st->level_percent = 0;
            st->max_health = (uint16_t)(100 + (level - 1) * 15);
            st->health = st->max_health;
            st->max_mana = (uint16_t)((level > 1) ? (level - 1) * 30 : 0);
            st->mana = st->max_mana;
        }
        if (bank_balance >= 0) {
            st->bank_balance = (uint32_t)bank_balance;
        }
        if (x > 0 && y > 0 && z >= 0 && z <= 15) {
            st->x = (uint16_t)x;
            st->y = (uint16_t)y;
            st->z = (uint8_t)z;
        }
        player_store_save(world, (uint8_t)player_index);
        return 1;
    }
    return 0;
}

