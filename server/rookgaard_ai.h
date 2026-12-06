/*
 * rookgaard_ai.h - Persistent Rookgaard AI Players & Layer-2 Meta-Controller.
 *
 * Account-backed AI adventurers (accounts 900001..900030) that start at Level 1
 * in Rookgaard Temple, join on staggered intervals, hunt food (sheep/rabbits),
 * heal at Cipfried, hunt level-appropriate EXP dungeons, loot & auto-equip
 * upgrades, sell spare gear at Obi / Al Dee, and occasionally return to town
 * to log out and persist their progress across server restarts.
 */
#ifndef TIBIAESP_ROOKGAARD_AI_H
#define TIBIAESP_ROOKGAARD_AI_H

#include <stdint.h>

struct GameWorld;
struct GameSession;

#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define MAX_PERSISTENT_AI_PLAYERS 4
#else
#define MAX_PERSISTENT_AI_PLAYERS 1000
#endif

enum AiMetaGoal {
    AI_GOAL_OFFLINE      = 0,
    AI_GOAL_SPAWN_PREP   = 1,
    AI_GOAL_HEAL_TEMPLE  = 2,
    AI_GOAL_HUNT_FOOD    = 3,
    AI_GOAL_SELL_SHOP    = 4,
    AI_GOAL_HUNT_EXP     = 5,
    AI_GOAL_RETREAT_TOWN = 6,
    AI_GOAL_LOGOUT_CITY  = 7,
    AI_GOAL_ORACLE       = 8,
    AI_GOAL_ROAM         = 9,
    AI_GOAL_PK_HUNT      = 10,
    AI_GOAL_PK_DEFEND    = 11,
    AI_GOAL_PK_EVADE     = 12,
    AI_GOAL_PLAYER_TRADE = 13
};

struct AiDirectorConfig {
    uint8_t  enabled;
    uint16_t target_online;
    uint16_t join_interval_sec;
    uint8_t  city_logout_enabled;
    uint8_t  rook_newbie_kit;
    uint8_t  allow_oracle_mainland;
};

struct AiTelemetryStats {
    uint32_t npc_queue_joins;
    uint32_t npc_queue_waits;
    uint32_t npc_queue_served;
    uint32_t floor_pickups;
    uint32_t mine_claims;
    uint32_t mine_warnings;
    uint32_t mine_yields;
    uint32_t chat_replies;
    uint32_t llm_stub_requests;
    uint32_t llm_stub_replies;
    uint32_t trade_yells;
    uint32_t trade_channel_ads;
    uint32_t player_trades;
    uint32_t roam_trips;
    uint32_t oracle_graduations;
    uint32_t pk_attacks;
    uint32_t pk_kills;
    uint32_t pk_defenses;
    uint32_t pk_escapes;
    uint32_t bounty_kills;
};

struct AiPlayerTelemetry {
    uint16_t roster_index;
    uint16_t player_index;
    uint8_t  online;
    uint16_t session_slot;
    uint32_t account_number;
    char     name[32];
    uint16_t level;
    uint8_t  vocation;
    uint8_t  nationality;
    char     nationality_code[8];
    uint8_t  is_rookstayer;
    uint16_t queue_pos;
    uint16_t health;
    uint16_t max_health;
    uint16_t food_seconds;
    uint16_t food_items;
    uint32_t gold;
    uint32_t bank_balance;
    uint16_t eq_score;
    uint16_t weapon_id;
    uint16_t shield_id;
    uint8_t  total_armor;
    uint8_t  skull;
    uint8_t  in_party;
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    uint8_t  goal;
    char     goal_name[24];
    char     zone_name[32];
    char     status_text[64];
};

#define AI_LLM_QUEUE_CAP 16

struct AiLlmChatRequest {
    uint32_t request_id;
    uint32_t created_ms;
    uint16_t channel_id;
    uint8_t  talk_type;
    uint8_t  vocation;
    uint8_t  nationality;
    char     nationality_code[8];
    uint16_t level;
    uint16_t x;
    uint16_t y;
    uint8_t  z;
    char     bot_name[32];
    char     speaker_name[32];
    char     goal[24];
    char     zone[32];
    char     text[160];
};

typedef int (*AiLlmHookFn)(const AiLlmChatRequest* req, char* out_reply, unsigned out_cap);

void        ai_director_init(const char* state_root);
void        ai_director_enable_rookgaard_defaults(GameWorld* world, int save_cfg);
int         ai_director_fresh_wipe_world(GameWorld* world, uint32_t now_ms);
int         ai_director_fresh_wipe_world_ex(GameWorld* world, uint32_t now_ms, int save_initial_chars);
int         ai_director_apply_preset(GameWorld* world, const char* mode, const char* city, uint32_t now_ms);
int         ai_director_save_state(const GameWorld* world);
void        ai_director_freeze_shutdown_state(const GameWorld* world);
int         ai_director_load_and_restore(GameWorld* world, uint32_t now_ms);
void        ai_director_get_config(AiDirectorConfig* out_cfg);
void        ai_director_set_config(GameWorld* world, const AiDirectorConfig* cfg, uint32_t now_ms);
void        ai_director_get_stats(AiTelemetryStats* out_stats);
int         ai_director_spawn_next_now(GameWorld* world, uint32_t now_ms);
int         ai_director_rook_newbie_kit_enabled(void);
void        ai_director_tick(GameWorld* world, uint32_t now_ms);
int         ai_director_timeout_ms(uint32_t now_ms);
uint32_t    ai_director_next_join_remaining_sec(uint32_t now_ms);
int         ai_director_online_count(const GameWorld* world);
int         ai_director_get_roster(const GameWorld* world, AiPlayerTelemetry* out_entries, int max_entries);
const char* ai_director_goal_name(uint8_t goal);
const char* ai_director_player_goal_label(const GameSession* s);
void        ai_chat_set_llm_callback(AiLlmHookFn fn);
int         ai_chat_poll_llm_requests(AiLlmChatRequest* out_reqs, int max_reqs);
int         ai_chat_submit_llm_reply(uint32_t request_id, const char* bot_name, const char* reply_text);

#endif /* TIBIAESP_ROOKGAARD_AI_H */
