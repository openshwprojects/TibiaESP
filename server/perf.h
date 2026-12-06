/*
 * perf.h - always-on, near-zero-cost section profiler.
 *
 * Each section keeps a call count, total and worst-case microseconds, so the
 * same build that serves players can show where its time goes (ESP32 serial
 * "perf", PC: TIBIAESP_PERF_SECONDS=n prints every n seconds).
 */
#ifndef TIBIAESP_PERF_H
#define TIBIAESP_PERF_H

#include <stdint.h>

enum PerfSection {
    PERF_LOOP = 0,          /* one main-loop round, without the select wait */
    PERF_PACKETS,           /* decoding and handling client packets */
    PERF_WORLD_TICK,        /* game_world_tick() */
    PERF_MONSTER_AI,        /* monster decisions inside the world tick */
    PERF_PATHFIND,          /* monster step selection (greedy/BFS) */
    PERF_MAP_DESCRIPTION,   /* full map / floor / row descriptions */
    PERF_SESSION_TICK,      /* game_session_tick() for every player */
    PERF_FLUSH,             /* sealing (XTEA) and sending coalesced frames */
    PERF_PLAYER_BOT_AI,     /* player-bot decisions inside a session tick */
    PERF_PLAYER_BOT_PATHFIND, /* player-bot chase/path selection */
    PERF_CORE_SECTION_COUNT,
    PERF_AI_META_GOAL = PERF_CORE_SECTION_COUNT,
    PERF_AI_PERCEPTION,
    PERF_AI_FLOOR_SCAN,
    PERF_AI_LOOT_EQUIP,
    PERF_AI_ROOK_NAV,
    PERF_AI_ROOK_BFS,
    PERF_AI_ML_NAV,
    PERF_AI_NPC_QUEUE,
    PERF_AI_CHAT_SOCIAL,
    PERF_AI_DIRECTOR_TICK,
    PERF_WALK_QUEUE,
    PERF_COMBAT_TICK,
    PERF_BROADCAST_MOVE,
    PERF_CREATURE_LOOKUP,
    PERF_TILE_QUERY,
    PERF_MONSTER_SPAWN,
    PERF_FLOOR_DECAY,
    PERF_HTTP_API,
    PERF_AI_ML_REV_BUILD,
    PERF_AI_ML_SEC_BUILD,
    PERF_AI_ML_STUCK,
    PERF_AI_ML_BFS_WIDE,
    PERF_AI_ML_VTRANS,
    PERF_AI_ML_VENORE,
    PERF_AI_ML_POCKET,
    PERF_BOT_PREAMBLE,
    PERF_BOT_SPELLS,
    PERF_BOT_SOCIAL,
    PERF_BOT_PK_PVP,
    PERF_BOT_HUNT_ACT,
    PERF_SECTION_COUNT
};

uint32_t perf_now_us(void);
void     perf_add(int section, uint32_t elapsed_us);
void     perf_add_many(int section, uint32_t calls, uint32_t elapsed_us);
void     perf_add_bytes(uint32_t bytes, uint32_t frames);
/* One call per bot BFS attempt (nodes expanded; found is boolean). */
void     perf_add_bot_bfs(uint32_t nodes, int found);
/* One call per target scan, with the player/monster records inspected. */
void     perf_add_bot_perception(uint32_t candidates);
/* Per client opcode; anything slower than PERF_SLOW_US is also logged. */
void     perf_add_opcode(uint8_t opcode, uint32_t elapsed_us, const char* detail);

#define PERF_SLOW_US 20000u
void     perf_reset(void);
/* Human readable table of every section since the last reset. */
int      perf_report(char* out, int cap);

#ifdef __cplusplus
struct PerfScopeTimer {
    int section;
    uint32_t t0;
    inline PerfScopeTimer(int sec) : section(sec), t0(perf_now_us()) {}
    inline ~PerfScopeTimer() { perf_add(section, perf_now_us() - t0); }
};
#define PERF_SCOPE(sec) PerfScopeTimer _perf_scope_##__LINE__(sec)
#endif

#endif /* TIBIAESP_PERF_H */
