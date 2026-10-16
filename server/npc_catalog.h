/*
 * npc_catalog.h - compact loader for the original CipSoft .npc scripts.
 *
 * Only the identity/spawn header is resident.  Behaviour lines stay in
 * LittleFS and are scanned through a bounded buffer when a nearby player
 * speaks.  This keeps the Rookgaard catalogue useful on the ESP32 target
 * without building the original server's large in-memory behaviour tree.
 */
#ifndef TIBIAESP_NPC_CATALOG_H
#define TIBIAESP_NPC_CATALOG_H

#include <stdint.h>

#include "config.h"

#define NPC_CATALOG_MAX_NPCS       360
#define NPC_CATALOG_NAME_CAPACITY  32
#define NPC_CATALOG_FILE_CAPACITY  64

/* The original Rookgaard NPC homes occupy this rectangle.  Passing a full
 * CipSoft npc/ directory therefore still indexes only the island population
 * used by this server build. */
#define NPC_ROOK_MIN_X ROOKGAARD_MIN_X
#define NPC_ROOK_MAX_X ROOKGAARD_MAX_X
#define NPC_ROOK_MIN_Y ROOKGAARD_MIN_Y
#define NPC_ROOK_MAX_Y ROOKGAARD_MAX_Y

enum NpcSex {
    NPC_SEX_UNKNOWN,
    NPC_SEX_MALE,
    NPC_SEX_FEMALE
};

enum NpcSituation {
    NPC_SITUATION_DEFAULT,
    NPC_SITUATION_ADDRESS,
    NPC_SITUATION_BUSY,
    NPC_SITUATION_VANISH
};

struct NpcOutfitDefinition {
    uint16_t look_type;
    uint16_t look_item;
    uint8_t colors[4];             /* head, body, legs, feet */
};

struct NpcDefinition {
    char file_name[NPC_CATALOG_FILE_CAPACITY];
    char name[NPC_CATALOG_NAME_CAPACITY];
    uint8_t sex;
    uint16_t race;
    NpcOutfitDefinition outfit;
    uint16_t home_x;
    uint16_t home_y;
    uint8_t home_z;
    uint8_t radius;
    uint16_t go_strength;
    uint16_t speed;                /* classic GoStrength * 2 + 80 */
    uint32_t script_offset;
    uint32_t script_length;
    uint8_t script_cached;
    uint8_t is_banker;
};

enum NpcActionKind {
    NPC_ACTION_NONE         = 0,
    NPC_ACTION_DELETE_MONEY = 1 << 0,
    NPC_ACTION_CREATE_MONEY = 1 << 1,
    NPC_ACTION_CREATE_ITEM  = 1 << 2,
    NPC_ACTION_DELETE_ITEM  = 1 << 3,
    NPC_ACTION_PROFESSION   = 1 << 4,
    NPC_ACTION_START_POS    = 1 << 5,
    NPC_ACTION_TELEPORT     = 1 << 6,
    NPC_ACTION_EFFECT_OPP   = 1 << 7,
    NPC_ACTION_SET_QUEST    = 1 << 8,
    NPC_ACTION_TEACH_SPELL  = 1 << 9,
    NPC_ACTION_SET_HP       = 1 << 10,
    NPC_ACTION_CURE_BURNING = 1 << 11,
    NPC_ACTION_CURE_POISON  = 1 << 12
};

struct NpcReplyResult {
    uint8_t topic;
    int set_topic;
    uint8_t data;
    int set_data;
    uint16_t trade_type;
    int set_type;
    uint32_t trade_amount;
    int set_amount;
    uint32_t trade_price;
    int set_price;
    uint16_t action_flags;
    uint16_t create_type;
    uint16_t delete_type;
    uint16_t profession;
    uint16_t start_x;
    uint16_t start_y;
    uint8_t  start_z;
    uint16_t teleport_x;
    uint16_t teleport_y;
    uint8_t  teleport_z;
    uint8_t  effect_opp;
    uint16_t quest_id;
    uint8_t  quest_value;
    uint16_t spell_id;
    uint16_t target_hp;
};

struct NpcReplyContext {
    const char* player_name;
    uint16_t level;
    uint8_t sex;
    uint8_t premium;
    uint8_t pz_block;
    uint8_t vocation;
    uint8_t topic;
    uint8_t data;
    uint16_t trade_type;
    uint32_t trade_amount;
    uint32_t trade_price;
    uint32_t player_money;
    uint32_t item_count;
    uint32_t (*count_item_callback)(void* user_data, uint16_t item_type);
    uint32_t (*get_quest_callback)(void* user_data, uint16_t quest_id);
    int (*spell_known_callback)(void* user_data, uint16_t spell_id);
    uint8_t blessings;
    uint16_t hp;
    uint8_t burning;
    uint8_t poison;
    void* user_data;

    NpcReplyContext()
        : player_name(0), level(0), sex(0), premium(0), pz_block(0), vocation(0),
          topic(0), data(0), trade_type(0), trade_amount(0), trade_price(0),
          player_money(0), item_count(0),
          count_item_callback(0), get_quest_callback(0), spell_known_callback(0),
          blessings(0), hp(0), burning(0), poison(0), user_data(0)
    {
    }
};

/* map_root is the directory containing npc/, mon/, origmap/, and dat/. */
int npc_catalog_init(const char* map_root);
int npc_catalog_ready(void);
unsigned npc_catalog_count(void);
const NpcDefinition* npc_catalog_at(unsigned index);
const NpcDefinition* npc_catalog_find_name(const char* name);

uint16_t npc_spell_min_level(uint16_t spell_id);
const char* npc_spell_name(uint16_t spell_id);
const char* npc_spell_words(uint16_t spell_id);

/* Evaluate dialogue rules against the source .npc scripts:
 * situation, ordered text patterns, number capture (%1), sex/premium/level,
 * conversation topic, item/money conditions, repeat (*) replies, Idle,
 * and %N/%T/%P/%A response formatting.
 *
 * Returns 1 when a behaviour matched (response may be empty for NOP/Idle), 0
 * for no match or an I/O error. idle is set when the selected action contains
 * Idle. result receives trade/topic actions when non-null.
 */
int npc_catalog_reply(const NpcDefinition* definition,
                      uint8_t situation,
                      const NpcReplyContext* context,
                      const char* text,
                      char* response,
                      unsigned response_capacity,
                      int* idle,
                      NpcReplyResult* result = 0);

const char* npc_catalog_last_error(void);

#endif /* TIBIAESP_NPC_CATALOG_H */
