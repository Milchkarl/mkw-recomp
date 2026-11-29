// Windows: the C heaps' totals and a census of the process's committed private memory by allocation (MKW_PRIV_LOG).
// 0.1.19 at 1440 lines on 1.8.0 grew private bytes ~1.6 MB a frame (wcap0, #961 #967 #467) with Vulkan's heaps, pools,
// textures and uploads flat in the log: the growth was outside everything the runtime counts. The census walks the
// address space (VirtualQuery), sums MEM_PRIVATE committed bytes per allocation base and compares with the previous
// walk, so a log says whether it grows in the C heaps, in many new small allocations or in a few large ones, and their
// size and protection.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "platform.h"

void plat_heap_stats(uint64_t *in_use, uint64_t *free_bytes, uint64_t *mapped) {
    *in_use = *free_bytes = *mapped = 0;
    HANDLE heaps[64];
    DWORD n = GetProcessHeaps(64, heaps);
    for (DWORD i = 0; i < n && i < 64; i++) {
        HEAP_SUMMARY s = {.cb = sizeof s};
        if (!HeapSummary(heaps[i], 0, &s)) continue;
        *in_use += s.cbAllocated, *mapped += s.cbCommitted;
        *free_bytes += s.cbCommitted > s.cbAllocated ? s.cbCommitted - s.cbAllocated : 0;
    }
}

// Busy blocks of every process heap by size, and the change since the last call: which block size the heaps gain.
#define HB_N 7
static const uint64_t hb_lo[HB_N] = {0, 64u << 10, 512u << 10, 1u << 20, 2u << 20, 4u << 20, 16u << 20};
static const char *const hb_name[HB_N] = {"<64K", "64-512K", "512K-1M", "1-2M", "2-4M", "4-16M", ">=16M"};
static uint64_t hb_prev_n[HB_N], hb_prev_b[HB_N];
static int hb_have;

static void heap_blocks(char *out, size_t cap, size_t *len) {
    uint64_t n[HB_N] = {0}, b[HB_N] = {0}, t0 = plat_now_ns();
    HANDLE heaps[64];
    DWORD nh = GetProcessHeaps(64, heaps);
    for (DWORD h = 0; h < nh && h < 64; h++) {
        if (!HeapLock(heaps[h])) continue;
        PROCESS_HEAP_ENTRY e = {0};
        while (HeapWalk(heaps[h], &e)) {
            if (!(e.wFlags & PROCESS_HEAP_ENTRY_BUSY)) continue;
            int k = HB_N - 1;
            while (k > 0 && e.cbData < hb_lo[k]) k--;
            n[k]++, b[k] += e.cbData;
        }
        HeapUnlock(heaps[h]);
    }
    if (*len >= cap) return;
    int w = snprintf(out + *len, cap - *len, "; heap blocks (%.0f ms):", (plat_now_ns() - t0) / 1e6);
    if (w > 0) *len += (size_t)w;
    for (int k = 0; k < HB_N && *len < cap; k++) {
        w = hb_have ? snprintf(out + *len, cap - *len, " %s %llu %llu MiB (%+lld, %+lld MiB)", hb_name[k],
                               (unsigned long long)n[k], (unsigned long long)(b[k] >> 20),
                               (long long)(n[k] - hb_prev_n[k]), ((long long)b[k] - (long long)hb_prev_b[k]) >> 20)
                    : snprintf(out + *len, cap - *len, " %s %llu %llu MiB", hb_name[k], (unsigned long long)n[k],
                               (unsigned long long)(b[k] >> 20));
        if (w > 0) *len += (size_t)w;
        hb_prev_n[k] = n[k], hb_prev_b[k] = b[k];
    }
    hb_have = 1;
}

typedef struct { uintptr_t base; uint64_t bytes; DWORD prot; } Alloc;
static Alloc *prev;
static size_t nprev;

static int by_base(const void *a, const void *b) {
    uintptr_t x = ((const Alloc *)a)->base, y = ((const Alloc *)b)->base;
    return x < y ? -1 : x > y;
}

static int by_bytes_desc(const void *a, const void *b) {
    uint64_t x = ((const Alloc *)a)->bytes, y = ((const Alloc *)b)->bytes;
    return x < y ? 1 : x > y ? -1 : 0;
}

// One walk: allocations sorted by base (the walk's own order). NULL when out of memory.
static Alloc *walk(size_t *count) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    size_t n = 0, cap = 4096;
    Alloc *a = malloc(cap * sizeof *a);
    if (!a) return NULL;
    uintptr_t at = (uintptr_t)si.lpMinimumApplicationAddress, end = (uintptr_t)si.lpMaximumApplicationAddress;
    MEMORY_BASIC_INFORMATION m;
    while (at < end && VirtualQuery((void *)at, &m, sizeof m)) {
        if (m.State == MEM_COMMIT && m.Type == MEM_PRIVATE) {
            uintptr_t base = (uintptr_t)m.AllocationBase;
            if (n && a[n - 1].base == base) a[n - 1].bytes += m.RegionSize;
            else {
                if (n == cap) {
                    Alloc *g = realloc(a, (cap *= 2) * sizeof *a);
                    if (!g) return free(a), NULL;
                    a = g;
                }
                a[n++] = (Alloc){base, m.RegionSize, m.Protect};
            }
        }
        uintptr_t next = (uintptr_t)m.BaseAddress + m.RegionSize;
        if (next <= at) break;
        at = next;
    }
    *count = n;
    return a;
}

static int put(char *out, size_t cap, size_t *len, const char *fmt, uint64_t a, uint64_t b, uint64_t c) {
    if (*len >= cap) return 0;
    int k = snprintf(out + *len, cap - *len, fmt, a, b, c);
    if (k > 0) *len += (size_t)k;
    return 1;
}

size_t plat_private_census(char *out, size_t cap) {
    size_t n = 0, len = 0;
    Alloc *now = walk(&n);
    if (!now || !cap) return free(now), 0;
    uint64_t use, fr, map, total = 0, small = 0, mid = 0, large = 0;
    plat_heap_stats(&use, &fr, &map);
    for (size_t i = 0; i < n; i++) {
        uint64_t b = now[i].bytes;
        total += b;
        if (b < (1u << 20)) small += b;
        else if (b < (64u << 20)) mid += b;
        else large += b;
    }
    put(out, cap, &len, "C heaps %llu MiB allocated of %llu committed; ", use >> 20, map >> 20, 0);
    put(out, cap, &len, "private committed %llu MiB in %llu allocations", total >> 20, n, 0);
    put(out, cap, &len, " (under 1 MiB %llu MiB, 1-64 MiB %llu, 64 MiB and over %llu)", small >> 20, mid >> 20, large >> 20);
    if (prev) {
        // growth: allocations new since the last walk, or grown; the largest of them by what they added
        Alloc *grow = malloc((n ? n : 1) * sizeof *grow);
        size_t ng = 0, j = 0, nnew = 0;
        uint64_t added_new = 0, added_grown = 0, gone = 0;
        for (size_t i = 0; i < n; i++) {
            while (j < nprev && prev[j].base < now[i].base) gone += prev[j++].bytes;
            uint64_t before = j < nprev && prev[j].base == now[i].base ? prev[j++].bytes : 0;
            if (now[i].bytes <= before) {
                gone += before - now[i].bytes;
                continue;
            }
            uint64_t d = now[i].bytes - before;
            if (before) added_grown += d;
            else added_new += d, nnew++;
            if (grow) grow[ng++] = (Alloc){now[i].base, d, now[i].prot | (before ? 0x80000000u : 0)};
        }
        while (j < nprev) gone += prev[j++].bytes;
        put(out, cap, &len, "; since the last: %llu new allocations +%llu KiB, grown +%llu KiB", nnew, added_new >> 10,
            added_grown >> 10);
        put(out, cap, &len, ", gone or shrunk %llu KiB", gone >> 10, 0, 0);
        if (grow && ng) {
            qsort(grow, ng, sizeof *grow, by_bytes_desc);
            put(out, cap, &len, "; largest:", 0, 0, 0);
            for (size_t i = 0; i < ng && i < 6; i++)
                put(out, cap, &len, grow[i].prot & 0x80000000u ? " +%llu KiB at %#llx (grown, protect %#llx)"
                                                                : " %llu KiB at %#llx (new, protect %#llx)",
                    grow[i].bytes >> 10, grow[i].base, grow[i].prot & 0x7fffffffu);
        }
        free(grow);
    }
    heap_blocks(out, cap, &len);
    qsort(now, n, sizeof *now, by_base);
    free(prev);
    prev = now, nprev = n;
    return len < cap ? len : cap - 1;
}
