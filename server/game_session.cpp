/*
 * game_session.cpp - see game_session.h
 *
 * Packet layouts follow what the 7.72 client expects (as implemented by
 * the Nostalrius / TFS 7.72 servers, which were written against this exact
 * client).
 */
#include "game_session.h"

#include "config.h"
#include "frame.h"
#include "netmsg.h"
#include "rsa.h"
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
#define CLIENT_CLOSE_CONTAINER  0x87
#define CLIENT_UP_CONTAINER     0x88
#define CLIENT_LOOK             0x8C
#define CLIENT_SAY              0x96
#define CLIENT_FIGHT_MODES      0xA0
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
#define SERVER_CREATURE_TURN    0x6B
#define SERVER_CREATURE_MOVE    0x6D
#define SERVER_WORLD_LIGHT      0x82
#define SERVER_MAGIC_EFFECT     0x83
#define SERVER_ANIMATED_TEXT    0x84
#define SERVER_CREATURE_LIGHT   0x8D
#define SERVER_STATS            0xA0
#define SERVER_SKILLS           0xA1
#define SERVER_CREATURE_SPEAK   0xAA
#define SERVER_TEXT_MESSAGE     0xB4
#define SERVER_CANCEL_WALK      0xB5

/* markers inside tile descriptions */
#define CREATURE_UNKNOWN        0x61
#define CREATURE_KNOWN          0x62
#define CREATURE_TURN_MARKER    0x63

#define MESSAGE_EVENT_DEFAULT   0x14    /* white, game window + console */
#define MESSAGE_INFO_DESCR      0x16    /* green, "You see ..." */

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

/* Directions as numbered by the client. */
#define DIR_NORTH               0
#define DIR_EAST                1
#define DIR_SOUTH               2
#define DIR_WEST                3
#define DIR_SOUTHWEST           4
#define DIR_SOUTHEAST           5
#define DIR_NORTHWEST           6
#define DIR_NORTHEAST           7

#define PLAYER_STACKPOS         1       /* ground is 0, the player stands on it */
#define VIEWPORT_WIDTH          18      /* tiles the client wants around the player */
#define VIEWPORT_HEIGHT         14
#define SERVER_BEAT_MS          50
#define LIGHT_LEVEL_DAY         250
#define LIGHT_COLOR_WHITE       215
#define SKILL_COUNT             7
#define FOOD_MAX_SECONDS        1200
#define FOOD_REGEN_SECONDS      6

static uint8_t g_in[MAX_PACKET_IN];
static uint8_t g_out[MAX_GAME_PACKET_OUT];
static uint32_t g_statement_id;

/* ---- outgoing packets --------------------------------------------------- */

static void out_begin(NetMsgWriter* w)
{
    nmw_init(w, g_out + FRAME_HEADER_BYTES,
             MAX_GAME_PACKET_OUT - FRAME_HEADER_BYTES - FRAME_PADDING_BYTES);
}

static int out_send(GameSession* s, NetMsgWriter* w)
{
    if (w->error) {
        printf("[%s] outgoing packet too large, dropped\n", s->peer_ip);
        return 0;
    }
    int n = frame_seal(g_out, w->len, s->key);
    if (!net_send_all(s->sock, g_out, n)) {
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

static int get_tile(int x, int y, int z, WorldMapTile* tile)
{
    if (world_map_enabled()) {
        return world_map_get_tile(x, y, z, tile);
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

static int tile_is_walkable(int x, int y, int z)
{
    if (world_map_enabled()) {
        return world_map_is_walkable(x, y, z);
    }
    return z == GROUND_FLOOR;
}

static void add_creature(NetMsgWriter* w, GameSession* s)
{
    if (s->client_knows_player) {
        nmw_u16(w, CREATURE_KNOWN);
        nmw_u32(w, PLAYER_ID);
    } else {
        nmw_u16(w, CREATURE_UNKNOWN);
        nmw_u32(w, 0);                      /* no creature to forget */
        nmw_u32(w, PLAYER_ID);
        nmw_string(w, s->name);
        s->client_knows_player = 1;
    }
    nmw_u8(w, 100);                         /* health percent */
    nmw_u8(w, s->dir);
    nmw_u16(w, PLAYER_LOOKTYPE);
    nmw_u8(w, PLAYER_LOOK_HEAD);
    nmw_u8(w, PLAYER_LOOK_BODY);
    nmw_u8(w, PLAYER_LOOK_LEGS);
    nmw_u8(w, PLAYER_LOOK_FEET);
    nmw_u8(w, 0);                           /* light level */
    nmw_u8(w, 0);                           /* light colour */
    nmw_u16(w, PLAYER_SPEED);
    nmw_u8(w, 0);                           /* skull */
    nmw_u8(w, 0);                           /* party shield */
}

static void add_world_item(NetMsgWriter* w, const WorldMapItem* item)
{
    nmw_u16(w, item->id);
    if (item->flags & WORLD_MAP_ITEM_SUBTYPE) {
        nmw_u8(w, item->subtype);
    }
}

static int floor_item_at(const FloorItem* item, int x, int y, int z)
{
    return item->x == x && item->y == y && item->z == z;
}

static void add_tile(NetMsgWriter* w, GameSession* s, int x, int y, int z,
                     const WorldMapTile* tile)
{
    int has_player = x == s->x && y == s->y && z == s->z;
    int written = 0;

    /* 7.7 stacks Bank/Clip/Bottom/Top objects before creatures, then down
     * items below creatures. The client uses this order for every stackpos. */
    for (int i = 0; i < tile->count && written < WORLD_MAP_TILE_ITEMS; ++i) {
        if (tile->items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE) {
            add_world_item(w, &tile->items[i]);
            ++written;
        }
    }

    if (has_player && written < WORLD_MAP_TILE_ITEMS) {
        add_creature(w, s);
        ++written;
    }

    /* Newest dynamic down-item is closest to the creature in the stack. */
    for (int i = s->floor_count - 1;
         i >= 0 && written < WORLD_MAP_TILE_ITEMS; --i) {
        if (floor_item_at(&s->floor_items[i], x, y, z)) {
            inventory_write_item(w, &s->floor_items[i].item);
            ++written;
        }
    }

    for (int i = 0; i < tile->count && written < WORLD_MAP_TILE_ITEMS; ++i) {
        if (!(tile->items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE)) {
            add_world_item(w, &tile->items[i]);
            ++written;
        }
    }
}

static void add_tile_refresh(NetMsgWriter* w, GameSession* s,
                             int x, int y, int z)
{
    WorldMapTile tile;
    if (!get_tile(x, y, z, &tile)) {
        return;
    }
    nmw_u8(w, SERVER_TILE_REFRESH);
    add_position(w, x, y, z);
    add_tile(w, s, x, y, z, &tile);
    nmw_u8(w, 0);
    nmw_u8(w, 0xFF);
}

static uint8_t player_stack_position(int x, int y, int z)
{
    WorldMapTile tile;
    if (!get_tile(x, y, z, &tile)) {
        return PLAYER_STACKPOS;
    }
    uint8_t position = 0;
    for (int i = 0; i < tile.count && position < WORLD_MAP_TILE_ITEMS - 1; ++i) {
        if (tile.items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE) {
            ++position;
        }
    }
    return position;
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
            if (get_tile(tx, ty, z, &tile)) {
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

static void add_stats(NetMsgWriter* w, const GameSession* s)
{
    nmw_u8(w, SERVER_STATS);
    nmw_u16(w, s->health);
    nmw_u16(w, PLAYER_HEALTH);              /* max health */
    nmw_u16(w, PLAYER_CAPACITY);
    nmw_u32(w, 0);                          /* experience */
    nmw_u16(w, PLAYER_LEVEL);
    nmw_u8(w, 0);                           /* level percent */
    nmw_u16(w, s->mana);
    nmw_u16(w, PLAYER_MANA);                /* max mana */
    nmw_u8(w, 0);                           /* magic level */
    nmw_u8(w, 0);                           /* magic level percent */
    nmw_u8(w, PLAYER_SOUL);
}

static void send_stats(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);
    add_stats(&w, s);
    out_send(s, &w);
}

/* Everything the client needs to enter the world, in one frame. */
static void send_initial_state(GameSession* s)
{
    NetMsgWriter w;
    out_begin(&w);

    nmw_u8(&w, SERVER_INIT);
    nmw_u32(&w, PLAYER_ID);
    nmw_u16(&w, SERVER_BEAT_MS);            /* client-side draw speed */
    nmw_u8(&w, 0);                          /* can report bugs: no */

    nmw_u8(&w, SERVER_MAP);
    add_position(&w, s->x, s->y, s->z);
    add_map(&w, s, s->x - 8, s->y - 6, s->z, VIEWPORT_WIDTH, VIEWPORT_HEIGHT);

    inventory_write_initial(&s->inventory, &w);

    add_stats(&w, s);

    nmw_u8(&w, SERVER_SKILLS);
    for (int i = 0; i < SKILL_COUNT; ++i) {
        nmw_u8(&w, 10);                     /* skill level */
        nmw_u8(&w, 0);                      /* percent to next */
    }

    nmw_u8(&w, SERVER_WORLD_LIGHT);
    nmw_u8(&w, LIGHT_LEVEL_DAY);
    nmw_u8(&w, LIGHT_COLOR_WHITE);

    nmw_u8(&w, SERVER_CREATURE_LIGHT);
    nmw_u32(&w, PLAYER_ID);
    nmw_u8(&w, 0);
    nmw_u8(&w, 0);

    nmw_u8(&w, SERVER_TEXT_MESSAGE);
    nmw_u8(&w, MESSAGE_EVENT_DEFAULT);
    nmw_string(&w, WELCOME_TEXT);

    out_send(s, &w);
}

/* ---- login ---------------------------------------------------------------- */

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
    if (plain_len < 0) {
        printf("[%s] game login packet too short (%d bytes), closing\n", s->peer_ip, inlen);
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

    /* Between the XTEA key and the account number the client puts a few
     * header bytes (a gamemaster flag, and in 7.70 also OS and version).
     * Find the account number instead of assuming a fixed layout, and log
     * the header so the exact layout is on record. */
    int header_start = b.pos;
    int header_len = -1;
    for (int off = 0; off <= 8; ++off) {
        const uint8_t* p = b.buf + header_start + off;
        uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        if (v == TEST_ACCOUNT_NUMBER) {
            header_len = off;
            break;
        }
    }
    if (header_len < 0) {
        header_len = 1;                     /* assume just the gamemaster flag */
    }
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

    printf("[%s] game login: version %u, os %u, account %u, character \"%s\", password \"%s\"\n",
           s->peer_ip, (unsigned)version, (unsigned)client_os, (unsigned)account, name, password);

    if (version != 0 && (version < MIN_CLIENT_VERSION || version > MAX_CLIENT_VERSION)) {
        printf("[%s] -> rejected: unsupported client version\n", s->peer_ip);
        send_login_error(s, "Only clients with protocol 7.7 - 7.72 allowed!");
        game_session_close(s);
        return;
    }
    if (account != TEST_ACCOUNT_NUMBER || strcmp(password, TEST_ACCOUNT_PASSWORD) != 0) {
        printf("[%s] -> rejected: wrong account number or password\n", s->peer_ip);
        send_login_error(s, "Please enter a valid account number and password.");
        game_session_close(s);
        return;
    }

    s->logged_in = 1;
    strncpy(s->name, name[0] ? name : TEST_CHARACTER_NAME, sizeof(s->name) - 1);
    s->name[sizeof(s->name) - 1] = 0;
    s->x = START_X;
    s->y = START_Y;
    s->z = GROUND_FLOOR;
    s->dir = DIR_SOUTH;
    s->client_knows_player = 0;
    s->walk_count = 0;

    uint32_t now = net_now_ms();
    s->next_step_ms = now;
    s->next_ping_ms = now + PING_INTERVAL_MS;

    printf("[%s] -> %s enters the world at %u,%u,%u\n", s->peer_ip, s->name,
           (unsigned)s->x, (unsigned)s->y, (unsigned)s->z);
    send_initial_state(s);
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

/* Move one tile and send the creature move plus the newly visible map
 * row/column, exactly the way the client expects it. */
static void do_step(GameSession* s, uint8_t dir, uint32_t now)
{
    int dx, dy;
    direction_delta(dir, &dx, &dy);

    int ox = s->x, oy = s->y, z = s->z;
    int nx = ox + dx, ny = oy + dy;
    if (!tile_is_walkable(nx, ny, z)) {
        s->walk_count = 0;
        printf("[%s] %s cannot walk to %d,%d,%d (blocked)\n",
               s->peer_ip, s->name, nx, ny, z);
        send_cancel_walk(s);
        return;
    }
    uint8_t old_stackpos = player_stack_position(ox, oy, z);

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
    nmw_u8(&w, old_stackpos);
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
        return;
    }

    /* Step duration the way the client computes it, rounded up to the beat. */
    uint16_t ground_speed = world_map_enabled()
        ? world_map_walk_speed(nx, ny, z, GROUND_SPEED) : GROUND_SPEED;
    uint32_t duration = 1000u * ground_speed / PLAYER_SPEED;
    if (dx != 0 && dy != 0) {
        duration *= 2;                      /* 7.7 diagonal step factor */
    }
    duration = ((duration + SERVER_BEAT_MS - 1) / SERVER_BEAT_MS) * SERVER_BEAT_MS;
    s->next_step_ms = now + duration;
    printf("[%s] %s walks %d,%d,%d -> %d,%d,%d (stack %u, ground %u)\n",
           s->peer_ip, s->name, ox, oy, z, nx, ny, z,
           (unsigned)old_stackpos, (unsigned)ground_speed);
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

    NetMsgWriter w;
    out_begin(&w);
    nmw_u8(&w, SERVER_CREATURE_TURN);
    add_position(&w, s->x, s->y, s->z);
    nmw_u8(&w, player_stack_position(s->x, s->y, s->z));
    nmw_u16(&w, CREATURE_TURN_MARKER);
    nmw_u32(&w, PLAYER_ID);
    nmw_u8(&w, dir);
    out_send(s, &w);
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
                               uint8_t type, const char* text)
{
    nmw_u8(w, SERVER_CREATURE_SPEAK);
    nmw_u32(w, ++g_statement_id);           /* present in every 7.70+ speech packet */
    nmw_string(w, s->name);
    nmw_u8(w, type);
    add_position(w, s->x, s->y, s->z);
    nmw_string(w, text);
}

static void send_spatial_speech(GameSession* s, uint8_t type, const char* text)
{
    NetMsgWriter w;
    out_begin(&w);
    add_spatial_speech(&w, s, type, text);
    out_send(s, &w);
}

static void add_magic_effect(NetMsgWriter* w, int x, int y, int z, uint8_t effect)
{
    nmw_u8(w, SERVER_MAGIC_EFFECT);
    add_position(w, x, y, z);
    nmw_u8(w, (uint8_t)(effect + 1));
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

    if (type == TALKTYPE_SAY && handle_effect_command(s, text)) {
        return;
    }

    if (type == TALKTYPE_YELL) {
        uppercase_ascii(text);
    }

    printf("[%s] %s %s: %s\n", s->peer_ip, s->name, talk_type_name(type), text);
    send_spatial_speech(s, type, text);
}

/* ---- inventory and containers --------------------------------------------- */

static int floor_position_in_reach(const GameSession* s,
                                   uint16_t x, uint16_t y, uint8_t z)
{
    int dx = x > s->x ? x - s->x : s->x - x;
    int dy = y > s->y ? y - s->y : s->y - y;
    return z == s->z && dx <= 1 && dy <= 1;
}

static int floor_can_add(const GameSession* s, int x, int y, int z,
                         const InventoryItem* item)
{
    if (!inventory_item_is_stackable(item)) {
        return s->floor_count < FLOOR_ITEM_CAPACITY;
    }

    unsigned free_count = 0;
    for (int i = s->floor_count - 1; i >= 0; --i) {
        const FloorItem* floor = &s->floor_items[i];
        if (floor_item_at(floor, x, y, z) &&
            floor->item.type == item->type && floor->item.subtype < 100) {
            free_count += 100u - floor->item.subtype;
        }
    }
    return free_count >= item->subtype || s->floor_count < FLOOR_ITEM_CAPACITY;
}

static void floor_add(GameSession* s, int x, int y, int z, InventoryItem item)
{
    if (inventory_item_is_stackable(&item)) {
        for (int i = s->floor_count - 1; i >= 0 && item.subtype > 0; --i) {
            FloorItem* floor = &s->floor_items[i];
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
            return;
        }
    }

    FloorItem* floor = &s->floor_items[s->floor_count++];
    floor->x = (uint16_t)x;
    floor->y = (uint16_t)y;
    floor->z = (uint8_t)z;
    floor->item = item;
}

/* Resolve only a mutable overlay item. Static original-map objects stay
 * read-only until the server has a complete item database and action model. */
static int floor_resolve(const GameSession* s, int x, int y, int z,
                         uint8_t stackpos, uint16_t sprite_id)
{
    WorldMapTile tile;
    if (!get_tile(x, y, z, &tile)) {
        return -1;
    }

    int stack = 0;
    for (int i = 0; i < tile.count && stack < WORLD_MAP_TILE_ITEMS; ++i) {
        if (tile.items[i].flags & WORLD_MAP_ITEM_BEFORE_CREATURE) {
            ++stack;
        }
    }
    if (x == s->x && y == s->y && z == s->z &&
        stack < WORLD_MAP_TILE_ITEMS) {
        ++stack;
    }
    for (int i = s->floor_count - 1;
         i >= 0 && stack < WORLD_MAP_TILE_ITEMS; --i) {
        const FloorItem* floor = &s->floor_items[i];
        if (!floor_item_at(floor, x, y, z)) {
            continue;
        }
        if (stack == stackpos &&
            inventory_client_id(&floor->item) == sprite_id) {
            return i;
        }
        ++stack;
    }
    return -1;
}

static void floor_remove(GameSession* s, int index)
{
    if (index < 0 || index >= s->floor_count) {
        return;
    }
    for (int i = index; i + 1 < s->floor_count; ++i) {
        s->floor_items[i] = s->floor_items[i + 1];
    }
    --s->floor_count;
    memset(&s->floor_items[s->floor_count], 0, sizeof(s->floor_items[0]));
}

static void add_not_possible(NetMsgWriter* w)
{
    nmw_u8(w, SERVER_TEXT_MESSAGE);
    nmw_u8(w, MESSAGE_EVENT_DEFAULT);
    nmw_string(w, "Sorry, not possible.");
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

    int from_inventory = from_x == 0xFFFF;
    int to_inventory = to_x == 0xFFFF;

    if (from_inventory && to_inventory) {
        NetMsgWriter w;
        out_begin(&w);
        int result = inventory_move(&s->inventory, &w,
                                    from_x, from_y, from_z, sprite_id, from_stackpos,
                                    to_x, to_y, to_z, count);
        if (result != 0) {
            if (result < 0) {
                add_not_possible(&w);
            }
            printf("[%s] %s %s inventory item %u\n", s->peer_ip, s->name,
                   result > 0 ? "moves" : "cannot equip",
                   (unsigned)sprite_id);
            out_send(s, &w);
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
            !get_tile(to_x, to_y, to_z, &tile)) {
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
        if (!floor_can_add(s, to_x, to_y, to_z, &moving)) {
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
        floor_add(s, to_x, to_y, to_z, taken);
        add_tile_refresh(&w, s, to_x, to_y, to_z);
        printf("[%s] %s drops item %u at %u,%u,%u\n", s->peer_ip, s->name,
               (unsigned)sprite_id, (unsigned)to_x, (unsigned)to_y,
               (unsigned)to_z);
        out_send(s, &w);
        return;
    }

    if (!from_inventory && to_inventory &&
        floor_position_in_reach(s, from_x, from_y, from_z)) {
        int index = floor_resolve(s, from_x, from_y, from_z,
                                  from_stackpos, sprite_id);
        if (index >= 0) {
            InventoryItem moving = s->floor_items[index].item;
            if (inventory_item_is_stackable(&moving)) {
                if (count == 0) {
                    reject_floor_move(s, from_x, from_y, from_z);
                    return;
                }
                if (moving.subtype > count) {
                    moving.subtype = count;
                }
            }

            NetMsgWriter w;
            out_begin(&w);
            if (inventory_put(&s->inventory, &w, to_x, to_y, to_z, &moving)) {
                FloorItem* source = &s->floor_items[index];
                if (inventory_item_is_stackable(&moving) &&
                    source->item.subtype > moving.subtype) {
                    source->item.subtype =
                        (uint8_t)(source->item.subtype - moving.subtype);
                } else {
                    floor_remove(s, index);
                }
                add_tile_refresh(&w, s, from_x, from_y, from_z);
                printf("[%s] %s picks up item %u from %u,%u,%u\n",
                       s->peer_ip, s->name, (unsigned)sprite_id,
                       (unsigned)from_x, (unsigned)from_y, (unsigned)from_z);
                out_send(s, &w);
                return;
            }
        }
    }

    reject_floor_move(s, from_inventory ? to_x : from_x,
                      from_inventory ? to_y : from_y,
                      from_inventory ? to_z : from_z);
}

static void handle_use_item(GameSession* s, NetMsgReader* r, uint32_t now)
{
    uint16_t x = nmr_u16(r);
    uint16_t y = nmr_u16(r);
    uint8_t z = nmr_u8(r);
    uint16_t sprite_id = nmr_u16(r);
    uint8_t stackpos = nmr_u8(r);
    uint8_t window_id = nmr_u8(r);
    (void)stackpos;
    if (r->error) {
        return;
    }

    NetMsgWriter w;
    out_begin(&w);
    uint16_t food_seconds = 0;
    const char* eat_sound = 0;
    uint16_t available = (uint16_t)(FOOD_MAX_SECONDS - s->food_seconds);
    int ate = inventory_eat(&s->inventory, &w, x, y, z, sprite_id,
                            available, &food_seconds, &eat_sound);
    if (ate > 0) {
        if (s->food_seconds == 0) {
            s->next_food_tick_ms = now + 1000;
        }
        s->food_seconds = (uint16_t)(s->food_seconds + food_seconds);
        add_spatial_speech(&w, s, TALKTYPE_MONSTER_SAY, eat_sound);
        printf("[%s] %s eats item %u (%u food seconds)\n",
               s->peer_ip, s->name, (unsigned)sprite_id,
               (unsigned)food_seconds);
        out_send(s, &w);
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
    uint16_t sprite_id = nmr_u16(r);
    uint8_t stackpos = nmr_u8(r);
    (void)stackpos;
    if (r->error) {
        return;
    }

    const InventoryItem* item = inventory_find(&s->inventory, x, y, z);
    if (item && inventory_client_id(item) == sprite_id) {
        char text[128];
        inventory_look_text(item, text, sizeof(text));
        send_text(s, MESSAGE_INFO_DESCR, text);
    } else if (x != 0xFFFF) {
        int floor_index = floor_resolve(s, x, y, z, stackpos, sprite_id);
        if (floor_index >= 0) {
            char text[128];
            inventory_look_text(&s->floor_items[floor_index].item,
                                text, sizeof(text));
            send_text(s, MESSAGE_INFO_DESCR, text);
            return;
        }
        char text[320];
        if (world_map_enabled()) {
            world_map_look_text(sprite_id, text, sizeof(text));
            send_text(s, MESSAGE_INFO_DESCR, text);
        } else {
            send_text(s, MESSAGE_INFO_DESCR,
                      "You see grass. It goes on forever.");
        }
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
        break;                              /* u8 fight, u8 chase, u8 secure: nothing to fight */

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

void game_session_init(GameSession* s)
{
    memset(s, 0, sizeof(*s));
    s->sock = NET_INVALID_SOCK;
    s->health = PLAYER_HEALTH;
    s->mana = PLAYER_MANA;
    inventory_state_init(&s->inventory);
}

void game_session_start(GameSession* s, net_sock sock, const char* peer_ip)
{
    if (s->active) {
        printf("[%s] replaced by a new game connection\n", s->peer_ip);
        game_session_close(s);
    }
    game_session_init(s);
    s->sock = sock;
    s->active = 1;
    strncpy(s->peer_ip, peer_ip, sizeof(s->peer_ip) - 1);
    printf("[%s] game connection\n", s->peer_ip);
}

void game_session_close(GameSession* s)
{
    if (s->active) {
        net_close(s->sock);
        printf("[%s] game connection closed\n", s->peer_ip);
    }
    s->sock = NET_INVALID_SOCK;
    s->active = 0;
    s->logged_in = 0;
}

void game_session_on_readable(GameSession* s)
{
    uint8_t header[2];
    if (!net_recv_exact(s->sock, header, 2)) {
        printf("[%s] connection closed by client\n", s->peer_ip);
        game_session_close(s);
        return;
    }

    int len = header[0] | (header[1] << 8);
    if (len < 1 || len > MAX_PACKET_IN) {
        printf("[%s] bad packet length %d, closing\n", s->peer_ip, len);
        game_session_close(s);
        return;
    }
    if (!net_recv_exact(s->sock, g_in, len)) {
        printf("[%s] packet truncated, closing\n", s->peer_ip);
        game_session_close(s);
        return;
    }

    uint32_t now = net_now_ms();
    if (!s->logged_in) {
        handle_game_login(s, g_in, len);
        return;
    }

    const uint8_t* payload;
    int n = frame_open(g_in, len, s->key, &payload);
    if (n < 0) {
        printf("[%s] undecryptable packet, closing\n", s->peer_ip);
        game_session_close(s);
        return;
    }
    handle_packet(s, payload, n, now);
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
    s->health = (uint16_t)(health < PLAYER_HEALTH ? health : PLAYER_HEALTH);
    s->mana = (uint16_t)(mana < PLAYER_MANA ? mana : PLAYER_MANA);
    if (s->health != old_health || s->mana != old_mana) {
        send_stats(s);
    }
}

void game_session_tick(GameSession* s, uint32_t now)
{
    if (!s->active || !s->logged_in) {
        return;
    }
    process_walk_queue(s, now);
    process_food_regeneration(s, now);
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
    if (!s->active || !s->logged_in) {
        return 1000;
    }
    int32_t wait = (int32_t)(s->next_ping_ms - now);
    if (s->walk_count > 0) {
        int32_t step = (int32_t)(s->next_step_ms - now);
        if (step < wait) {
            wait = step;
        }
    }
    if (s->food_seconds > 0) {
        int32_t food = (int32_t)(s->next_food_tick_ms - now);
        if (food < wait) {
            wait = food;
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
