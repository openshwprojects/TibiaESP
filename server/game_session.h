/*
 * game_session.h - one player inside the game world.
 *
 * The session handles one game connection. A fixed GameWorld coordinates the
 * small player pool and owns mutable state shared by all connections.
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

#include "config.h"
#include "accounts.h"
#include "inventory.h"
#include "monster_catalog.h"
#include "net.h"
#include "npc_catalog.h"

#define WALK_QUEUE_SIZE 32
#define MAX_GAME_SESSIONS 4
#define FLOOR_ITEM_CAPACITY 64
#define MAX_MONSTERS 32
#define MAX_NPCS NPC_CATALOG_MAX_NPCS
#define WORLD_ITEM_CHANGE_CAPACITY 256

#define MONSTER_HOME_NONE 0xFFFFu
#define MAX_NATURAL_MONSTERS 12

/* Small fixed creature records keep the server deterministic and suitable
 * for the eventual ESP target.  Monster definitions themselves are immutable
 * and selected by type. */
struct Monster {
    uint8_t active;
    uint8_t dir;
    uint8_t target_slot;
    const MonsterDefinition* definition;
    uint32_t id;
    uint16_t x;
    uint16_t y;
    uint8_t z;
    uint16_t home_index;           /* MONSTER_HOME_NONE for /spawn creatures */
    uint32_t health;
    InventoryItem corpse;          /* loot is rolled once, at spawn time */
    uint32_t damage_by_slot[MAX_GAME_SESSIONS];
    uint32_t next_ai_ms;
    uint32_t next_attack_ms;
    uint32_t next_step_ms;
};

struct MonsterHomeRuntime {
    uint8_t initialized;
    uint8_t active_monsters;
    uint8_t initial_spawns_pending;
    uint32_t next_spawn_ms;
};

/* NPC identities and homes come from the original .npc scripts.  Behaviour
 * remains in LittleFS and is evaluated on speech, so each resident NPC needs
 * only this small runtime record. */
struct Npc {
    uint8_t active;
    uint8_t dir;
    uint8_t interlocutor_slot;     /* 0xFF while idle */
    uint16_t interlocutor_generation;
    const NpcDefinition* definition;
    uint32_t id;
    uint16_t x;
    uint16_t y;
    uint8_t z;
    uint32_t last_talk_ms;
    uint8_t topic;
    uint16_t trade_type;
    uint32_t trade_amount;
    uint32_t trade_price;
};

/* Runtime transformations overlay the read-only original map. */
struct WorldItemChange {
    uint8_t active;
    uint16_t x;
    uint16_t y;
    uint8_t z;
    uint8_t item_index;
    uint16_t original_id;
    uint16_t current_id;
    uint32_t expires_at_ms;
};

/* Mutable items are kept as a tiny overlay over the read-only original map. */
struct FloorItem {
    uint16_t x;
    uint16_t y;
    uint8_t z;
    InventoryItem item;
};

/* Account-owned state is separate from a TCP session. While a character is
 * online its inventory tree is moved into GameSession; while offline it lives
 * here with the same stable container handles. No heap allocation or database
 * is needed for the small embedded target. */
struct CharacterRuntimeState {
    uint8_t initialized;
    uint8_t inventory_ready;
    uint8_t respawn_pending;
    InventoryState inventory;
    uint16_t health;
    uint16_t max_health;
    uint16_t mana;
    uint16_t max_mana;
    uint32_t experience;
    uint16_t level;
    uint8_t level_percent;
    uint8_t skills[7];
    uint32_t skill_tries[7];
    uint8_t skill_percents[7];
    uint16_t food_seconds;
    uint8_t food_regen_progress;
};

struct GameWorld;

struct GameSession {
    GameWorld* world;
    uint8_t  slot;
    uint16_t generation;
    net_sock sock;
    int      active;                /* socket open */
    int      logged_in;             /* login accepted, XTEA key in use */
    int      dead;                  /* classic post-death connection state */
    uint32_t death_disconnect_ms;
    uint32_t login_deadline_ms;      /* idle sockets cannot reserve a slot */
    char     peer_ip[32];
    uint32_t key[4];
    uint8_t  recv_buffer[MAX_PACKET_IN + 2];
    uint16_t recv_used;              /* partial TCP frame bytes retained */
    uint16_t recv_expected;          /* outer header + body, or zero */

    char     name[32];
    uint8_t  player_index;           /* immutable account-table identity */
    uint32_t account_number;
    uint32_t creature_id;
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint8_t  dir;                   /* 0 north, 1 east, 2 south, 3 west */
    uint8_t  known_players;         /* player descriptions known by identity */
    uint32_t known_monsters[MAX_MONSTERS]; /* id last described for each slot */
    uint32_t known_npcs;            /* stable source NPC identities by slot */
    uint8_t  look_head;
    uint8_t  look_body;
    uint8_t  look_legs;
    uint8_t  look_feet;
    uint8_t  light_level;
    uint8_t  light_color;
    uint8_t  spell_light_level;
    uint8_t  spell_light_color;
    uint32_t next_light_tick_ms;
    uint32_t light_step_ms;
    uint32_t next_spell_ms;
    uint32_t attack_target_id;
    uint32_t next_attack_ms;
    uint32_t next_defense_ms;
    uint8_t  fight_mode;
    uint8_t  chase_mode;
    uint8_t  secure_mode;
    uint32_t last_activity_ms;       /* valid client traffic / ping replies */
    InventoryState inventory;       /* fixed-size equipment/container state */
    uint8_t  inventory_ready;        /* starter tree allocated from world pool */
    uint16_t health;
    uint16_t max_health;
    uint16_t mana;
    uint16_t max_mana;
    uint32_t experience;
    uint16_t level;
    uint8_t  level_percent;
    uint8_t  skills[7];
    uint32_t skill_tries[7];
    uint8_t  skill_percents[7];
    uint16_t speed;
    uint16_t food_seconds;          /* bounded regeneration condition */
    uint8_t  food_regen_progress;   /* seconds toward the next regen pulse */
    uint32_t next_food_tick_ms;

    uint8_t  walk_queue[WALK_QUEUE_SIZE];
    int      walk_count;
    uint32_t next_step_ms;          /* earliest time for the next step */
    uint32_t next_ping_ms;
};

struct GameWorld {
    GameSession* sessions;
    uint8_t session_count;
    InventoryStore inventory_store;
    uint32_t player_capacity_base;
    uint32_t player_capacity_per_level;
    uint16_t player_male_corpse;
    FloorItem floor_items[FLOOR_ITEM_CAPACITY];
    uint8_t floor_count;
    Monster monsters[MAX_MONSTERS];
    MonsterHomeRuntime monster_homes[MONSTER_HOME_CATALOG_MAX_HOMES];
    uint16_t monster_home_count;
    uint32_t next_monster_home_tick_ms;
    Npc npcs[MAX_NPCS];
    uint8_t npc_count;
    WorldItemChange item_changes[WORLD_ITEM_CHANGE_CAPACITY];
    CharacterRuntimeState characters[ACCOUNT_COUNT];
    uint32_t next_monster_id;
    uint32_t rng_state;
    uint32_t next_item_decay_ms;    /* earliest movable-item deadline */
};

/* Returns zero when the required original human race metadata is unavailable
 * or invalid. Player capacity/combat/death facts must not silently fall back
 * to sample constants. */
int game_world_init(GameWorld* world, GameSession* sessions,
                    uint8_t session_count);
void game_session_init(GameSession* s, GameWorld* world, uint8_t slot);

/* A client connected to an available game-session slot. */
void game_session_start(GameSession* s, net_sock sock, const char* peer_ip);

void game_session_close(GameSession* s);

/* The socket is readable: read one packet and act on it. Closes the
 * session on errors and on logout. */
void game_session_on_readable(GameSession* s);

/* Drive timers: queued walking steps and pings. Call often. */
void game_session_tick(GameSession* s, uint32_t now_ms);

/* World-owned timers (monster AI/combat and map transformations) run once
 * per main-loop iteration, never once per connected session. */
void game_world_tick(GameWorld* world, uint32_t now_ms);
int  game_world_timeout_ms(const GameWorld* world, uint32_t now_ms);

/* Milliseconds until the next timer needs service, for select(). */
int  game_session_timeout_ms(const GameSession* s, uint32_t now_ms);

#endif /* TIBIAESP_GAME_SESSION_H */
