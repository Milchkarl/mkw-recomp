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

// ---------------------------------------------------------------- page write generations
// Two-level table over the guest address space (below 2^39): 256 MiB chunks of 65,536 page generations, allocated
// when a page of the chunk is first stamped (GEN_*, vk_mem_internal.h). 0 = never stamped.
uint32_t *gen_chunk[GEN_CHUNKS];
// The same table for stamps of CPU origin only: write-watch queries, host writes (vk_guest_written). A GPU write
// reported at its fence (vk_gpu_written_stamp) stamps gen_chunk, so the texture checks and the shadow see it, but not
// this one: the mirror already holds those bytes (the GPU wrote them there) and syncs by this table, so it does not
// upload them again (NX2navi 6c971b7: 57 of 60 MiB a frame; here 11 of ~15, mir-reup, 14/11/2026). A CPU write after
// the GPU's stamps both, so a page both wrote still goes up.
uint32_t *cpu_gen_chunk[GEN_CHUNKS];
uint32_t gen_now;                 // last generation handed out
PlatMutex gen_lock = PLAT_MUTEX_INIT;
static uint64_t gen_pages[1024];
// The newest generation stamped on any page of each 2 MiB region (the write-watch snapshot regions below): the mirror
// sync skips regions with nothing newer than its pool's mirror (REG_SHIFT).
uint32_t reg_max[RT_ADDRESS_LIMIT >> REG_SHIFT];

// Every write-watch query of the generation table (gen_lock held exclusively): calls, bytes and time since the last
// mirror summary, all consumers together; the queries that found written pages (they also flush TLBs) apart.
uint64_t ww_bytes, ww_pages;
static uint64_t ww_calls, ww_ticks, ww_dirty_calls, ww_dirty_ticks;

int ww_peek;   // gen_lock: ww_query leaves the written pages unprotected (a hot shadow pool, MKW_SHADOW_HOT)

// Which consumer made each query (gen_lock: the caller sets ww_who before), for ww_log's split: on Windows a query that
// finds written pages resets their bits, ~15 us against ~5 for a clean one, and ~150 of them a frame cost the replay
// thread ~2.3 ms of a Grand Prix frame (prof-gp-cpu2, 27/11/2026: ZwGetWriteWatch 14 % of its samples), so which
// consumer makes them decides what to batch.
int ww_who;
static const char *const ww_names[WW_N] = {"changed", "texture snap", "mirror sync", "mirror pre-snap", "mirror create",
                                           "stamp", "freeze"};
static uint64_t ww_c[WW_N], ww_dc[WW_N], ww_t[WW_N], ww_b[WW_N];

// Volatile regions, after Ryujinx's RegionHandle (MIT, the idea only: docs/project/research.md), where a region
// found written at every check stops being re-armed. A 2 MiB region whose reset snapshots found written pages
// ww_vol_run times in a row is volatile: its snapshots peek (no reset), so neither the TLB flush of the reset (6-12 us a
// query with 8-22 busy threads, a microbenchmark of 30/11/2026) nor the dirty-bit fault of the game's next write to
// each page (0.36-1.02 us) is paid. A peek returns every page written since the last reset and stamps them all again:
// the cost is pages stamped although not written again (the mirror copies them again, a texture over them looks
// changed). So the first snapshot ww_vol_reset submissions after the region's last reset is a reset, which classifies it
// again; a peek or a reset that finds nothing, or a texture check over the region, ends it. Every page written stays
// stamped by the next snapshot at the latest: a peek leaves the bits, and every reset stamps what it returns. A/B in
// two 24-kart races on Windows (152 paired windows, 02/12/2026): write watch 1.40 -> 0.67 ms a frame, replay -0.69 ms,
// mirror upload +0.17 MiB a frame, as many textures uploaded again.
int ww_vol_mode;                           // MKW_WW_VOLATILE (rt_knob; 1 on Windows, else 0): 0 off, 1 on, 2 ab, 3 ba
int ww_vol_run = 4, ww_vol_reset = 30;     // MKW_WW_VOLATILE_RUN, MKW_WW_VOLATILE_RESET
static uint8_t reg_drun[RT_ADDRESS_LIMIT >> REG_SHIFT];    // gen_lock: reset snapshots in a row that found pages
static uint8_t reg_vol[RT_ADDRESS_LIMIT >> REG_SHIFT];     // gen_lock: 1 volatile
static uint32_t reg_rst[RT_ADDRESS_LIMIT >> REG_SHIFT];    // gen_lock: ww_ep of its last reset snapshot
static uint32_t reg_vfrom[RT_ADDRESS_LIMIT >> REG_SHIFT];  // gen_lock: ww_ep of its promotion
static uint32_t reg_hit[RT_ADDRESS_LIMIT >> REG_SHIFT];    // gen_lock: serial of the last snapshot query that found a page
static uint32_t reg_tex[RT_ADDRESS_LIMIT >> REG_SHIFT];    // ww_ep of the last texture check over it (relaxed atomics)
static uint32_t ww_serial;
static int ww_vol_q;                                       // gen_lock: the query being made is a volatile peek
static uint64_t vol_n, vol_pk_c, vol_pk_t, vol_pk_found, vol_pk_pages, vol_cont, vol_promote, vol_dem_idle, vol_dem_clean,
    vol_dem_tex, vol_ref_tex;                              // gen_lock; ww_log zeroes all but vol_n
static uint64_t vol_tot_pk, vol_tot_cont, vol_tot_promote; // gen_lock: since the start (vk_mem_ww_volatile_stats)

static uint64_t ww_query(uint64_t addr, uint64_t size) {
    uint64_t t0 = qpc();
    uint64_t n = (ww_peek ? mem_written_peek : mem_written_pages)(addr, size, gen_pages, sizeof gen_pages / sizeof *gen_pages);
    uint64_t dt = qpc() - t0;
    ww_ticks += dt, ww_calls++, ww_bytes += size;
    int w = ww_who >= 0 && ww_who < WW_N ? ww_who : WW_STAMP;
    ww_c[w]++, ww_t[w] += dt, ww_b[w] += size;
    int found = n && n != UINT64_MAX;
    if (ww_vol_q) {   // apart: "found" stays the resets that found pages, which flush
        vol_pk_c++, vol_pk_t += dt, vol_tot_pk++;
        if (found) vol_pk_found++, vol_pk_pages += n;
        return n;
    }
    if (found) ww_dirty_calls++, ww_dirty_ticks += dt, ww_pages += n, ww_dc[w]++;
    return n;
}

// Frozen regions: a 2 MiB region whose pages nothing wrote for freeze_idle submissions is made read-only
// (memory.c mem_freeze), and write-watch queries skip it until a write or a file read thaws it. Most of the pool memory
// the mirror and the texture checks cover is static (meshes, textures), and a query costs about 1 us per MiB (4-5 on an
// 8th-gen i7), so this keeps the queries to the regions the CPU writes. The region need not lie wholly in pools: NVN
// pools are small and not 2 MiB aligned, so most regions also hold other guest memory, and a rule that refused those
// left 340 of 436 queried MiB a frame unfrozen in town although nothing had written them for 300 submissions. The
// other memory is safe to freeze for the same reason pools are: the kernel's writes into guest memory (file reads,
// socket receives, eventfd reads, Linux's random bytes) thaw their buffer first (mem_io_begin: fs_host.c, romfs.c,
// ov_socket.c, ov_system.c), and every user-mode write faults and thaws.
#define FREEZE_PER_SUB 32
int freeze_idle;                       // 0: off
uint32_t ww_ep = 1;                    // gen_lock: the submission being recorded (vk_mem_mirror_begin)
static uint32_t reg_last[RT_ADDRESS_LIMIT >> REG_SHIFT];    // gen_lock: ww_ep of the region's last stamp
static uint32_t reg_tried[RT_ADDRESS_LIMIT >> REG_SHIFT];   // gen_lock: ww_ep of its last freeze candidacy
static uint32_t *fcand;                       // gen_lock: regions to try at the next freeze pass
static int nfcand, cfcand;
static uint64_t n_frz_refused;                // gen_lock: candidates mem_freeze refused

uint32_t *gen_slot(uint64_t page_addr, int create) {
    uint64_t ci = page_addr >> GEN_CHUNK_SHIFT;
    if (ci >= GEN_CHUNKS) return NULL;
    if (!gen_chunk[ci]) {
        if (!create) return NULL;
        gen_chunk[ci] = calloc(GEN_PER_CHUNK, sizeof(uint32_t));
        if (!gen_chunk[ci]) rt_fatal("vk: out of memory for page generations");
    }
    return &gen_chunk[ci][(page_addr >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)];
}

// gen_lock held exclusively; g is the newest generation handed out; cpu 0 for a GPU write reported at its fence.
static void stamp_page(uint64_t a, uint32_t g, int cpu) {
    uint32_t *s = gen_slot(a, 1);
    if (!s) return;
    *s = g;
    reg_max[a >> REG_SHIFT] = g;
    reg_last[a >> REG_SHIFT] = ww_ep;
    if (!cpu) return;
    uint64_t ci = a >> GEN_CHUNK_SHIFT;
    if (!cpu_gen_chunk[ci]) {
        cpu_gen_chunk[ci] = calloc(GEN_PER_CHUNK, sizeof(uint32_t));
        if (!cpu_gen_chunk[ci]) rt_fatal("vk: out of memory for page generations");
    }
    cpu_gen_chunk[ci][(a >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)] = g;
}

static void stamp_range(uint64_t lo, uint64_t hi, uint32_t g, int cpu) {
    for (uint64_t a = lo; a < hi; a += 1ull << GEN_PAGE_SHIFT) stamp_page(a, g, cpu);
}

// Stamps that found gen_lock taken wait here (gstamp_lock) and go in before anyone reads stamps: every taker of gen_lock
// goes through gen_lock_x or gen_lock_s. The completion thread stamped each GPU write under gen_lock at the fence and
// waited ~1.3 ms there while a shadow sync queried the write watch, 1.47 s in a 12 s race (rt-n3, MKW_LOCK_PROF), so
// the fence was done that much later. A stamp applied later is one made after the wait the lock would have cost.
typedef struct { uint64_t lo, hi; int cpu; } GStamp;
static GStamp *gstamp;
static int ngstamp, cgstamp;
static volatile int32_t gstamp_n;           // ngstamp, read without the lock
static PlatMutex gstamp_lock = PLAT_MUTEX_INIT;   // after gen_lock

static void gen_drain(void) {   // gen_lock exclusive
    if (!__atomic_load_n(&gstamp_n, __ATOMIC_ACQUIRE)) return;
    plat_mutex_lock(&gstamp_lock);
    for (int i = 0; i < ngstamp; i++) stamp_range(gstamp[i].lo, gstamp[i].hi, ++gen_now, gstamp[i].cpu);
    ngstamp = 0;
    __atomic_store_n(&gstamp_n, 0, __ATOMIC_RELEASE);
    plat_mutex_unlock(&gstamp_lock);
}

void gen_lock_x(void) {
    plat_mutex_lock(&gen_lock);
    gen_drain();
}

void gen_lock_s(void) {
    for (;;) {
        plat_mutex_lock_shared(&gen_lock);
        if (!__atomic_load_n(&gstamp_n, __ATOMIC_ACQUIRE)) return;
        plat_mutex_unlock_shared(&gen_lock);
        gen_lock_x();
        plat_mutex_unlock(&gen_lock);
    }
}

static void written_stamp(uint64_t addr, uint64_t size, int cpu) {
    if (!size || nvn_gpu_only(addr)) return;
    uint64_t lo = addr & ~0xfffull, hi = (addr + size + 0xfff) & ~0xfffull;
    if (plat_mutex_trylock(&gen_lock)) {
        gen_drain();
        stamp_range(lo, hi, ++gen_now, cpu);
        plat_mutex_unlock(&gen_lock);
        return;
    }
    plat_mutex_lock(&gstamp_lock);
    if (ngstamp == cgstamp) vk_mem_grow((void **)&gstamp, &cgstamp, sizeof *gstamp);
    gstamp[ngstamp++] = (GStamp){lo, hi, cpu};
    __atomic_store_n(&gstamp_n, ngstamp, __ATOMIC_RELEASE);
    plat_mutex_unlock(&gstamp_lock);
}

void vk_guest_written(uint64_t addr, uint64_t size) { written_stamp(addr, size, 1); }
void vk_gpu_written_stamp(uint64_t addr, uint64_t size) { written_stamp(addr, size, 0); }

int vk_mem_changed(uint64_t addr, uint64_t size, uint32_t since, uint32_t *now) {
    if (!size) { *now = since; return 0; }
    uint64_t lo = addr & ~0xfffull, hi = (addr + size + 0xfff) & ~0xfffull;
    gen_lock_x();
    ww_who = WW_CHANGED;
    uint32_t g = ++gen_now;
    int tracked = 1, frozen = 1;
    for (uint64_t a = lo & ~((1ull << REG_SHIFT) - 1); a < hi && frozen; a += 1ull << REG_SHIFT) frozen = mem_frozen(a);
    while (!frozen) {
        uint64_t n = ww_query(lo, hi - lo);
        if (n == UINT64_MAX) { tracked = 0; break; }
        for (uint64_t k = 0; k < n; k++) stamp_page(gen_pages[k], g, 1);
        if (n < sizeof gen_pages / sizeof *gen_pages) break;   // a full answer may have left pages for the next call
    }
    int changed = 0;
    for (uint64_t a = lo; tracked && a < hi && !changed; a += 1ull << GEN_PAGE_SHIFT) {
        uint32_t *s = gen_slot(a, 0);
        if (s && *s > since) changed = 1;
    }
    plat_mutex_unlock(&gen_lock);
    *now = g;
    return tracked ? changed : -1;
}

// Write-watch snapshots per submission: the guest address space in 2 MiB regions, each queried at most once per epoch
// (a guest submission), at the first check that covers it. A query costs about 1.3 us plus 0.55 us per MiB, so one per
// region instead of one per texture. The snapshot only adds observations to the generation table: a page written
// before it carries a generation newer than any check before it, and a page written after it keeps its OS bit until
// the next query over it (at the latest the next epoch's snapshot). SNAP_SHIFT is REG_SHIFT.
uint32_t snap_at[SNAP_REGIONS];      // epoch of the region's last snapshot; 0 never
uint8_t snap_untracked[SNAP_REGIONS];
static uint64_t n_snap_checks, n_snap_calls, n_snap_untracked;

// gen_lock exclusive: a texture check over region j came at ww_ep since or later (reg_tex 0: none ever, not one at 0).
static int vol_tex_since(uint64_t j, uint32_t since) {
    uint32_t t = __atomic_load_n(&reg_tex[j], __ATOMIC_RELAXED);
    return t && (int32_t)(t - since) >= 0;
}

// gen_lock exclusive: the region's snapshot peeks (volatile, its last reset fewer than ww_vol_reset submissions ago, no
// texture check over it since its promotion).
static int vol_peeks(uint64_t j) {
    return reg_vol[j] && ww_ep - reg_rst[j] < (uint32_t)ww_vol_reset && !vol_tex_since(j, reg_vfrom[j]);
}

// gen_lock exclusive: what the snapshot of region j saw (pk: it peeked; found: a page of j was in the answer).
static void vol_classify(uint64_t j, int pk, int found) {
    if (pk) {   // nothing written since its last reset: idle again
        if (!found) reg_vol[j] = 0, reg_drun[j] = 0, vol_n--, vol_dem_idle++;
        return;
    }
    reg_rst[j] = ww_ep;
    reg_drun[j] = !found ? 0 : reg_drun[j] < 255 ? reg_drun[j] + 1 : 255;
    if (reg_vol[j]) {
        if (!found) reg_vol[j] = 0, vol_n--, vol_dem_clean++;
        else if (vol_tex_since(j, reg_vfrom[j]))
            reg_vol[j] = 0, reg_drun[j] = 0, vol_n--, vol_dem_tex++;
        return;
    }
    if (reg_drun[j] < ww_vol_run) return;
    if (vol_tex_since(j, ww_ep - (uint32_t)ww_vol_reset)) { vol_ref_tex++; return; }   // a texture over it lately
    reg_vol[j] = 1, reg_vfrom[j] = ww_ep, vol_n++, vol_promote++, vol_tot_promote++;
}

// gen_lock held exclusively. Queries the regions r0..r1 that were not snapped in epoch, one query per run of them;
// returns the number of queries.
uint64_t snap_regions(uint64_t r0, uint64_t r1, uint32_t epoch) {
    uint32_t g = 0;
    uint64_t calls = 0;
    int vol_on = ww_vol_mode && RT_KNOB_ON(ww_vol_mode);   // the classification runs in the A blocks too
    for (uint64_t r = r0; r <= r1;) {
        if (snap_at[r] == epoch) { r++; continue; }
        if (mem_frozen(r << SNAP_SHIFT)) {   // nothing in it changed since its freeze
            snap_at[r] = epoch, snap_untracked[r] = 0;
            r++;
            continue;
        }
        int pk = vol_on && vol_peeks(r);
        uint64_t k = r;   // one query over a run of regions not seen in this epoch, peeked all or reset all
        while (k + 1 <= r1 && snap_at[k + 1] != epoch && !mem_frozen((k + 1) << SNAP_SHIFT) &&
               (vol_on && vol_peeks(k + 1)) == pk)
            k++;
        uint64_t a = r << SNAP_SHIFT, b = (k + 1) << SNAP_SHIFT;
        int tracked = 1;
        if (!g) g = ++gen_now;
        uint32_t s = ++ww_serial ? ww_serial : ++ww_serial;
        int peek0 = ww_peek;
        ww_peek = peek0 || pk, ww_vol_q = pk;
        for (uint64_t q = a;;) {
            uint64_t n = ww_query(q, b - q);
            if (n == UINT64_MAX) { tracked = 0; break; }
            for (uint64_t j = 0; j < n; j++) {
                stamp_page(gen_pages[j], g, 1);
                if (gen_pages[j] < RT_ADDRESS_LIMIT) reg_hit[gen_pages[j] >> REG_SHIFT] = s;
            }
            if (n < sizeof gen_pages / sizeof *gen_pages) break;
            if (ww_peek) {   // the pages stay written: go on past them (a reset's answer drops them, so it asks again)
                q = gen_pages[n - 1] + (1ull << GEN_PAGE_SHIFT);
                if (pk) vol_cont++, vol_tot_cont++;
                if (q >= b) break;
            }
        }
        ww_peek = peek0, ww_vol_q = 0;
        calls++;
        for (uint64_t j = r; j <= k; j++) {
            snap_at[j] = epoch, snap_untracked[j] = (uint8_t)!tracked;
            if (tracked && ww_vol_mode) vol_classify(j, pk, reg_hit[j] == s);
            if (tracked && freeze_idle && ww_ep - reg_last[j] >= (uint32_t)freeze_idle &&
                ww_ep - reg_tried[j] >= (uint32_t)freeze_idle) {
                reg_tried[j] = ww_ep;
                if (nfcand == cfcand) vk_mem_grow((void **)&fcand, &cfcand, sizeof *fcand);
                fcand[nfcand++] = (uint32_t)j;
            }
        }
        r = k + 1;
    }
    return calls;
}

int vk_mem_changed_snap(uint64_t addr, uint64_t size, uint32_t since, uint32_t epoch, uint32_t *now) {
    if (!size) { *now = since; return 0; }
    uint64_t lo = addr & ~0xfffull, hi = (addr + size + 0xfff) & ~0xfffull;
    uint64_t r0 = lo >> SNAP_SHIFT, r1 = (hi - 1) >> SNAP_SHIFT;
    if (!epoch || r1 >= SNAP_REGIONS) return vk_mem_changed(addr, size, since, now);
    int excl = 0;
    gen_lock_s();
    // A texture over a volatile region would look changed at every peek; its next snapshot is a reset that ends it,
    // and a region with a texture check in the last ww_vol_reset submissions is not promoted. Marked before the
    // snapshot below, so that one is a reset.
    if (ww_vol_mode)
        for (uint64_t r = r0; r <= r1; r++) __atomic_store_n(&reg_tex[r], ww_ep, __ATOMIC_RELAXED);
    for (uint64_t r = r0; r <= r1; r++)
        if (snap_at[r] != epoch) { excl = 1; break; }
    if (excl) {
        plat_mutex_unlock_shared(&gen_lock);
        gen_lock_x();
        ww_who = WW_TEX;
        n_snap_calls += snap_regions(r0, r1, epoch);
    }
    int untracked = 0, changed = 0;
    for (uint64_t r = r0; r <= r1; r++) untracked |= snap_untracked[r];
    // Pages only in regions stamped after since (reg_max; REG_SHIFT is SNAP_SHIFT): an unchanged texture of 4 MiB was
    // 1,024 page reads, at about 1,100 texture checks a frame.
    for (uint64_t r = r0; !untracked && r <= r1 && !changed; r++) {
        if (reg_max[r] <= since) continue;
        uint64_t a = r << REG_SHIFT > lo ? r << REG_SHIFT : lo, b = (r + 1) << REG_SHIFT < hi ? (r + 1) << REG_SHIFT : hi;
        for (; a < b && !changed; a += 1ull << GEN_PAGE_SHIFT) {
            uint32_t *s = gen_slot(a, 0);
            if (s && *s > since) changed = 1;
        }
    }
    *now = gen_now;   // every observation so far is in the table
    __atomic_add_fetch(&n_snap_checks, 1, __ATOMIC_RELAXED);
    if (untracked) __atomic_add_fetch(&n_snap_untracked, 1, __ATOMIC_RELAXED);
    if (excl) plat_mutex_unlock(&gen_lock);
    else plat_mutex_unlock_shared(&gen_lock);
    return untracked ? -1 : changed;
}

void vk_mem_snap_stats(uint64_t *checks, uint64_t *calls, uint64_t *untracked) {
    *checks = __atomic_exchange_n(&n_snap_checks, 0, __ATOMIC_RELAXED);
    *calls = __atomic_exchange_n(&n_snap_calls, 0, __ATOMIC_RELAXED);
    *untracked = __atomic_exchange_n(&n_snap_untracked, 0, __ATOMIC_RELAXED);
}

// gen_lock held exclusively. 0: the range is not write-watched.
int query_stamp(uint64_t lo, uint64_t hi, uint32_t g) {
    if (ww_who != WW_FREEZE) ww_who = WW_STAMP;   // (the capture, the dirty list, the shadow)
    for (;;) {
        uint64_t n = ww_query(lo, hi - lo);
        if (n == UINT64_MAX) return 0;
        for (uint64_t k = 0; k < n; k++) stamp_page(gen_pages[k], g, 1);
        if (n < sizeof gen_pages / sizeof *gen_pages) return 1;
        if (ww_peek) lo = gen_pages[n - 1] + (1ull << GEN_PAGE_SHIFT);   // the pages stay written: go on past them
    }
}
// gen_lock exclusive: freezes up to FREEZE_PER_SUB candidate regions still idle. The query after the
// protection collects the writes made before it took effect.
void freeze_pass(void) {
    for (int done = 0; nfcand && done < FREEZE_PER_SUB;) {
        uint64_t j = fcand[--nfcand], a = j << REG_SHIFT;
        if (ww_ep - reg_last[j] < (uint32_t)freeze_idle || mem_frozen(a)) continue;
        done++;
        if (!mem_freeze(a)) { n_frz_refused++; continue; }
        int who = ww_who;
        ww_who = WW_FREEZE;
        query_stamp(a, a + (1ull << REG_SHIFT), ++gen_now);
        ww_who = who;
    }
}

// With MKW_TRACE=perf, beside the mirror summary (vk_mem_census): what every write-watch consumer cost since the last.
void ww_log(uint64_t frame) {
    static uint64_t ww_last;
    gen_lock_x();
    uint64_t wc = ww_calls, wb = ww_bytes, wt = ww_ticks, dc = ww_dirty_calls, dt = ww_dirty_ticks, wp = ww_pages;
    ww_pages = 0;
    uint64_t nr = n_frz_refused;
    ww_calls = ww_bytes = ww_ticks = ww_dirty_calls = ww_dirty_ticks = n_frz_refused = 0;
    char by[512];
    int o = 0;
    double wf = frame > ww_last ? (double)(frame - ww_last) : 1.0;
    for (int i = 0; i < WW_N && o < (int)sizeof by - 96; i++)
        if (ww_c[i])
            o += snprintf(by + o, sizeof by - (size_t)o, "%s %s %.1f (%.1f found pages) %.1f MiB %.3f ms", o ? ";" : "",
                          ww_names[i], ww_c[i] / wf, ww_dc[i] / wf, ww_b[i] / wf / 1048576.0, qpc_ms(ww_t[i]) / wf);
    memset(ww_c, 0, sizeof ww_c), memset(ww_dc, 0, sizeof ww_dc), memset(ww_t, 0, sizeof ww_t), memset(ww_b, 0, sizeof ww_b);
    char vol[400] = "";
    if (ww_vol_mode)
        snprintf(vol, sizeof vol,
                 "mem: write-watch frame %llu: volatile regions %llu now; per frame: peeks %.1f (%.1f found %.0f pages, "
                 "%.3f ms), %.2f went on past a full answer; promoted %.2f, ended %.2f idle %.2f clean %.2f by a texture, "
                 "%.2f refused for a texture",
                 (unsigned long long)frame, (unsigned long long)vol_n, vol_pk_c / wf, vol_pk_found / wf, vol_pk_pages / wf,
                 qpc_ms(vol_pk_t) / wf, vol_cont / wf, vol_promote / wf, vol_dem_idle / wf, vol_dem_clean / wf,
                 vol_dem_tex / wf, vol_ref_tex / wf);
    vol_pk_c = vol_pk_t = vol_pk_found = vol_pk_pages = vol_cont = vol_promote = vol_dem_idle = vol_dem_clean = 0;
    vol_dem_tex = vol_ref_tex = 0;
    plat_mutex_unlock(&gen_lock);
    ww_last = frame;
    if (*vol && (rt_trace & RT_TRACE_PERF)) rt_log("%s", vol);
    if (o && (rt_trace & RT_TRACE_PERF)) rt_log("mem: write-watch frame %llu by consumer, per frame:%s", (unsigned long long)frame, by);
    uint64_t fz, ff, ft, fo;
    mem_freeze_stats(&fz, &ff, &ft, &fo);
    if (rt_trace & RT_TRACE_PERF)
        rt_log("mem: write-watch frame %llu: per frame, every consumer: %.1f queries over %.1f MiB, %.3f ms (%.1f found "
               "%.0f written pages, %.3f ms); frozen %.0f MiB; since the last line: freezes %llu, thaws by a write %llu, by a file read "
               "or mapping change %llu, refused %llu",
               (unsigned long long)frame, wc / wf, wb / wf / 1048576.0, qpc_ms(wt) / wf, dc / wf, wp / wf, qpc_ms(dt) / wf,
               fz * 2.0, (unsigned long long)ff, (unsigned long long)ft, (unsigned long long)fo, (unsigned long long)nr);
}

// --probe-vkexec: volatile peeks, peeks that went on past a full answer, promotions since the start; regions volatile
// now.
void vk_mem_ww_volatile_stats(uint64_t *peeks, uint64_t *cont, uint64_t *promoted, uint64_t *now) {
    gen_lock_x();
    *peeks = vol_tot_pk, *cont = vol_tot_cont, *promoted = vol_tot_promote, *now = vol_n;
    plat_mutex_unlock(&gen_lock);
}

// vk_mem_shutdown, after every pool went.
void gen_reset(void) {
    gen_lock_x();
    for (uint64_t i = 0; i < GEN_CHUNKS; i++) {
        free(gen_chunk[i]), gen_chunk[i] = NULL;
        free(cpu_gen_chunk[i]), cpu_gen_chunk[i] = NULL;
    }
    plat_mutex_unlock(&gen_lock);
}
