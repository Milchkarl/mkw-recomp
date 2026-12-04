// NVN front end, recording copies behind command handles (split from nvn_api_cmd.c): EndRecording's flat copy of each
// recording, the index that releases it when the game adds again the control memory its handle lives in (or, recorded
// without control memory, its command memory), the copies a queued submission still reads (zombies, clones for the
// asynchronous replay), the queue order's streams and the submit count. Ported with nvn_api_cmd.c from MacNativeGames
// games/totk/third_party/d2r_gfx/gfx/nvn/hle_nvn.c @ b75be8cf (MIT, Copyright (c) 2026 jhaizhou; origin d2r-mobile).
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "cfg.h"
#include "host.h"
#include "nvn_api.h"
#include "nvn_hmap.h"
#include "nvn_cmd_internal.h"
#include "platform/platform.h"

#define COPY_MAGIC 0x59504f43444d43ull     // "CMDCOPY": prefix of a live recording copy
#define COPY_PAGE_SHIFT 16                  // recording copy index granularity (cmd_copies_release)

// A handle points just past a copy_prefix. Copies are indexed by the 64 KiB block of their control-memory position, so
// adding control memory again releases the copies recorded there without walking every live copy. 4 KiB pages cost
// about 500 lookups per AddControlMemory under the exclusive lock (1.4.3 field: 53 calls a frame, 2 MiB ranges, 3.7
// copies per page), and the recording threads waited on it.
// deferred: 0 unknown, 1 none, 2 some; cap: the block's room behind the prefix when block_get keeps such blocks (else 0)
typedef struct { uint64_t magic, bytes, made_at, used_at, deferred, cap; } copy_prefix;
_Static_assert(sizeof(copy_prefix) % 8 == 0, "records stay 8-byte aligned");
typedef struct { uintptr_t lo, hi; uint8_t *copy; } cmd_copy;
typedef struct { cmd_copy *v; uint32_t n, cap; } copy_bucket;
static PlatMutex copy_lock = PLAT_MUTEX_INIT;    // guards the two maps, the counters and every prefix
static nvn_hmap copy_pages = {.klen = 8};   // page -> copy_bucket
// Copies recorded without control memory, by their command memory position instead (released when the game adds that
// command memory again; their own index, so another buffer sharing that memory keeps its handles): the 1.8.0 buffer
// recorded each frame with no control memory left its copy live forever, 1-2 MiB a frame at 3940x2216 (wcap3, wcap4:
// 3 745 copies, 2.5 GB by frame 3 600; #961 #967 #467).
static nvn_hmap cmd_pages = {.klen = 8};
static nvn_hmap copy_live = {.klen = 8};    // handle -> copy_prefix of a live copy
static uint64_t ncopies, copy_bytes, copies_made, nsubmits;
// MKW_COPY_CACHE (default 1; 0: as before; "ab"): the blocks of copies, clones and streams of BLOCK_MIN bytes or more
// are kept when they are freed and given to the next one that fits (a block up to half as large again), instead of
// going back to the allocator. A four-player race frame ends ~76 recordings, the largest 7.3 MiB, and its queue order
// makes a stream that size: Windows' heap gives a block that large pages of its own, paid one page fault each at the
// first write (on the game's threads, in EndRecording and the submit) and unmapped again at the free. Bounded: at most
// BLOCK_N blocks and BLOCK_BYTES in all, the oldest going first, so a size no longer asked for does not stay.
// Page faults of the process in a four-player Grand Prix, Windows 11, Ryzen 7 3700X: 136,000 -> 61,000 a second
// (6,000 -> 2,650 a frame; pf5-t5-nocache, pf5-t5-cache, 26/11/2026). #933 keeps large blocks too, by power-of-two
// class and for the recording buffers as well; this one is the copies alone, with a cap.
#define BLOCK_MIN (256u << 10)
#define BLOCK_N 24
#define BLOCK_BYTES (64ull << 20)
static PlatMutex block_lock = PLAT_MUTEX_INIT;
static copy_prefix *blocks[BLOCK_N];   // block_lock: the kept ones, oldest first
static int nblocks, block_mode = -1;
static uint64_t block_bytes, block_hits, block_made;   // block_lock: kept now; taken from the kept ones, made anew

static copy_prefix *block_get(size_t n) {   // a block with room for n bytes behind its prefix; NULL: no memory
    if (block_mode < 0) block_mode = rt_knob("COPY_CACHE", "1");
    if (n < BLOCK_MIN || !RT_KNOB_ON(block_mode)) {
        copy_prefix *pf = malloc(sizeof *pf + n);
        if (pf) pf->cap = 0;
        return pf;
    }
    copy_prefix *pf = NULL;
    plat_mutex_lock(&block_lock);
    int at = -1;
    for (int i = 0; i < nblocks; i++)
        if (blocks[i]->cap >= n && blocks[i]->cap <= n + n / 2 && (at < 0 || blocks[i]->cap < blocks[at]->cap)) at = i;
    if (at >= 0) {
        pf = blocks[at], block_bytes -= pf->cap, block_hits++;
        memmove(blocks + at, blocks + at + 1, sizeof *blocks * (size_t)(--nblocks - at));
    } else {
        block_made++;
    }
    plat_mutex_unlock(&block_lock);
    if (pf) return pf;
    size_t cap = (n + n / 8 + 0xffff) & ~(size_t)0xffff;   // some room: a frame's recordings differ a little in size
    if ((pf = malloc(sizeof *pf + cap))) pf->cap = cap;
    return pf;
}

static void block_put(copy_prefix *pf) {
    copy_prefix *old = NULL;
    if (pf->cap >= BLOCK_MIN && block_mode > 0) {   // ("ab": kept in the A blocks too, where none is taken)
        plat_mutex_lock(&block_lock);
        if (nblocks == BLOCK_N || (nblocks && block_bytes + pf->cap > BLOCK_BYTES)) {
            old = blocks[0], block_bytes -= old->cap;
            memmove(blocks, blocks + 1, sizeof *blocks * (size_t)--nblocks);
        }
        if (block_bytes + pf->cap <= BLOCK_BYTES) blocks[nblocks++] = pf, block_bytes += pf->cap, pf = NULL;
        plat_mutex_unlock(&block_lock);
    }
    free(old);
    free(pf);
}

// Asynchronous replay: copies released by the game, and per-submission clones, that a queued submission still reads.
// Freed once gfx_replayed_submits() reaches their used_at. Empty with synchronous replay.
static copy_prefix **zombies;
static uint32_t nzombies, cap_zombies;

static void zombie_add(copy_prefix *pf) {   // copy_lock held
    if (nzombies == cap_zombies) {
        cap_zombies = cap_zombies ? cap_zombies * 2 : 64;
        zombies = realloc(zombies, sizeof *zombies * cap_zombies);
        if (!zombies) rt_fatal("nvn: out of memory (released recording copies)");
    }
    zombies[nzombies++] = pf;
}

// MKW_COPY_KEEP=<submits> (diagnosis, default 0): released copies and clones are freed that many submits later than
// the replay of their last use. A run that dies with "corrupt command record" without it and not with it frees a copy
// something still reads (sim2-ahead-crit: with the game a frame ahead of the recording, MKW_FENCE_AHEAD).
static uint64_t copy_keep(void) {
    static int64_t keep = -1;
    if (keep < 0) {
        const char *e = cfg_get("MKW_COPY_KEEP");
        keep = e ? atoll(e) : 0;
        if (keep < 0) keep = 0;
        if (keep) rt_log("nvn: released command copies are kept %lld submits longer (MKW_COPY_KEEP)", (long long)keep);
    }
    return (uint64_t)keep;
}

// MKW_COPY_CHECK=1 (diagnosis): a freed copy is zeroed and kept in a ring of the last CHK_RING, so a replay that still
// reads it stops at once on a corrupt record, and nvn_copy_explain (called before that fatal) says which copy it was,
// the submit it was last used by and how far the replay was when it was freed.
#define CHK_RING 4096
static struct { copy_prefix *pf; uint64_t bytes, used_at, replayed, at; int who; } chk[CHK_RING];
static uint32_t chk_n;

static void copy_free(copy_prefix *pf, uint64_t replayed, int who) {   // copy_lock held
    static int on = -1;
    if (on < 0) {
        const char *e = cfg_get("MKW_COPY_CHECK");
        on = e && atoi(e) > 0;
        if (on) rt_log("nvn: freed command copies are zeroed and kept for a while (MKW_COPY_CHECK)");
    }
    if (!on) {
        block_put(pf);
        return;
    }
    uint32_t i = chk_n++ % CHK_RING;
    free(chk[i].pf);
    chk[i].pf = pf, chk[i].bytes = pf->bytes, chk[i].used_at = pf->used_at, chk[i].replayed = replayed;
    chk[i].at = __atomic_load_n(&nsubmits, __ATOMIC_RELAXED), chk[i].who = who;
    memset(pf + 1, 0, pf->bytes);
}

void nvn_copy_explain(const void *addr) {   // before a fatal: no lock, the process is ending
    uintptr_t a = (uintptr_t)addr;
    for (uint32_t i = 0; i < CHK_RING; i++) {
        uintptr_t lo = (uintptr_t)chk[i].pf;
        if (!lo || a < lo || a >= lo + sizeof(copy_prefix) + chk[i].bytes) continue;
        rt_log("nvn: %p is %llu bytes into a command copy of %llu bytes freed by %s at submit %llu: last used by submit "
               "%llu, the replay had done %llu then and %llu now", addr, (unsigned long long)(a - lo - sizeof(copy_prefix)),
               (unsigned long long)chk[i].bytes, chk[i].who == 0 ? "the sweep of released copies" : "a release with no use pending",
               (unsigned long long)chk[i].at, (unsigned long long)chk[i].used_at, (unsigned long long)chk[i].replayed,
               (unsigned long long)gfx_replayed_submits());
        return;
    }
    rt_log("nvn: %p is in no command copy freed lately (MKW_COPY_CHECK): submit %llu, the replay has done %llu", addr,
           (unsigned long long)__atomic_load_n(&nsubmits, __ATOMIC_RELAXED), (unsigned long long)gfx_replayed_submits());
}

static void zombie_sweep(uint64_t replayed) {   // copy_lock held
    uint64_t keep = copy_keep();
    for (uint32_t i = 0; i < nzombies;) {
        if (zombies[i]->used_at + keep <= replayed) {
            copy_free(zombies[i], replayed, 0);
            zombies[i] = zombies[--nzombies];
        } else {
            i++;
        }
    }
}

static copy_prefix *copy_find(uint64_t handle) {   // copy_lock held
    return nvn_hm_get(&copy_live, &handle);
}

int nvn_handle_live(uint64_t handle) {
    plat_mutex_lock_shared(&copy_lock);
    int live = copy_find(handle) != NULL;
    plat_mutex_unlock_shared(&copy_lock);
    return live;
}

// MKW_PRIV_LOG (perf.c): what the recordings hold in the C heap, live copies, released ones a queued submission still
// reads (zombies, clones included) and texture pins (#961's leak grew the C heaps ~2 MB a frame, wcap2)
static uint64_t n_clones;   // clones made for the asynchronous replay (cmd_copies_claim_async)
static uint64_t n_noctl, noctl_bytes;   // copies with neither control nor command memory to key them: never released
size_t nvn_cmd_census(char *out, size_t cap) {
    plat_mutex_lock_shared(&copy_lock);
    uint64_t zb = 0, n = ncopies, b = copy_bytes, nz = nzombies, made = copies_made, nn = n_noctl, nb = noctl_bytes;
    for (uint32_t i = 0; i < nzombies; i++) zb += zombies[i]->bytes;
    plat_mutex_unlock_shared(&copy_lock);
    uint64_t np = cmd_pin_count();
    plat_mutex_lock(&block_lock);
    uint64_t kn = (uint64_t)nblocks, kb = block_bytes, kh = block_hits, km = block_made;
    plat_mutex_unlock(&block_lock);
    int k = snprintf(out, cap, "recording copies %llu live %.1f MiB (%llu made), released and still read %llu %.1f MiB, "
                     "clones made %llu, texture pins %llu (%.1f MiB), made with no memory to release them by %llu %.1f MiB, "
                     "large blocks kept for reuse %llu %.1f MiB (%llu reused, %llu made; MKW_COPY_CACHE)",
                     (unsigned long long)n, b / 1048576.0,
                     (unsigned long long)made, (unsigned long long)nz, zb / 1048576.0,
                     (unsigned long long)__atomic_load_n(&n_clones, __ATOMIC_RELAXED), (unsigned long long)np,
                     np * sizeof(tex_t) / 1048576.0, (unsigned long long)nn, nb / 1048576.0, (unsigned long long)kn,
                     kb / 1048576.0, (unsigned long long)kh, (unsigned long long)km);
    return k > 0 ? (size_t)k : 0;
}

// A copy being submitted (live or a clone; nvn_qorder.c): its size is in its prefix, read without copy_lock because
// nothing frees or changes it while its submission is in use.
uint64_t nvn_copy_size(uint64_t handle) { return ((const copy_prefix *)(uintptr_t)handle - 1)->bytes; }

uint64_t nvn_handle_bytes(uint64_t handle) {
    plat_mutex_lock_shared(&copy_lock);
    const copy_prefix *pf = copy_find(handle);
    uint64_t n = pf ? pf->bytes : 0;
    plat_mutex_unlock_shared(&copy_lock);
    return n;
}

// Marks a live copy used by submission now; its size from OP_BEGIN to OP_END inclusive.
uint64_t cmd_copy_touch(uint64_t handle, uint64_t now, const char *what) {
    plat_mutex_lock_shared(&copy_lock);
    copy_prefix *pf = copy_find(handle);
    uint64_t bytes = 0;
    if (pf) __atomic_store_n(&pf->used_at, now, __ATOMIC_RELAXED), bytes = pf->bytes;
    plat_mutex_unlock_shared(&copy_lock);
    if (!pf) rt_fatal("nvn: %s: command handle %#llx is not a live recording (released or never recorded)", what,
                      (unsigned long long)handle);
    return bytes;
}

// The records of the recording [p, p + n), OP_BEGIN to OP_END, each of a known kind and inside it.
static void check_records(const uint8_t *p, size_t n) {
    for (size_t at = 0;;) {   // the records stay checked: a corrupt one stops here, not in the replay
        op_hdr h;
        memcpy(&h, p + at, sizeof h);
        if (h.size < 8 || (h.size & 7) || h.op >= OP_COUNT_ || h.op == OP_JUMP || h.op == OP_CALL || at + h.size > n ||
            (!at && h.op != OP_BEGIN))
            rt_fatal("nvn: corrupt recording at %p (op %u size %u)", (const void *)(p + at), h.op, h.size);
        at += h.size;
        if (h.op == OP_END) {
            if (at != n) rt_fatal("nvn: recording at %p ends at %zu of %zu bytes", (const void *)p, at, n);
            break;
        }
    }
}

// The recording [p, p + n), OP_BEGIN to OP_END (the recording buffer is one block: recording emits no OP_JUMP), copied
// into one host block of its exact size. One allocation and one copy: growing the copy record by record cost the
// game's main thread about 1 ms a frame in reallocations and small copies (1.4.3, field).
uint8_t *cmd_copy_flatten(const uint8_t *p, size_t n) {
    uint8_t *out = (uint8_t *)block_get(n);
    if (!out) rt_fatal("nvn: command copy allocation");
    memcpy(out + sizeof(copy_prefix), p, n);
    check_records(p, n);
    uint64_t cap = ((copy_prefix *)out)->cap;
    *(copy_prefix *)out = (copy_prefix){COPY_MAGIC, n, 0, 0, 0, cap};
    return out + sizeof(copy_prefix);
}

// The recording buffers (nvn_api_cmd.c cmd_reserve) are blocks too, with room for the copy's prefix in front of the
// records, so that a large recording's buffer can become its copy as it stands (cmd_copy_take) instead of being copied
// into another block. cmd_seg_resize: a buffer with room for cap bytes that holds the first used bytes of seg, which
// it frees (seg NULL: a new buffer); *got is its room. NULL: no memory, and seg stands. cmd_seg_free: a buffer no
// recording became a copy of.
uint8_t *cmd_seg_resize(uint8_t *seg, size_t used, size_t cap, size_t *got) {
    copy_prefix *pf = block_get(cap);
    if (!pf) return NULL;
    *got = pf->cap > cap ? (size_t)pf->cap : cap;
    if (seg) {
        memcpy(pf + 1, seg, used);
        block_put((copy_prefix *)(void *)seg - 1);
    }
    return (uint8_t *)(pf + 1);
}

void cmd_seg_free(uint8_t *seg) {
    if (seg) block_put((copy_prefix *)(void *)seg - 1);
}

// MKW_REC_HANDOVER (default 1; 0: every recording is copied, as before; "ab"): whether a recording of n bytes hands
// its buffer over. A four-player race draws its frame in one recording of ~7 MiB, ended by the thread that builds it
// just before that frame is submitted: the copy of those bytes was on the frame's critical path, and the buffer it
// was made from was rewritten from its start by the next frame. Only blocks the cache keeps (BLOCK_MIN bytes or more,
// MKW_COPY_CACHE on): the command buffer's next buffer then comes from the kept ones, with their pages mapped, and
// not from the allocator with a page fault a page. Windows, Ryzen 7 3700X, RTX 2060 SUPER, a Grand Prix at a fixed
// 60, in-run A/Bs and their inverted twins: four players -0.82 ms a frame (-0.37, -1.28, -0.81, -0.82; rh-s4-ab,
// rh-s4-abi, rh-s4-ab2, rh-s4-ab2i), one player -0.58 (-0.00, -1.15; rh-gp-ab, rh-gp-abi; 02/12/2026).
int cmd_copy_takes(size_t n) {
    static int mode = -1;
    if (mode < 0) {
        mode = rt_knob("REC_HANDOVER", "1");
        rt_log("nvn: a large recording's buffer becomes its copy%s (MKW_REC_HANDOVER)",
               !mode ? ": off" : mode == 2 ? " in the B blocks" : "");
    }
    if (block_mode < 0) block_mode = rt_knob("COPY_CACHE", "1");
    return n >= BLOCK_MIN && RT_KNOB_ON(mode) && RT_KNOB_ON(block_mode);
}

// The recording [seg, seg + n) in a buffer from cmd_seg_resize becomes the copy, checked as cmd_copy_flatten checks
// its own; the buffer is the copy's from here on.
uint8_t *cmd_copy_take(uint8_t *seg, size_t n) {
    check_records(seg, n);
    copy_prefix *pf = (copy_prefix *)(void *)seg - 1;
    uint64_t cap = pf->cap;
    *pf = (copy_prefix){COPY_MAGIC, n, 0, 0, 0, cap};
    return seg;
}

void cmd_copy_add(int by_command, uintptr_t lo, uintptr_t hi, uint8_t *copy) {
    nvn_hmap *pages = by_command ? &cmd_pages : &copy_pages;
    copy_prefix *pf = (copy_prefix *)copy - 1;
    uint64_t handle = (uintptr_t)copy;
    uintptr_t page = lo >> COPY_PAGE_SHIFT;
    plat_mutex_lock(&copy_lock);
    if (hi <= lo) n_noctl++, noctl_bytes += pf->bytes;
    pf->made_at = nsubmits;
    copy_bucket *b = nvn_hm_get(pages, &page);
    if (!b) {
        b = calloc(1, sizeof *b);
        if (!b) rt_fatal("nvn: command copy index");
        nvn_hm_put(pages, &page, b);
    }
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 8;
        b->v = realloc(b->v, b->cap * sizeof *b->v);
        if (!b->v) rt_fatal("nvn: command copy index");
    }
    b->v[b->n++] = (cmd_copy){lo, hi, copy};
    nvn_hm_put(&copy_live, &handle, pf);
    ncopies++;
    copy_bytes += pf->bytes;
    if (++copies_made % 20000 == 0)
        NVN_LOG("recording copies: %llu made, %llu live, %.1f MiB, submit %llu", (unsigned long long)copies_made,
                (unsigned long long)ncopies, copy_bytes / 1048576.0, (unsigned long long)nsubmits);
    plat_mutex_unlock(&copy_lock);
}

// Adding control memory again retires every recording copy made in it (the driver's handle lived there); adding command
// memory again, the copies of cmd_pages recorded in it.
void cmd_copies_release(int by_command, uintptr_t lo, uintptr_t hi) {
    nvn_hmap *pages = by_command ? &cmd_pages : &copy_pages;
    if (hi <= lo) return;
    uint64_t replayed = gfx_replayed_submits();
    plat_mutex_lock(&copy_lock);
    if (nzombies) zombie_sweep(replayed);
    for (uintptr_t pg = lo >> COPY_PAGE_SHIFT; pg <= (hi - 1) >> COPY_PAGE_SHIFT; pg++) {
        copy_bucket *b = nvn_hm_get(pages, &pg);
        if (!b) continue;
        for (uint32_t i = 0; i < b->n;) {
            cmd_copy *k = &b->v[i];
            if (!(k->lo < hi && lo < k->hi)) { i++; continue; }
            uint64_t handle = (uintptr_t)k->copy;
            copy_prefix *pf = (copy_prefix *)k->copy - 1;
            nvn_hm_del(&copy_live, &handle);
            ncopies--;
            copy_bytes -= pf->bytes;
            pf->magic = 0;
            if (pf->used_at + copy_keep() > replayed) zombie_add(pf);   // a queued submission still reads it
            else copy_free(pf, replayed, 1);
            b->v[i] = b->v[--b->n];
        }
        if (!b->n) {
            nvn_hm_del(pages, &pg);
            free(b->v);
            free(b);
        }
    }
    plat_mutex_unlock(&copy_lock);
}


uint64_t cmd_submit_next(void) { return __atomic_add_fetch(&nsubmits, 1, __ATOMIC_RELAXED); }

uint64_t nvn_submit_count(void) { return __atomic_load_n(&nsubmits, __ATOMIC_RELAXED); }

// Asynchronous replay, at submission now: every handle must be live; a copy a queued submission still reads keeps that
// submission's deferred binds, so when it holds deferred binds (or is not known to hold none) this submission gets a
// clone in out[i], freed after its replay. Otherwise out[i] is the handle itself.
void cmd_copies_claim_async(const uint64_t *handles, uint64_t *out, int n, uint64_t now) {
    uint64_t replayed = gfx_replayed_submits();
    plat_mutex_lock(&copy_lock);
    if (nzombies) zombie_sweep(replayed);
    for (int i = 0; i < n; i++) {
        copy_prefix *pf = copy_find(handles[i]);
        if (!pf) {
            plat_mutex_unlock(&copy_lock);
            rt_fatal("nvn: QueueSubmitCommands: command handle %#llx is not a live recording (released or never recorded)",
                     (unsigned long long)handles[i]);
        }
        out[i] = handles[i];
        if (pf->used_at > replayed && pf->used_at != now && pf->deferred != 1) {
            size_t sz = sizeof *pf + pf->bytes;
            copy_prefix *cl = block_get((size_t)pf->bytes);
            if (!cl) rt_fatal("nvn: out of memory (recording clone, %zu bytes)", sz);
            uint64_t cap = cl->cap;
            memcpy(cl, pf, sz);
            cl->cap = cap;
            cl->magic = 0;   // not a live handle: the game never sees it
            cl->used_at = now;
            zombie_add(cl);
            out[i] = (uintptr_t)(cl + 1);
            __atomic_fetch_add(&n_clones, 1, __ATOMIC_RELAXED);
        } else {
            pf->used_at = now;
        }
    }
    plat_mutex_unlock(&copy_lock);
    if (now % 7200 == 0)
        rt_log("nvn: asynchronous replay at submit %llu: %llu recording clones so far, %u copies waiting for the replay",
               (unsigned long long)now, (unsigned long long)__atomic_load_n(&n_clones, __ATOMIC_RELAXED), nzombies);
}

// After the submit's walk: whether a live copy holds deferred binds (a later submission then needs no clone of it).
void cmd_copy_set_deferred(uint64_t handle, int some) { ((copy_prefix *)(uintptr_t)handle - 1)->deferred = some ? 2 : 1; }

// A recording made of ops [ops, ops + n) (no OP_BEGIN or OP_END among them) for the replay alone (nvn_qorder.c's
// streams): freed once the replay reached the newest submission, as the clones are.
uint8_t *nvn_stream_alloc(size_t n) {   // where the n bytes of ops go (nvn_stream_commit makes the recording)
    copy_prefix *pf = block_get(n + 16);
    if (!pf) rt_fatal("nvn: out of memory (queue order stream, %zu bytes)", n);
    return (uint8_t *)(pf + 1) + 8;
}

uint64_t nvn_stream_commit(uint8_t *ops, size_t n) {
    uint8_t *p = ops - 8;
    copy_prefix *pf = (copy_prefix *)(void *)p - 1;
    op_hdr b = {OP_BEGIN, 8}, e = {OP_END, 8};
    memcpy(p, &b, sizeof b);
    memcpy(ops + n, &e, sizeof e);
    plat_mutex_lock(&copy_lock);
    *pf = (copy_prefix){0, n + 16, nsubmits, nsubmits, 1, pf->cap};
    zombie_add(pf);
    plat_mutex_unlock(&copy_lock);
    return (uintptr_t)p;
}
