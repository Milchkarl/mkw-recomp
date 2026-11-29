// The overlay's 1 % and 0.1 % lows (perf_lows.h): a ring of the last 1000 game frame intervals, sorted on demand
// (twice a second, ~20 us for 1000 values), so the per-frame cost is one store.
#include "ui/menu/perf_lows.h"

#include <stdlib.h>
#include <string.h>

#define RING 1000
static uint32_t g_ring[RING];   // microseconds: an interval over 2 s never comes in (perf_tick drops it)
static int g_head, g_count;

void perf_lows_reset(void) { g_head = g_count = 0; }

void perf_lows_add(uint64_t frame_ns) {
    g_ring[g_head] = (uint32_t)(frame_ns / 1000);
    g_head = (g_head + 1) % RING;
    if (g_count < RING) g_count++;
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

int perf_lows_fps(float *low1, float *low01) {
    if (g_count < 100) return 0;
    uint32_t s[RING];
    int n = g_count;
    memcpy(s, g_ring, (size_t)n * sizeof *s);
    qsort(s, (size_t)n, sizeof *s, cmp_u32);
    // the best of the worst 1 % and 0.1 % of the intervals, as a rate (the usual definition of a "1 % low"); at least
    // one frame each, so the 0.1 % of fewer than 1000 frames is the worst one
    int k1 = n / 100 > 0 ? n / 100 : 1, k01 = n / 1000 > 0 ? n / 1000 : 1;
    uint32_t p1 = s[n - k1], p01 = s[n - k01];
    *low1 = p1 ? 1e6f / (float)p1 : 0, *low01 = p01 ? 1e6f / (float)p01 : 0;
    return 1;
}
