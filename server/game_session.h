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
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define MAX_GAME_SESSIONS 8
#define FLOOR_ITEM_CAPACITY 64
#define MAX_MONSTERS 32
#define MAX_NATURAL_MONSTERS 12
#define MAX_ACTIVE_MONSTER_HOMES 128
#define WORLD_ITEM_CHANGE_CAPACITY 256
#else
#define MAX_GAME_SESSIONS 64
#define FLOOR_ITEM_CAPACITY 512
#define MAX_MONSTERS 240
#define MAX_NATURAL_MONSTERS 180
#define MAX_ACTIVE_MONSTER_HOMES 512
#define WORLD_ITEM_CHANGE_CAPACITY 1024
#endif
#define MAX_NPCS NPC_CATALOG_MAX_NPCS

#define MONSTER_HOME_NONE 0xFFFFu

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
    uint32_t next_yell_ms;
    uint8_t master_slot;           /* 0xFF if wild, or player session slot for summons */
    uint8_t master_monster_slot;   /* 0xFF if wild or player summon, or monster slot for minion */
    uint32_t summon_target_id;     /* creature ID targeted by summon (0 if idle/following) */
    uint8_t  burn_ticks;
    uint16_t burn_damage;
    uint32_t next_burn_ms;
    uint8_t  poison_ticks;
    uint16_t poison_damage;
    uint32_t next_poison_ms;
    uint8_t  energy_ticks;
    uint16_t energy_damage;
    uint32_t next_energy_ms;
    uint32_t paralyze_until_ms;
};

struct MonsterHomeRuntime {
    uint8_t initialized;
    uint8_t active_monsters;
    uint8_t initial_spawns_pending;
    uint16_t home_index;
    uint32_t next_spawn_ms;
};

#define MAX_CUSTOM_ITEM_TEXTS 32

struct CustomItemText {
    uint8_t active;
    uint16_t action_id;
    char text[256];
    char author[32];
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
    uint8_t data;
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

/* Skulls */
#define SKULL_NONE          0
#define SKULL_YELLOW        1
#define SKULL_GREEN         2
#define SKULL_WHITE         3
#define SKULL_RED           4

/* Party Shields */
#define SHIELD_NONE             0
#define SHIELD_WHITEYELLOW      1
#define SHIELD_WHITEBLUE        2
#define SHIELD_BLUE             3
#define SHIELD_YELLOW           4
#define SHIELD_BLUE_SHAREDEXP   5
#define SHIELD_YELLOW_SHAREDEXP 6

#define BLESSING_NONE               0x00
#define BLESSING_SPIRITUAL_SHIELD   0x01
#define BLESSING_EMBRACE_OF_TIBIA   0x02
#define BLESSING_FIRE_OF_SUNS       0x04
#define BLESSING_WISDOM_OF_SOLITUDE 0x08
#define BLESSING_SPARK_OF_PHOENIX   0x10
#define BLESSING_ALL                0x1F

#define ITEM_MAILBOX_BLUE           2593
#define ITEM_MAILBOX_WALL           3981
#define ITEM_PARCEL_UNSTAMPED       3503
#define ITEM_PARCEL_STAMPED         3504
#define ITEM_LETTER_UNSTAMPED       3505
#define ITEM_LETTER_STAMPED         3506
#define ITEM_LABEL                  3507

#define MAX_VIP_ENTRIES 32

struct VipEntry {
    uint32_t creature_id;
    char name[32];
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
    uint16_t x;
    uint16_t y;
    uint8_t z;
    uint8_t dir;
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
    uint16_t looktype;
    uint8_t vocation;
    uint16_t temple_x;
    uint16_t temple_y;
    uint8_t temple_z;
    uint8_t quests_completed[64];
    uint16_t quest_stage_ids[8];
    uint8_t quest_stage_vals[8];
    uint8_t spells_known[16];
    uint16_t depot_container_id;
    uint16_t locker_container_id;
    uint8_t skull;
    uint32_t skull_deadline_ms;
    uint8_t unjustified_kills;
    uint8_t blessings;
    uint8_t vip_count;
    VipEntry vip_entries[MAX_VIP_ENTRIES];
    uint32_t bank_balance;
    char guild_name[32];
    char guild_rank[32];
    char guild_nick[32];
    char guild_invited_to[32];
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
    /* Pending output: payload at out_pending + 4, sealed in place. */
    uint8_t  out_pending[GAME_OUT_COALESCE_BYTES + 4 + 8];
    uint16_t out_pending_len;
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
    uint64_t known_players;         /* player descriptions known by identity */
    uint32_t known_monsters[MAX_MONSTERS]; /* id last described for each slot */
    uint64_t known_npcs[(MAX_NPCS + 63) / 64]; /* stable source NPC identities by slot */
    uint16_t looktype;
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
    uint32_t follow_target_id;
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
    uint32_t next_ring_hp_tick_ms;
    uint32_t next_ring_mana_tick_ms;

    uint8_t  vocation;
    uint16_t temple_x;
    uint16_t temple_y;
    uint8_t  temple_z;
    uint8_t  quests_completed[64];
    uint16_t quest_stage_ids[8];
    uint8_t  quest_stage_vals[8];
    uint8_t  spells_known[16];
    uint16_t depot_container_id;
    uint16_t locker_container_id;

    uint8_t  trade_partner_slot;     /* 0xFF if none */
    uint8_t  trade_state;            /* 0 = none, 1 = offered, 2 = accepted */
    InventoryItem trade_item;
    uint16_t trade_from_x;
    uint16_t trade_from_y;
    uint8_t  trade_from_z;
    uint8_t  trade_from_stackpos;
    uint8_t  trade_count;

    uint8_t  icons_sent;             /* last 0xA2 byte this client got */
    uint8_t  icons_sent_valid;
    uint8_t  outfit_invisible_shown; /* spectators last saw invisibility */
    uint8_t  joined_channels_mask;   /* public channels 0..7 (CHANNEL_*) */
    uint8_t  owns_private_channel;   /* "<name>'s Channel" is open */
    uint64_t private_invited_mask;   /* owner: session slots invited */
    uint64_t private_joined_mask;    /* member: owner slots joined here */

    uint8_t  walk_queue[WALK_QUEUE_SIZE];
    int      walk_count;
    uint32_t next_step_ms;          /* earliest time for the next step */
    uint32_t next_ping_ms;

    uint8_t  burn_ticks;
    uint16_t burn_damage;
    uint32_t next_burn_ms;
    uint8_t  poison_ticks;
    uint16_t poison_damage;
    uint32_t next_poison_ms;
    uint8_t  energy_ticks;
    uint16_t energy_damage;
    uint32_t next_energy_ms;

    /* Status Conditions */
    uint32_t invisible_until_ms;
    uint32_t magic_shield_until_ms;
    uint32_t paralyze_until_ms;
    uint32_t haste_until_ms;
    uint16_t haste_speed_bonus;
    uint32_t drunk_until_ms;
    uint32_t illusion_until_ms;
    uint16_t illusion_looktype;
    uint16_t illusion_lookitem;
    uint8_t  illusion_colors[4];

    /* PVP & Skull */
    uint8_t  skull;
    uint32_t skull_deadline_ms;
    uint32_t infight_deadline_ms;
    uint8_t  unjustified_kills;
    uint64_t attacked_by_players_mask;
    uint8_t  blessings;
    uint32_t bank_balance;

    /* Party */
    uint8_t  party_leader_slot;      /* 0xFF if none */
    uint64_t party_invites_mask;
    uint64_t party_invited_by_mask;
    uint8_t  party_shared_exp;

    /* VIP */
    uint8_t  vip_count;
    VipEntry vip_entries[MAX_VIP_ENTRIES];

    /* Guild */
    char     guild_name[32];
    char     guild_rank[32];
    char     guild_nick[32];
    char     guild_invited_to[32];

    /* House / Book Text Window Context */
    uint32_t active_text_window_id;
    uint32_t text_window_house_id;
    uint8_t  text_window_list_type;
    uint8_t  text_window_door_idx;
    uint16_t text_window_item_action_id;
};

struct GameWorld {
    GameSession* sessions;
    uint8_t session_count;
    InventoryStore inventory_store;
    uint32_t player_capacity_base;
    uint32_t player_capacity_per_level;
    uint16_t player_male_corpse;
    FloorItem floor_items[FLOOR_ITEM_CAPACITY];
    uint16_t floor_count;
    uint16_t floor_z_mask;
    uint64_t floor_hash_mask;
    uint8_t fast_floor_active;
    uint8_t fast_floor_z;
    uint8_t fast_floor_p_count;
    uint16_t fast_floor_m_count;
    uint8_t fast_floor_players[MAX_GAME_SESSIONS];
    uint8_t fast_floor_monsters[MAX_MONSTERS];
    uint64_t fast_floor_p_hash;
    uint64_t fast_floor_m_hash;
    Monster monsters[MAX_MONSTERS];
    uint16_t monster_limit;
    MonsterHomeRuntime monster_homes[MAX_ACTIVE_MONSTER_HOMES];
    uint16_t monster_home_count;
    uint32_t next_monster_home_tick_ms;
    Npc npcs[MAX_NPCS];
    uint16_t npc_count;
    uint16_t npc_z_start[16];
    uint16_t npc_z_end[16];
    uint8_t npc_moved;
    WorldItemChange item_changes[WORLD_ITEM_CHANGE_CAPACITY];
    uint16_t item_change_limit;
    uint16_t item_change_z_mask;
    uint64_t item_change_hash_mask;
    CharacterRuntimeState characters[ACCOUNT_COUNT];
    CustomItemText custom_texts[MAX_CUSTOM_ITEM_TEXTS];
    uint16_t next_custom_action_id;
    uint32_t next_monster_id;
    uint32_t rng_state;
    uint32_t next_item_decay_ms;    /* earliest movable-item deadline */
    uint32_t next_raid_ms;          /* next scheduled world raid trigger */
};

/* Returns zero when the required original human race metadata is unavailable
 * or invalid. Player capacity/combat/death facts must not silently fall back
 * to sample constants. */
int game_world_init(GameWorld* world, GameSession* sessions,
                    uint8_t session_count);
int initialize_character(GameWorld* world, uint8_t player_index);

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
/* Answer a game login that found every session slot taken with CipSoft's
 * waiting-list packet (0x16). Returns the sealed frame length or 0. */
int game_login_waiting_list(const uint8_t* in, int inlen, uint8_t* out,
                            int outcap, const char* peer_ip);
/* Send every player's coalesced output; call once per main-loop round. */
void game_world_flush(GameWorld* world);
/* Per-action trace lines (steps, speech, containers, spawns). */
void game_set_trace_logging(int enabled);
int  game_trace_logging(void);
int  game_world_timeout_ms(const GameWorld* world, uint32_t now_ms);

/* Milliseconds until the next timer needs service, for select(). */
int  game_session_timeout_ms(const GameSession* s, uint32_t now_ms);

int  player_is_invisible(const GameSession* s);
int  player_has_magic_shield(const GameSession* s);
int  player_is_paralyzed(const GameSession* s);
int  player_is_drunk(const GameSession* s);
void broadcast_server_message(GameWorld* world, uint8_t type, const char* text);
int  trigger_world_raid(GameWorld* world, const char* name, uint32_t now);
int  game_world_admin_update_player(GameWorld* world, const char* name,
                                    int level, int vocation,
                                    int64_t bank_balance,
                                    int x, int y, int z);

#endif /* TIBIAESP_GAME_SESSION_H */
