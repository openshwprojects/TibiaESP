/*
 * game_session.h - one player inside the game world.
 *
 * The session handles the game login handshake, streams the configured world
 * map, and answers walking, turning, looking and talking. One session at a
 * time: a new connection replaces the previous one, which keeps things
 * trivial on an ESP32.
 *
 * Game login (client -> server, 1 packet, unencrypted except the RSA block).
 * Tibia 7.70 (the attached client):
 *   u8   0x0A
 *   u8   rsa[128]: 0x00, u32 xtea_key[4], u16 client OS, u16 version,
 *                  u8 gamemaster flag, u32 account number,
 *                  str character name, str password
 * Tibia 7.72 moved OS and version out in front of the RSA block.
 *
 * Everything after that is XTEA framed (see frame.h), one opcode per packet.
 */
#ifndef TIBIAESP_GAME_SESSION_H
#define TIBIAESP_GAME_SESSION_H

#include <stdint.h>

#include "inventory.h"
#include "net.h"

#define WALK_QUEUE_SIZE 32
#define FLOOR_ITEM_CAPACITY 32

/* Mutable items are kept as a tiny overlay over the read-only original map. */
struct FloorItem {
    uint16_t x;
    uint16_t y;
    uint8_t z;
    InventoryItem item;
};

struct GameSession {
    net_sock sock;
    int      active;                /* socket open */
    int      logged_in;             /* login accepted, XTEA key in use */
    char     peer_ip[32];
    uint32_t key[4];

    char     name[32];
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint8_t  dir;                   /* 0 north, 1 east, 2 south, 3 west */
    int      client_knows_player;   /* creature already described in full */
    InventoryState inventory;       /* fixed-size equipment/container state */
    uint16_t health;
    uint16_t mana;
    uint16_t food_seconds;          /* bounded regeneration condition */
    uint8_t  food_regen_progress;   /* seconds toward the next regen pulse */
    uint32_t next_food_tick_ms;

    FloorItem floor_items[FLOOR_ITEM_CAPACITY];
    uint8_t  floor_count;

    uint8_t  walk_queue[WALK_QUEUE_SIZE];
    int      walk_count;
    uint32_t next_step_ms;          /* earliest time for the next step */
    uint32_t next_ping_ms;
};

void game_session_init(GameSession* s);

/* A client connected to the game port. Any previous session is dropped. */
void game_session_start(GameSession* s, net_sock sock, const char* peer_ip);

void game_session_close(GameSession* s);

/* The socket is readable: read one packet and act on it. Closes the
 * session on errors and on logout. */
void game_session_on_readable(GameSession* s);

/* Drive timers: queued walking steps and pings. Call often. */
void game_session_tick(GameSession* s, uint32_t now_ms);

/* Milliseconds until the next timer needs service, for select(). */
int  game_session_timeout_ms(const GameSession* s, uint32_t now_ms);

#endif /* TIBIAESP_GAME_SESSION_H */
