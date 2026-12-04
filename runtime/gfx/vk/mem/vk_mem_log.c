#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "host.h"
#include "nvn_api.h"
#include "nvn_pool_index.h"
#include "vk.h"
#include "vk_exec.h"
#include "vk_mem_internal.h"
#include "platform/platform.h"

// ---------------------------------------------------------------- census
static volatile int64_t traffic[VK_MCLS_N][VK_MUSE_N];

// MKW_COUNT_LOCAL (default 1; 0: as before; "ab"): what every draw counts (this census, the uniform snapshot's hits
// in vk_usnap.c, the ring of the last programs drawn in vk_exec_dstat.c) is kept by the thread that records and added
// up when its chunk or its submission ends. The callers were the replay alone, one writer at a time; with
// MKW_REPLAY_PAR every chunk thread makes these adds, about ten per draw here, to the same few cache lines, which then
// move between the cores at every draw. Four-player race, 5 chunk threads, MKW_TRACE=draw's stage times on the chunk
// threads (MKW_REPLAY_PAR_DRAW_TIMES): 7.06 -> 6.89 us a draw, uniform blocks 0.77 -> 0.57, pipeline bind and state
// 0.92 -> 0.83 (#600, Ryzen 7 3700X, cl-s4-0 and cl-s4-1, 26/11/2026).
int vk_count_local(void) {
    static int m = -1;
    if (m < 0) m = rt_knob("COUNT_LOCAL", "1");
    return RT_KNOB_ON(m);
}

static _Thread_local int64_t traffic_t[VK_MCLS_N][VK_MUSE_N];
static _Thread_local int traffic_any;

// About ten adds per draw. Without MKW_COUNT_LOCAL: a plain add, not a locked one (an add racing another thread's or
// the census's reset may be lost).
void vk_mem_count(int cls, int use, uint64_t bytes) {
    if ((unsigned)cls >= VK_MCLS_N || (unsigned)use >= VK_MUSE_N) return;
    if (vk_count_local()) {
        traffic_t[cls][use] += (int64_t)bytes, traffic_any = 1;
        return;
    }
    __atomic_store_n(&traffic[cls][use], __atomic_load_n(&traffic[cls][use], __ATOMIC_RELAXED) + (int64_t)bytes,
                     __ATOMIC_RELAXED);
}

// This thread's counts into the census: a recording thread, when its chunk or its submission ends.
void vk_mem_count_flush(void) {
    if (!traffic_any) return;
    traffic_any = 0;
    for (int c = 0; c < VK_MCLS_N; c++)
        for (int u = 0; u < VK_MUSE_N; u++)
            if (traffic_t[c][u]) plat_add64(&traffic[c][u], traffic_t[c][u]), traffic_t[c][u] = 0;
}

void flag_names(uint32_t f, char *buf, size_t n) {
    static const char *const names[] = {"CPU_NO_ACCESS", "CPU_UNCACHED", "CPU_CACHED", "GPU_NO_ACCESS", "GPU_UNCACHED",
                                        "GPU_CACHED", "SHADER_CODE", "COMPRESSIBLE", "PHYSICAL", "VIRTUAL"};
    size_t k = 0;
    buf[0] = 0;
    for (int i = 0; i < 10; i++)
        if (f >> i & 1) k += (size_t)snprintf(buf + k, k < n ? n - k : 0, "%s%s", k ? "|" : "", names[i]);
    if (!k) snprintf(buf, n, "none");
}

// One line per (kind, flags) group of the live pools, then the bytes the replay bound or copied per frame by pool
// class since the previous census (the first one: since frame 1200). Logged at frame 1800 (in the world from the
// run-game saves), at frame 600, and with MKW_TRACE=perf every 1800 frames.



// MKW_VRAM_LOG=<frames> (diagnosis, off by default): the "mem: vram" line every that many presented frames, without
// the rest of MKW_TRACE=perf (its GPU timestamps change the frame being measured). For a session whose frame rate falls
// after some courses on an 8 GB GPU (7.5 of 8 GB in use, the menu drawn in 80 ms, 12/11/2026): what grows from course
// to course, and whether it is ever given back. The ctl command "vram" logs one now.
static uint64_t vram_every(void) {
    static int64_t n = -1;
    if (n < 0) {
        const char *e = cfg_get("MKW_VRAM_LOG");
        n = e && *e ? atoll(e) : 0;
        if (n < 0) n = 0;
        if (n) rt_log("mem: the vram line every %lld frames (MKW_VRAM_LOG)", (long long)n);
    }
    return (uint64_t)n;
}

// A capture holds a few frames (build/cap/race: 3), so the per-60-frames summaries above never come in a replay: the
// same lines once at its end, averaged over the frames it presented (mir-base, 14/11/2026).
void vk_mem_replay_log(uint64_t frames) {
    mirror_log(frames);
    shadow_log(frames);
    zc_log(frames);
}

// Asked for where pool_lock is held (lazy_back's failed shadow or chunk): vram_log takes tex_lock, and an image's
// creation holds tex_lock while it resolves pools under pool_lock, so the report waits for the next present (mir2,
// 24/11/2026: the game froze at frame 1188 right after a failed shadow allocation).
static int vram_log_wanted;
void vram_log_later(void) { __atomic_store_n(&vram_log_wanted, 1, __ATOMIC_RELAXED); }

void vk_mem_census(uint64_t frame) {
    static uint64_t window_start;
    mem_early_log(frame);   // MKW_EARLY_READ
    if (frame % 300 == 0) vk_pool_diag_log(frame);   // MKW_MEM_POOL_LABELS
    uint64_t every = vram_every();
    if (((rt_trace & RT_TRACE_PERF) && frame % 150 == 0) || (every && frame % every == 0) ||
        __atomic_exchange_n(&vram_log_wanted, 0, __ATOMIC_RELAXED))
        vram_log(frame);
    if (vk_dirty_census && !vk_mirror_on) dirty_frame(frame);
    if ((rt_trace & RT_TRACE_PERF) ? frame % 60 == 0 : frame == 600 || frame == 1800)
        mirror_log(frame), shadow_log(frame), zc_log(frame);   // mirror_log also logs the write-watch line
    if (frame == 1200) {   // loading is over: the first window starts here
        for (int c = 0; c < VK_MCLS_N; c++)
            for (int u = 0; u < VK_MUSE_N; u++) plat_xchg64(&traffic[c][u], 0);
        window_start = frame;
        return;
    }
    // Frame 600 as well: runs on slow machines end before 1800.
    if (frame != 600 && (frame % 1800 || !(frame == 1800 || (rt_trace & RT_TRACE_PERF)))) return;
    typedef struct { int kind; uint32_t flags; uint64_t n, bytes; } Group;
    Group g[64];
    int ng = 0;
    uint64_t total[4] = {0}, count[4] = {0};
    plat_mutex_lock_shared(&pool_lock);
    for (int i = 0; i < pool_index.n; i++) {
        const PoolRec *r = pool_index.e[i].buf;
        int j = 0;
        while (j < ng && (g[j].kind != r->kind || g[j].flags != r->flags)) j++;
        if (j == ng && ng < 64) g[ng++] = (Group){r->kind, r->flags, 0, 0};
        if (j < ng) g[j].n++, g[j].bytes += r->size;
        total[r->kind] += r->size, count[r->kind]++;
    }
    plat_mutex_unlock_shared(&pool_lock);
    rt_log("mem: census at frame %llu: import %llu pools %.1f MiB (%d backing failures so far), physical %llu pools %.1f MiB, "
           "virtual %llu pools %.1f MiB of address space",
           (unsigned long long)frame, (unsigned long long)count[POOL_IMPORT], total[POOL_IMPORT] / 1048576.0,
           __atomic_load_n(&n_import_failures, __ATOMIC_RELAXED), (unsigned long long)count[POOL_PHYS],
           total[POOL_PHYS] / 1048576.0,
           (unsigned long long)count[POOL_VIRT], total[POOL_VIRT] / 1048576.0);
    static const char *const kinds[] = {"", "import", "physical", "virtual"};
    for (int j = 0; j < ng; j++) {
        char f[160];
        flag_names(g[j].flags, f, sizeof f);
        rt_log("mem:   %s %#x %s: %llu pools, %.1f MiB", kinds[g[j].kind], g[j].flags, f, (unsigned long long)g[j].n,
               g[j].bytes / 1048576.0);
    }
    uint64_t frames = window_start && frame > window_start ? frame - window_start : frame;
    static const char *const cls[] = {"", "host CPU_NO_ACCESS", "host CPU_UNCACHED", "host CPU_CACHED", "device", "scratch"};
    rt_log("mem: traffic per frame over %llu frames, MiB (bound ranges, not bytes read): class: vertex index uniform "
           "storage indirect copy-src gpu-write cpu-read", (unsigned long long)frames);
    for (int c = 1; c < VK_MCLS_N; c++) {
        double v[VK_MUSE_N];
        for (int u = 0; u < VK_MUSE_N; u++) v[u] = plat_xchg64(&traffic[c][u], 0) / 1048576.0 / (double)(frames ? frames : 1);
        rt_log("mem:   %s: %.2f %.2f %.2f %.2f %.3f %.2f %.2f %.3f", cls[c], v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    }
    window_start = frame;
}

static int g_discrete;   // vk_mem_class_log: the device class is discrete

// MKW_VRAM_USED (default: vma on a discrete GPU, driver otherwise; "ab"): what counts as VRAM in use against the
// driver's budget. The driver's heap usage on NVIDIA's Windows driver includes the host memory the runtime imports
// (VK_EXT_external_memory_host): in a race on a GTX 1050 Ti it said 7 657 MiB of device-local memory in use for a
// 3 437 MiB budget, while Windows counted 3 517 MiB of dedicated memory and VMA held 3 335 (wrace4, wcnt3,
// 06/11/2026); no mirror could fit and 700 pools stayed in host memory, read over PCIe. "vma": VMA's blocks on the
// device-local heaps, what the runtime itself put there. On a UMA device (one memory) the driver's figure is kept.
static int vram_used_vma(void) {
    static int mode = -1;
    if (mode < 0) {
        const char *e = cfg_get("MKW_VRAM_USED");
        mode = e && !strcmp(e, "driver") ? 0 : e && !strcmp(e, "vma") ? 1 : e && !strcmp(e, "ab") ? 2 : g_discrete;
        rt_log("mem: VRAM in use counted from %s (MKW_VRAM_USED)",
               mode == 2 ? "VMA in the B blocks, the driver in the A blocks" : mode ? "VMA's device-local blocks" : "the driver's heap usage");
    }
    return RT_KNOB_ON(mode);
}

int vk_mem_vram(uint64_t *used, uint64_t *budget, int *exact) {
    VkCtx *c = vk_ctx();
    *used = *budget = 0, *exact = 0;
    if (!c) return 0;
    const VkPhysicalDeviceMemoryProperties *mp = &c->mem_props;
    if (c->has_memory_budget && vram_used_vma()) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT b = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
        VkPhysicalDeviceMemoryProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &b};
        vkGetPhysicalDeviceMemoryProperties2(c->phys, &p2);
        VmaBudget vb[VK_MAX_MEMORY_HEAPS];
        vmaGetHeapBudgets(c->vma, vb);
        for (uint32_t h = 0; h < p2.memoryProperties.memoryHeapCount && h < VK_MAX_MEMORY_HEAPS; h++)
            if (p2.memoryProperties.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                *used += vb[h].statistics.blockBytes, *budget += b.heapBudget[h];
        *exact = 1;
        return *budget != 0;
    }
    if (c->has_memory_budget) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT b = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
        VkPhysicalDeviceMemoryProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &b};
        vkGetPhysicalDeviceMemoryProperties2(c->phys, &p2);
        for (uint32_t h = 0; h < p2.memoryProperties.memoryHeapCount && h < VK_MAX_MEMORY_HEAPS; h++)
            if (p2.memoryProperties.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                *used += b.heapUsage[h], *budget += b.heapBudget[h];
        *exact = 1;
        return *budget != 0;
    }
    VmaBudget vb[VK_MAX_MEMORY_HEAPS];
    vmaGetHeapBudgets(c->vma, vb);
    for (uint32_t h = 0; h < mp->memoryHeapCount && h < VK_MAX_MEMORY_HEAPS; h++)
        if (mp->memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            *used += vb[h].statistics.blockBytes, *budget += mp->memoryHeaps[h].size;
    return *budget != 0;
}

// With MKW_TRACE=perf every 600 frames: what holds device-local memory, to see what grows over a long session.
// VMA's blocks and allocations on the device-local heaps, texture entries with their own memory, the VRAM mirrors and
// the objects waiting for their last submission to retire.
void vram_log_now(void) { vram_log(0); }

void vram_log(uint64_t frame) {
    VkCtx *c = vk_ctx();
    if (!c) return;
    VmaBudget vb[VK_MAX_MEMORY_HEAPS];
    vmaGetHeapBudgets(c->vma, vb);
    uint64_t blocks = 0, block_bytes = 0, allocs = 0, alloc_bytes = 0;
    char heaps[160] = "";
    for (uint32_t h = 0, o = 0; h < c->mem_props.memoryHeapCount && h < VK_MAX_MEMORY_HEAPS; h++) {
        if (c->mem_props.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            blocks += vb[h].statistics.blockCount, block_bytes += vb[h].statistics.blockBytes,
                allocs += vb[h].statistics.allocationCount, alloc_bytes += vb[h].statistics.allocationBytes;
        if (o < sizeof heaps - 40)   // every heap, also the host one (UMA: both are system RAM)
            o += (uint32_t)snprintf(heaps + o, sizeof heaps - o, " heap%u %.0f/%.0f MiB", h,
                                    vb[h].statistics.blockBytes / 1048576.0, vb[h].usage / 1048576.0);
    }
    VkTexCensus t;
    vk_texture_census(&t);
    const double M = 1048576.0;
    rt_log("mem: vram frame %llu: vma %llu blocks %.0f MiB, %llu allocations %.0f MiB; textures live %llu (own memory %llu, "
           "%.0f MiB), released %llu (own memory %llu, %.0f MiB); mirrors %lld %.0f MiB; releases pending %d; vma/driver usage%s; "
           "placed pools %lld %.0f MiB, shadow %lld %.0f MiB, physical chunks %lld %.0f MiB (%lld failed); own texture "
           "memory: ASTC decoded %llu %.0f MiB (RGBA8 %.0f), targets %llu %.0f MiB, images over 64 MiB %.0f MiB",
           (unsigned long long)frame, (unsigned long long)blocks, block_bytes / M, (unsigned long long)allocs,
           alloc_bytes / M, (unsigned long long)t.live, (unsigned long long)t.own_live, t.bytes_live / M,
           (unsigned long long)t.released, (unsigned long long)t.own_released, t.bytes_released / M, (long long)m_live_n,
           m_live_bytes / M, dead_pending(), heaps, (long long)placed_n, placed_bytes / M, (long long)s_live_n,
           s_live_bytes / M, (long long)phys_backed_n, phys_backed_bytes / M, (long long)phys_failed_n,
           (unsigned long long)t.astc_n, t.astc_bytes / M, t.astc_rgba_bytes / M, (unsigned long long)t.target_n, t.target_bytes / M,
           t.big_bytes / M);
    // A second line, so the first keeps its shape for what parses it: sampled images by format class and the share not
    // looked up for 64 / 512 / 4096 submits (epoch = submits so far; the frame above gives submits per frame).
    uint64_t pool_blocks, pool_allocs;
    vk_tex_pool_stats(&pool_blocks, &pool_allocs);
    rt_log("mem: vram texture pool: blocks %.0f MiB, allocated %.0f MiB, empty %.0f MiB", pool_blocks / M, pool_allocs / M,
           (pool_blocks - pool_allocs) / M);
    vk_pool_census_log();
    // The OS's count for this process (Windows) against VMA's blocks: the difference is memory the runtime does not
    // see (driver pipelines, swapchain, its own overhead). 0 where the OS gives no per-process figure.
    uint64_t os_mib = plat_gpu_process_vram_mib();
    rt_log("mem: vram os: process dedicated %llu MiB, vma device-local blocks %.0f MiB, not in VMA %.0f MiB; sampled "
           "images by longest side: <512 %llu %.0f MiB, 512-1023 %llu %.0f MiB, >=1024 %llu %.0f MiB",
           (unsigned long long)os_mib, block_bytes / M, os_mib ? os_mib - block_bytes / M : 0.0,
           (unsigned long long)t.size_n[0], t.size_bytes[0] / M, (unsigned long long)t.size_n[1], t.size_bytes[1] / M,
           (unsigned long long)t.size_n[2], t.size_bytes[2] / M);
    // VMA by memory type (only those holding blocks), and the textures outside device-local memory: what the host heap's
    // blocks are, against the driver's heap usage above (a 4 GB card: VMA's host heap at 2.3 GB while the driver counted
    // 2.2 GB more in heap 0 than VMA's blocks there, prsA 23/11/2026).
    // Each type's free space inside its blocks as its largest free range and how many there are: with the heap at its
    // cap, a request larger than that range fails although the blocks hold free bytes (mem6d, 24/11/2026: 364 MiB free in
    // heap0's blocks at its cap; a PS5 port of this code, discussion #944, saw its free memory split into 905 pieces).
    VmaTotalStatistics ts;
    vmaCalculateStatistics(c->vma, &ts);
    char types[640] = "";
    for (uint32_t i = 0, o = 0; i < c->mem_props.memoryTypeCount && i < VK_MAX_MEMORY_TYPES && o < sizeof types - 90; i++) {
        const VmaDetailedStatistics *d = &ts.memoryType[i];
        if (!d->statistics.blockCount) continue;
        VkMemoryPropertyFlags f = c->mem_props.memoryTypes[i].propertyFlags;
        o += (uint32_t)snprintf(types + o, sizeof types - o, " type%u heap%u %s%s%s %.0f/%.0f MiB (free largest %.1f MiB of %u)",
                                i, c->mem_props.memoryTypes[i].heapIndex, f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ? "D" : "-",
                                f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT ? "V" : "-", f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT ? "C" : "-",
                                d->statistics.blockBytes / M, d->statistics.allocationBytes / M,
                                d->unusedRangeCount ? d->unusedRangeSizeMax / M : 0.0, d->unusedRangeCount);
    }
    rt_log("mem: vram by type (blocks/allocated, free ranges):%s; textures outside device-local memory %llu %.0f MiB", types,
           (unsigned long long)t.host_n, t.host_bytes / M);
    int64_t failed, failed_rt;
    vk_tex_failed_counts(&failed, &failed_rt);
    rt_log("mem: vram textures frame %llu epoch %u: BC1 %llu %.0f MiB, BC7 %llu %.0f MiB, other block %llu %.0f MiB, "
           "uncompressed %llu %.0f MiB; not looked up for >64 submits %llu %.0f MiB, >512 %llu %.0f MiB, >4096 %llu %.0f MiB; "
           "GPU-pool targets in own memory %llu %.0f MiB; images not made %lld (GPU-pool targets %lld)",
           (unsigned long long)frame, t.epoch, (unsigned long long)t.cls_n[0], t.cls_bytes[0] / M,
           (unsigned long long)t.cls_n[1], t.cls_bytes[1] / M, (unsigned long long)t.cls_n[2], t.cls_bytes[2] / M,
           (unsigned long long)t.cls_n[3], t.cls_bytes[3] / M, (unsigned long long)t.idle_n[0], t.idle_bytes[0] / M,
           (unsigned long long)t.idle_n[1], t.idle_bytes[1] / M, (unsigned long long)t.idle_n[2], t.idle_bytes[2] / M,
           (unsigned long long)t.gpu_target_n, t.gpu_target_bytes / M, (long long)failed, (long long)failed_rt);
    vk_tex_dup_log();
}

// MKW_MEMORY and the knobs of every part of the memory layer, once the device class is known.
static void mirror_mode(int discrete) {
    const char *e = cfg_value("MKW_MEMORY");
    int mode = discrete ? 1 : 0;   // 0 import, 1 mirror, 2 verify
    const char *why = discrete ? "auto, discrete gpu" : "auto, uma";
    if (strcmp(e, "auto")) {
        if (!strcmp(e, "import")) mode = 0, why = "MKW_MEMORY=import";
        else if (!strcmp(e, "mirror")) mode = 1, why = "MKW_MEMORY=mirror";
        else if (!strcmp(e, "verify")) mode = 2, why = "MKW_MEMORY=verify";
        else rt_log("mem: MKW_MEMORY=%s is not import, mirror, verify or auto: auto", e);
    }
    vk_mirror_on = mode > 0;
    mirror_verify = mode == 2;
    const char *g = cfg_get("MKW_MIRROR_GAP");
    mirror_gap = g && *g ? atoi(g) : 2;
    if (mirror_gap < 0) mirror_gap = 0;
    presnap_period_mode = rt_knob("PRESNAP_PERIOD", "1");
    if (presnap_period_mode != 1)
        rt_log("mem: mirror pre-snap: the pools synced in the submission before%s (MKW_PRESNAP_PERIOD)",
               presnap_period_mode == 2 ? " in the A blocks, each pool's own sync period in the B blocks" :
               presnap_period_mode == 3 ? " in the B blocks, each pool's own sync period in the A blocks" : "");
    mirror_cpu_gen = rt_knob("MIRROR_CPU_GEN", "1");
    shadow_cpu_gen = rt_knob("SHADOW_CPU_GEN", "1");
    // Submissions a region stays unwritten before it is frozen. 60 rather than 300: in a fight 100 of the 257 MiB
    // queried a frame lay in regions idle for 30-299 submissions, and a thaw by a write costs about 60 us.
    const char *fi = cfg_get("MKW_FREEZE_IDLE");
    freeze_idle = fi && *fi ? atoi(fi) : 60;
    if (freeze_idle < 0) freeze_idle = 0;
    // Volatile write-watch regions (vk_mem_gen.c): on by default on Windows, where they were measured; elsewhere the
    // write watch is userfaultfd's, with costs of its own, and MKW_WW_VOLATILE=1 turns them on.
#ifdef _WIN32
    const char *vol_def = "1";
#else
    const char *vol_def = "0";
#endif
    ww_vol_mode = rt_knob("WW_VOLATILE", vol_def);
    const char *vr = cfg_get("MKW_WW_VOLATILE_RUN"), *vt = cfg_get("MKW_WW_VOLATILE_RESET");
    ww_vol_run = vr && *vr ? atoi(vr) : 4;
    if (ww_vol_run < 1 || ww_vol_run > 255) {
        rt_log("mem: MKW_WW_VOLATILE_RUN=%s is not 1-255: 4", vr);
        ww_vol_run = 4;
    }
    ww_vol_reset = vt && *vt ? atoi(vt) : 30;
    if (ww_vol_reset < 1) {
        rt_log("mem: MKW_WW_VOLATILE_RESET=%s is not 1 or more: 30", vt);
        ww_vol_reset = 30;
    }
    if (ww_vol_mode != (*vol_def == '1') || ww_vol_run != 4 || ww_vol_reset != 30) {   // the defaults write nothing
        if (ww_vol_mode)
            rt_log("mem: volatile write-watch regions%s: peeked after %d snapshots in a row that found pages, a reset "
                   "every %d submissions (MKW_WW_VOLATILE)",
                   ww_vol_mode == 2 ? " in the B blocks" : ww_vol_mode == 3 ? " in the A blocks" : "", ww_vol_run,
                   ww_vol_reset);
        else
            rt_log("mem: volatile write-watch regions off (MKW_WW_VOLATILE)");
    }
    const char *sh = cfg_get("MKW_SHADOW");
#ifdef _WIN32
    shadow_on = sh && *sh && strcmp(sh, "0");
#else
    // On by default on Linux, where importing host memory fails or costs (RADV rejected the pools on an RX 9070 XT,
    // -14; a Meteor Lake iGPU lost the device without it, #283), except NVIDIA's own driver on a discrete GPU: its
    // imports hold (#641: 20 min of 3-player split screen, 4 271 pools, 0 failures, driver 595.91) and the shadow's
    // syncs cost there (#641, RTX 3090, 4 players: 30.7 ms a frame, 23.4-24.9 without, Windows 27-28; #893).
    int nv_blob = discrete && vk_caps.driver_id == VK_DRIVER_ID_NVIDIA_PROPRIETARY;
    shadow_on = sh && *sh ? strcmp(sh, "0") != 0 : !nv_blob;
    if (!shadow_on && !(sh && *sh))
        rt_log("mem: shadow storage off: NVIDIA's driver on a discrete GPU imports the CPU-visible pools (MKW_SHADOW=1 "
               "turns it on)");
#endif
    shadow_live = shadow_on;
    if (shadow_on) rt_log("mem: shadow storage: CPU-visible pools are host-visible copies of guest memory, not imports%s",
                          sh && *sh ? " (MKW_SHADOW)" : "");
    const char *dc = cfg_get("MKW_DIRTY_CENSUS");
    vk_dirty_census = (rt_trace & RT_TRACE_PERF) && dc && *dc && strcmp(dc, "0");
    const char *rt = cfg_get("MKW_READ_TRAPS");
    read_traps = !rt || !*rt || strcmp(rt, "0");
    wb_defer = rt_knob("SHADOW_WB_DEFER", "1");
    if (shadow_on) rt_log("mem: fence write-backs %s shadow_lock (MKW_SHADOW_WB_DEFER)",
                          wb_defer == 2 ? "queued while another thread holds it in the B blocks; else wait for" :
                          wb_defer ? "queued while another thread holds" : "wait for");
    rt_log("mem: mode %s (%s): %s", mode == 2 ? "verify" : mode ? "mirror" : "import", why,
           mode ? "pools used as buffers get a device-local mirror" : "every CPU-visible pool is imported host memory");
}

// Device class: INTEGRATED -> uma; a discrete GPU with a DEVICE_LOCAL heap of 1 GiB or more beside a
// heap that is not device-local (host memory) -> discrete; otherwise uma (import everywhere). Sets the mirror mode.
void vk_mem_class_log(const VkPhysicalDeviceProperties *p, const VkPhysicalDeviceMemoryProperties *m) {
    int big_local = -1, host_heap = -1;
    for (uint32_t h = 0; h < m->memoryHeapCount; h++) {
        if (m->memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            if (m->memoryHeaps[h].size >= (1ull << 30) && big_local < 0) big_local = (int)h;
        } else if (host_heap < 0) host_heap = (int)h;
    }
    static const char *const types[] = {"other", "integrated", "discrete", "virtual", "cpu"};
    int t = (int)p->deviceType;
    const char *tn = t >= 0 && t <= 4 ? types[t] : "unknown";
    const char *cls, *why;
    if (p->deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) cls = "uma", why = "integrated gpu";
    else if (p->deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) cls = "uma", why = "not a discrete gpu";
    else if (big_local < 0) cls = "uma", why = "no device-local heap of 1 GiB or more";
    else if (host_heap < 0) cls = "uma", why = "every heap is device-local";
    else cls = "discrete", why = "device-local heap separate from host memory";
    int discrete = cls[0] == 'd';
    g_discrete = discrete;
    char line[2048];
    size_t k = (size_t)snprintf(line, sizeof line, "mem: class %s (%s; device type %d %s, %s)", cls, why, t, tn, p->deviceName);
    for (uint32_t h = 0; h < m->memoryHeapCount; h++)
        k += (size_t)snprintf(line + k, k < sizeof line ? sizeof line - k : 0, "; heap %u %.0f MiB flags %#x%s%s", h,
                              m->memoryHeaps[h].size / 1048576.0, m->memoryHeaps[h].flags,
                              m->memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT ? " DEVICE_LOCAL" : "",
                              m->memoryHeaps[h].flags & VK_MEMORY_HEAP_MULTI_INSTANCE_BIT ? " MULTI_INSTANCE" : "");
    rt_log("%s", line);
    k = (size_t)snprintf(line, sizeof line, "mem: types");
    for (uint32_t i = 0; i < m->memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = m->memoryTypes[i].propertyFlags;
        k += (size_t)snprintf(line + k, k < sizeof line ? sizeof line - k : 0, "; %u heap %u flags %#x%s%s%s%s%s", i,
                              m->memoryTypes[i].heapIndex, f, f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ? " DEVICE_LOCAL" : "",
                              f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT ? " HOST_VISIBLE" : "",
                              f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT ? " HOST_COHERENT" : "",
                              f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT ? " HOST_CACHED" : "",
                              f & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT ? " LAZY" : "");
    }
    rt_log("%s", line);
    mirror_mode(discrete);
}
