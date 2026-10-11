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

#define NPC_CATALOG_MAX_NPCS       24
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
};

struct NpcReplyContext {
    const char* player_name;
    uint16_t level;
    uint8_t sex;
    uint8_t premium;
};

/* map_root is the directory containing npc/, mon/, origmap/, and dat/. */
int npc_catalog_init(const char* map_root);
int npc_catalog_ready(void);
unsigned npc_catalog_count(void);
const NpcDefinition* npc_catalog_at(unsigned index);
const NpcDefinition* npc_catalog_find_name(const char* name);

/* Evaluate the safe, read-only subset needed for ordinary conversation:
 * situation, ordered text patterns, sex/premium/level conditions, repeat (*)
 * replies, Idle, and %N/%T response formatting.  Stateful trade/quest actions
 * deliberately remain disabled until inventory transactions can be atomic.
 *
 * Returns 1 when a behaviour matched (response may be empty for NOP/Idle), 0
 * for no match or an I/O error.  idle is set when the selected action contains
 * Idle, allowing the caller to release the interlocutor.
 */
int npc_catalog_reply(const NpcDefinition* definition,
                      uint8_t situation,
                      const NpcReplyContext* context,
                      const char* text,
                      char* response,
                      unsigned response_capacity,
                      int* idle);

const char* npc_catalog_last_error(void);

#endif /* TIBIAESP_NPC_CATALOG_H */
