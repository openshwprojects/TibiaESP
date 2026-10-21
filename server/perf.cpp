/*
 * perf.cpp - see perf.h
 */
#include "perf.h"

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
static uint32_t g_perf_since_us;

static const char* const k_names[PERF_SECTION_COUNT] = {
    "loop round", "client packets", "world tick", "monster AI",
    "pathfinding", "map descriptions", "session ticks", "flush (xtea+send)"
};

uint32_t perf_now_us(void)
{
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
    return (uint32_t)esp_timer_get_time();
#elif defined(_WIN32)
    static LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    if (frequency.QuadPart == 0) {
        QueryPerformanceFrequency(&frequency);
    }
    QueryPerformanceCounter(&counter);
    return (uint32_t)((counter.QuadPart * 1000000) / frequency.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u);
#endif
}

void perf_add(int section, uint32_t elapsed_us)
{
    if (section < 0 || section >= PERF_SECTION_COUNT) {
        return;
    }
    PerfCounter* c = &g_perf[section];
    ++c->calls;
    c->total_us += elapsed_us;
    if (elapsed_us > c->max_us) {
        c->max_us = elapsed_us;
    }
}

void perf_add_opcode(uint8_t opcode, uint32_t elapsed_us, const char* detail)
{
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
    g_perf_bytes += bytes;
    g_perf_frames += frames;
}

void perf_reset(void)
{
    memset(g_perf, 0, sizeof(g_perf));
    memset(g_perf_opcodes, 0, sizeof(g_perf_opcodes));
    g_perf_bytes = 0;
    g_perf_frames = 0;
    g_perf_since_us = perf_now_us();
}

int perf_report(char* out, int cap)
{
    uint32_t window_us = perf_now_us() - g_perf_since_us;
    double window_s = window_us / 1e6;
    if (window_s <= 0) window_s = 1e-6;
    int n = snprintf(out, (size_t)cap,
                     "perf over %.1f s: %lu frames, %lu KB sent (%.1f KB/s)\n"
                     "%-18s %9s %10s %9s %8s %7s\n",
                     window_s, (unsigned long)g_perf_frames,
                     (unsigned long)(g_perf_bytes / 1024),
                     (double)g_perf_bytes / 1024.0 / window_s,
                     "section", "calls", "total ms", "avg us", "max us", "cpu %");
    for (int i = 0; i < PERF_SECTION_COUNT && n > 0 && n < cap; ++i) {
        const PerfCounter* c = &g_perf[i];
        double avg = c->calls ? (double)c->total_us / c->calls : 0.0;
        n += snprintf(out + n, (size_t)(cap - n), "%-18s %9lu %10.1f %9.1f %8lu %6.2f%%\n",
                      k_names[i], (unsigned long)c->calls, c->total_us / 1000.0, avg,
                      (unsigned long)c->max_us, 100.0 * (double)c->total_us / window_us);
    }
    /* the five client opcodes that cost the most time */
    uint8_t shown[256];
    memset(shown, 0, sizeof(shown));
    for (int k = 0; k < 5 && n > 0 && n < cap; ++k) {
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
        n += snprintf(out + n, (size_t)(cap - n),
                      "  opcode 0x%02X %7lu calls %9.1f ms total %8.1f us avg %7lu us max\n",
                      best, (unsigned long)o->calls, o->total_us / 1000.0,
                      (double)o->total_us / o->calls, (unsigned long)o->max_us);
    }
    return n;
}
