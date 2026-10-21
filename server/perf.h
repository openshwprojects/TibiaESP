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
    PERF_SECTION_COUNT
};

uint32_t perf_now_us(void);
void     perf_add(int section, uint32_t elapsed_us);
void     perf_add_bytes(uint32_t bytes, uint32_t frames);
/* Per client opcode; anything slower than PERF_SLOW_US is also logged. */
void     perf_add_opcode(uint8_t opcode, uint32_t elapsed_us, const char* detail);

#define PERF_SLOW_US 20000u
void     perf_reset(void);
/* Human readable table of every section since the last reset. */
int      perf_report(char* out, int cap);

#endif /* TIBIAESP_PERF_H */
