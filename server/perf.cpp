/*
 * perf.cpp - see perf.h
 */
#include "perf.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#include <esp_timer.h>
#elif defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#endif

struct PerfCounter {
    uint32_t calls;
    uint32_t max_us;
    uint64_t total_us;
};

static PerfCounter g_perf[PERF_SECTION_COUNT];

struct PerfOpcode {
    uint32_t calls;
    uint32_t total_us;
    uint32_t max_us;
};
static PerfOpcode g_perf_opcodes[256];
static uint64_t g_perf_bytes;
static uint32_t g_perf_frames;
static uint64_t g_perf_since_us;
static int g_perf_window_initialized;

struct PerfBotCounters {
    uint64_t bfs_calls;
    uint64_t bfs_nodes;
    uint64_t bfs_found;
    uint64_t perception_scans;
    uint64_t perception_candidates;
};
static PerfBotCounters g_perf_bots;

static const char* const k_names[PERF_SECTION_COUNT] = {
    "loop round", "client packets", "world tick", "monster AI",
    "pathfinding", "map descriptions", "session ticks", "flush (xtea+send)",
    "player bot AI", "bot pathfinding",
    "  ai:meta_goal", "  ai:perception", "  ai:floor_scan", "  ai:loot_equip",
    "  ai:rook_nav", "  ai:rook_bfs", "  ai:ml_nav", "  ai:npc_shop",
    "  ai:chat_social", "  ai:director_tick", "  sess:walk_step", "  sess:combat",
    "  world:bcast_move", "  world:creat_find", "  world:tile_walk",
    "  world:mon_spawn", "  world:floor_tick", "  http:api",
    "  ml:rev_build", "  ml:sec_build", "  ml:stuck", "  ml:bfs_wide", "  ml:vtrans",
    "  ml:venore", "  ml:pocket",
    "  bot:preamble", "  bot:spells", "  bot:social", "  bot:pk_pvp", "  bot:hunt_act"
};

/* Append while preserving snprintf's null termination and return the number of
 * bytes actually stored for the caller.  In particular, optional opcode
 * rows cannot make the small ESP32 serial report advertise a truncated size. */
static int perf_report_append(char* out, int cap, int offset,
                              const char* format, ...)
{
    if (!out || cap <= 0 || offset < 0 || offset >= cap - 1) {
        return offset < 0 ? 0 : offset;
    }
    va_list args;
    va_start(args, format);
    int written = vsnprintf(out + offset, (size_t)(cap - offset), format, args);
    va_end(args);
    if (written < 0) {
        out[offset] = '\0';
        return offset;
    }
    if (written >= cap - offset) {
        return cap - 1;
    }
    return offset + written;
}

#if defined(__GNUC__) || defined(__clang__)
#define PERF_LIKELY(x)   __builtin_expect(!!(x), 1)
#define PERF_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define PERF_LIKELY(x)   (x)
#define PERF_UNLIKELY(x) (x)
#endif

#if defined(_WIN32) && !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
static uint64_t s_perf_qpc_freq = 0u;
static int s_perf_qpc_is_10mhz = 0;
#endif

static uint64_t perf_now_us64(void)
{
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
    return (uint64_t)esp_timer_get_time();
#elif defined(_WIN32)
    LARGE_INTEGER counter;
    if (PERF_LIKELY(s_perf_qpc_is_10mhz)) {
        QueryPerformanceCounter(&counter);
        return (uint64_t)counter.QuadPart / (uint64_t)10u;
    }
    if (s_perf_qpc_freq == 0u) {
        LARGE_INTEGER frequency;
        if (QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0) {
            s_perf_qpc_freq = (uint64_t)frequency.QuadPart;
            s_perf_qpc_is_10mhz = (s_perf_qpc_freq == (uint64_t)10000000u) ? 1 : 0;
        }
    }
    QueryPerformanceCounter(&counter);
    uint64_t ticks = (uint64_t)counter.QuadPart;
    if (s_perf_qpc_is_10mhz) {
        return ticks / (uint64_t)10u;
    }
    if (s_perf_qpc_freq == 0u) {
        return 0u;
    }
    /* Dividing first avoids overflowing a signed 64-bit product on Windows
     * machines with long uptimes and high QPC frequencies. */
    return (ticks / s_perf_qpc_freq) * (uint64_t)1000000u +
           ((ticks % s_perf_qpc_freq) * (uint64_t)1000000u) / s_perf_qpc_freq;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * (uint64_t)1000000u +
           (uint64_t)ts.tv_nsec / 1000u;
#endif
}

static void perf_ensure_window_initialized(void)
{
    if (PERF_UNLIKELY(!g_perf_window_initialized)) {
        g_perf_since_us = perf_now_us64();
        g_perf_window_initialized = 1;
    }
}

uint32_t perf_now_us(void)
{
#if defined(_WIN32) && !defined(ESP_PLATFORM) && !defined(ARDUINO) && !defined(ESP32)
    if (PERF_LIKELY(s_perf_qpc_is_10mhz && g_perf_window_initialized)) {
        LARGE_INTEGER counter;
        QueryPerformanceCounter(&counter);
        return (uint32_t)((uint64_t)counter.QuadPart / (uint64_t)10u);
    }
#endif
    /* Start the report window at the first timed operation, not after that
     * operation has already been added to the counters. Section timers
     * deliberately retain modulo-2^32 subtraction: every measured operation
     * is far shorter than one microsecond-clock wrap. */
    uint64_t now64 = perf_now_us64();
    if (PERF_UNLIKELY(!g_perf_window_initialized)) {
        g_perf_since_us = now64;
        g_perf_window_initialized = 1;
    }
    return (uint32_t)now64;
}

void perf_add(int section, uint32_t elapsed_us)
{
    if (PERF_UNLIKELY((unsigned)section >= (unsigned)PERF_SECTION_COUNT)) {
        return;
    }
    if (PERF_UNLIKELY(!g_perf_window_initialized)) {
        perf_ensure_window_initialized();
    }
    PerfCounter* c = &g_perf[section];
    ++c->calls;
    c->total_us += elapsed_us;
    if (elapsed_us > c->max_us) {
        c->max_us = elapsed_us;
    }
}

void perf_add_many(int section, uint32_t calls, uint32_t elapsed_us)
{
    if (section < 0 || section >= PERF_SECTION_COUNT || calls == 0u) {
        return;
    }
    if (!g_perf_window_initialized) {
        perf_ensure_window_initialized();
    }
    PerfCounter* c = &g_perf[section];
    c->calls += calls;
    c->total_us += elapsed_us;
    uint32_t avg_each = elapsed_us / calls;
    if (avg_each > c->max_us) {
        c->max_us = avg_each;
    }
}

void perf_add_opcode(uint8_t opcode, uint32_t elapsed_us, const char* detail)
{
    perf_ensure_window_initialized();
    PerfOpcode* o = &g_perf_opcodes[opcode];
    ++o->calls;
    o->total_us += elapsed_us;
    if (elapsed_us > o->max_us) {
        o->max_us = elapsed_us;
    }
    if (elapsed_us >= PERF_SLOW_US) {
        printf("[PERF] slow client packet 0x%02X took %lu ms%s%s\n", (unsigned)opcode,
               (unsigned long)(elapsed_us / 1000u), detail ? ": " : "", detail ? detail : "");
    }
}

void perf_add_bytes(uint32_t bytes, uint32_t frames)
{
    perf_ensure_window_initialized();
    g_perf_bytes += bytes;
    g_perf_frames += frames;
}

void perf_add_bot_bfs(uint32_t nodes, int found)
{
    perf_ensure_window_initialized();
    ++g_perf_bots.bfs_calls;
    g_perf_bots.bfs_nodes += nodes;
    if (found) {
        ++g_perf_bots.bfs_found;
    }
}

void perf_add_bot_perception(uint32_t candidates)
{
    perf_ensure_window_initialized();
    ++g_perf_bots.perception_scans;
    g_perf_bots.perception_candidates += candidates;
}

void perf_reset(void)
{
    memset(g_perf, 0, sizeof(g_perf));
    memset(g_perf_opcodes, 0, sizeof(g_perf_opcodes));
    memset(&g_perf_bots, 0, sizeof(g_perf_bots));
    g_perf_bytes = 0;
    g_perf_frames = 0;
    g_perf_since_us = perf_now_us64();
    g_perf_window_initialized = 1;
}

int perf_report(char* out, int cap)
{
    if (!out || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    perf_ensure_window_initialized();
    uint64_t now_us = perf_now_us64();
    uint64_t window_us = now_us >= g_perf_since_us
        ? now_us - g_perf_since_us : 0u;
    uint64_t cpu_denominator_us = window_us ? window_us : 1u;
    double window_s = (double)cpu_denominator_us / 1e6;
    int n = perf_report_append(
        out, cap, 0,
        "perf over %.1f s: %lu frames, %lu KB sent (%.1f KB/s)\n"
        "%-18s %9s %10s %9s %8s %7s\n",
        window_s, (unsigned long)g_perf_frames,
        (unsigned long)(g_perf_bytes / 1024),
        (double)g_perf_bytes / 1024.0 / window_s,
        "section", "calls", "total ms", "avg us", "max us", "cpu %");
    for (int i = 0; i < PERF_SECTION_COUNT && n < cap - 1; ++i) {
        const PerfCounter* c = &g_perf[i];
        if (i >= PERF_CORE_SECTION_COUNT && c->calls == 0) {
            continue;
        }
        double avg = c->calls ? (double)c->total_us / c->calls : 0.0;
        n = perf_report_append(
            out, cap, n, "%-18s %9lu %10.1f %9.1f %8lu %6.2f%%\n",
            k_names[i], (unsigned long)c->calls, c->total_us / 1000.0, avg,
            (unsigned long)c->max_us,
            100.0 * (double)c->total_us / (double)cpu_denominator_us);
    }
    uint64_t bfs_failed = g_perf_bots.bfs_calls >= g_perf_bots.bfs_found
        ? g_perf_bots.bfs_calls - g_perf_bots.bfs_found : 0u;
    double bfs_avg = g_perf_bots.bfs_calls
        ? (double)g_perf_bots.bfs_nodes / g_perf_bots.bfs_calls : 0.0;
    double perception_avg = g_perf_bots.perception_scans
        ? (double)g_perf_bots.perception_candidates / g_perf_bots.perception_scans : 0.0;
    n = perf_report_append(
        out, cap, n,
        "bot BFS: %" PRIu64 " calls, %" PRIu64 " nodes (%.1f/call), "
        "%" PRIu64 " found, %" PRIu64 " failed\n"
        "bot perception: %" PRIu64 " scans, %" PRIu64
        " candidates (%.1f/scan)\n",
        g_perf_bots.bfs_calls,
        g_perf_bots.bfs_nodes, bfs_avg,
        g_perf_bots.bfs_found,
        bfs_failed,
        g_perf_bots.perception_scans,
        g_perf_bots.perception_candidates,
        perception_avg);
    /* the five client opcodes that cost the most time */
    uint8_t shown[256];
    memset(shown, 0, sizeof(shown));
    for (int k = 0; k < 5 && n < cap - 1; ++k) {
        int best = -1;
        for (int op = 0; op < 256; ++op) {
            if (!shown[op] && g_perf_opcodes[op].calls &&
                (best < 0 || g_perf_opcodes[op].total_us > g_perf_opcodes[best].total_us)) {
                best = op;
            }
        }
        if (best < 0) break;
        shown[best] = 1;
        const PerfOpcode* o = &g_perf_opcodes[best];
        char line[128];
        int line_len = snprintf(
            line, sizeof(line),
            "  opcode 0x%02X %7lu calls %9.1f ms total %8.1f us avg %7lu us max\n",
            best, (unsigned long)o->calls, o->total_us / 1000.0,
            (double)o->total_us / o->calls, (unsigned long)o->max_us);
        if (line_len <= 0 || line_len >= (int)sizeof(line) || line_len >= cap - n) {
            break;
        }
        memcpy(out + n, line, (size_t)line_len + 1);
        n += line_len;
    }
    return n;
}
