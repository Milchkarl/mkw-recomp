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

// ---------------------------------------------------------------- VRAM mirror of buffer-bound pools
// An imported pool keeps vertices, indices, constants
// and storage buffers in system memory, so a discrete GPU reads them over PCIe on every draw (GTX 1050 Ti and RTX
// 3090 Ti: about 110 ms of GPU time per frame in the field). In mirror mode (device class discrete, MKW_MEMORY) an
// imported pool gets a device-local buffer over its imported range the first time the replay uses it as a vertex,
// index, uniform, storage or indirect buffer (vk_mem_use). From then on those bindings, and the buffer copies, fills
// and uniform updates that touch the pool (vk_mem_pick), use the mirror at the same offsets. Guest memory stays what
// the CPU reads and writes; textures and every host path that reads or writes pool bytes keep using it.
// - CPU -> mirror: the first access of a submission to a mirror syncs it (mirror_sync): the 2 MiB write-watch
//   snapshots of its regions for this epoch (snap_regions, shared with the texture checks: the OS bits keep one
//   consumer, the shared page generations) and every page stamped after the mirror's mgen goes into a copy; so do the
//   nvnMemoryPoolFlushMappedRange ranges. The first use copies the whole range. The copies run in a prologue command
//   buffer that vk_sync.c submits right before the part that accessed the mirror first, between full barriers.
//   vk_mem_mirror_begin snaps the regions of the pools the previous submission accessed in a few merged queries.
// - GPU -> guest: what the replay writes into a mirror (storage buffers its shaders write, buffer copies, fills,
//   uniform updates, texture-to-buffer copies: vk_mem_gpu_wrote) goes back into the imported buffer at the end of the
//   submission, exact byte ranges, before the fence signals (vk_mem_mirror_end).
// - MKW_MEMORY=verify: every submission also copies up to VERIFY_BYTES of mirror pages, round robin, into host memory;
//   at its fence the pages the CPU has not written since their sync are compared with guest memory.
// A pool stays imported when its mirror would not fit the VRAM budget, its range is not write-watched, it overlaps
// another pool or the allocation fails.
#define VERIFY_BYTES (4u << 20)
#define VERIFY_SAMPLES 64
#define VERIFY_LOG 16
enum { MR_BUDGET, MR_UNTRACKED, MR_OVERLAP, MR_ALLOC, MR_N };

// A mirror takes free space in the blocks VMA already holds before it asks for a new one (MKW_MIRROR_FREE, default 1;
// 0 as before): first in VMA's own device-local blocks, then in the texture pool's when that memory type takes the
// buffer. Only a new block goes through the budget check, which counts VMA's whole blocks with their empty space: on a
// full card it refused every mirror while the texture pool's blocks held hundreds of MiB free (the 4 GB logs of #481:
// 137-368 MiB of mirrors refused with 358-1110 MiB empty there).
// On this PC as a 3.5 GB card at 1080p (MKW_VRAM_SIM=3584, the render targets in VRAM, 03/12/2026) every pool stayed
// imported, 1004 of them (550 MiB), and the GPU read them over PCIe on every draw: 13.5-17.5 ms of GPU a frame, the
// 1920x1080 passes 4.5-6.9 ms (f-sim-1080-a/b/c), as on the 12 GB card with every pool imported (MKW_MEMORY=import:
// 13.5-16.7 and 4.4-6.5, m-12g-import). Taking free space, 835 pools (372 MiB) got a mirror, 923 of the mirrors made
// in the texture pool: 10.5-11.3 ms, passes 2.2-2.9, 1.00x (f-sim-1080-fit3), near the 12 GB card's 9.6-11.5 and
// 1.3-1.6. The textures they displace go to system memory, where all of a race's cost 2.5 ms a frame (p2-12g-tex). On
// the 12 GB card every mirror found room in VMA's own blocks (m-12g-fit3, GPU unchanged). A refused pool stays refused,
// as before: trying them again every 120 frames mirrored 93 MiB more and saved no GPU time (f-sim-1080-fit7).
// The cost: the mirrors' tracking on the replay thread (pre-snap and syncs) is then what a large card pays, 1.6 ms a
// frame median on the 3.5 GB card against 0.03 with every pool imported, 1.7-1.9 on the 12 GB card (g-sim-1080-a/b,
// f-sim-1080-a/b, g-12g-1080, p2-12g-base), before the pre-snap by each pool's period (MKW_PRESNAP_PERIOD), which
// took the 12 GB card's to 0.63 (rb-12g-1080, 03/12/2026). MKW_MIRROR_FREE=0 gives it back where the CPU, not the
// GPU, is the limit.
enum { MF_NEW, MF_VMA, MF_TEXPOOL, MF_N };   // where a mirror was made: a new allocation, VMA's free space, the pool's
static int mfree = -1;                       // use_lock: MKW_MIRROR_FREE, read at the first mirror
static int mfree_texpool = -1;               // use_lock: the texture pool's memory type takes a mirror's buffer
static volatile int64_t m_made_n[MF_N], m_made_bytes[MF_N];

// use_lock held: a mirror's buffer in free space VMA already holds, MF_NEW when there is none. VMA's custom-pool path
// does not check a buffer's memory types, so the texture pool's is checked here, once: a usage's buffers share them.
static int mirror_in_free_space(VkCtx *c, const VkBufferCreateInfo *bi, VkBuffer *b, VmaAllocation *a) {
    *b = VK_NULL_HANDLE, *a = NULL;
    if (mfree < 0) {
        const char *e = cfg_get("MKW_MIRROR_FREE");
        if (e && *e && strcmp(e, "0") && strcmp(e, "1")) rt_log("mem: MKW_MIRROR_FREE=%s is not 0 or 1: 1", e);
        mfree = !(e && !strcmp(e, "0"));
    }
    if (!mfree) return MF_NEW;
    VmaAllocationCreateInfo ai = {.flags = VMA_ALLOCATION_CREATE_NEVER_ALLOCATE_BIT,
                                  .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
                                  .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    if (vmaCreateBuffer(c->vma, bi, &ai, b, a, NULL) == VK_SUCCESS) return MF_VMA;
    *b = VK_NULL_HANDLE, *a = NULL;
    uint32_t type = 0;
    VmaPool tp = vk_tex_pool_handle(&type);
    if (!tp) return MF_NEW;
    if (mfree_texpool < 0) {
        VkBufferCreateInfo ti = *bi;
        ti.size = 65536;
        VkBuffer t;
        VkMemoryRequirements mr = {0};
        if (vkCreateBuffer(c->device, &ti, NULL, &t) == VK_SUCCESS)
            vkGetBufferMemoryRequirements(c->device, t, &mr), vkDestroyBuffer(c->device, t, NULL);
        mfree_texpool = (int)(mr.memoryTypeBits >> type & 1);
        rt_log("mem: mirror: the texture pool's memory type %u %s a mirror's buffer (its types %#x)", type,
               mfree_texpool ? "takes" : "cannot take", mr.memoryTypeBits);
    }
    if (!mfree_texpool) return MF_NEW;
    VmaAllocationCreateInfo pa = {.flags = VMA_ALLOCATION_CREATE_NEVER_ALLOCATE_BIT, .pool = tp};
    if (vmaCreateBuffer(c->vma, bi, &pa, b, a, NULL) == VK_SUCCESS) return MF_TEXPOOL;
    *b = VK_NULL_HANDLE, *a = NULL;
    return MF_NEW;
}

int vk_mirror_on;
int mirror_verify;
int mirror_gap = 2;             // pre-snap: hot pools at most this many 2 MiB regions apart share one query
int presnap_period_mode = 1;    // MKW_PRESNAP_PERIOD (default 1; "ab"): the pre-snap by each pool's own sync period
int mirror_cpu_gen = 1;         // MKW_MIRROR_CPU_GEN (default 1; "ab"): sync by the CPU stamps only (vk_mem_gen.c)
static PoolRec **mlist;                // pool_lock: mirrored pools by import_lo
static int nm, mcap;
static uint32_t msub;                  // replay: number of the submission being recorded
static int mm_active, mm_inited;       // replay: this submission's write-backs merge by bytes (vk_mem_mmerge.c)
// Whose: a pool without a shadow (every pool on Windows, MKW_SHADOW off there). A shadowed pool's write-back reaches
// guest memory through the shadow's own merge (vk_mem_merge.c), which keeps the CPU's bytes: with the merge on every
// pool, a Linux race (shadows) counted none kept by it (MKW_MIRROR_MERGE_CENSUS, wm1 20/11/2026), and it cost +0.2-0.3
// ms of GPU a frame over the copy (MKW_MIRROR_MERGE_TIME, wab5/wab5i). MKW_MIRROR_MERGE_ALL=1 merges those too.
static int merged(const PoolRec *r) { return mm_active && (!r->smap || mmerge_all); }
static uint32_t mepoch;                // replay: its write-watch snapshot epoch (vk_texture_epoch)
typedef struct { PoolRec *r; uint64_t off, size; } MRange;
// The replay's chunks record on several threads (MKW_REPLAY_PAR): a pool's first access of the submission (creation,
// sync) and the lists go under use_lock; a pool already synced in this submission is read without it.
static PlatMutex use_lock = PLAT_MUTEX_INIT;
static MRange *pend, *wbl;             // use_lock: copies for the next prologue; GPU writes into mirrors this submission
static int npend, cpend, nwbl, cwbl;
// The list a prologue records, swapped with pend under use_lock: the parts of a submission are sent while its later
// chunks are still being recorded (vk_exec_par.c send_ready), and those threads add to pend meanwhile. Read in place
// and emptied at the end, the prologue dropped what they added (~260 ranges every 600 frames of a four-player race, so
// pages whose write never reached VRAM until they were written again) and sorted an array they could move: with the
// array moved at every add, 3 of 6 chunked replays of such a frame died of it in malloc or copy_ranges, and none of 14
// with the swap (22/11/2026).
static MRange *psend;
static int csend;
// MKW_MIRROR_REUP=1 (diagnosis, replay only): the GPU writes of the last submission, to count the pages the next sync
// uploads again although only the GPU wrote them since (NX2navi 6c971b7 saved 57 of 60 MiB a frame that way; here the
// write-back is a GPU copy that stamps no page, so the count should stay near zero; mir-reup, 14/11/2026).
static MRange *wbprev;
static int nwbprev, cwbprev, reup_diag = -1;
static VkBufferCopy *mregions;         // replay: vkCmdCopyBuffer regions
static int cregions;
static PlatMutex flush_lock = PLAT_MUTEX_INIT;

typedef struct {
    uint64_t subs, syncs, upload_bytes, upload_copies, first_n, first_bytes, wb_bytes, wb_copies, wb_ranges;
    uint64_t presnap_queries, sync_queries, presnap_t, sync_t, prologues, presnap_bytes, reup_bytes, gpu_kept_bytes;
} MirrorAcc;
static MirrorAcc mrep;                 // replay: this submission
static uint64_t presnap_q_tot, sync_q_tot;   // gen_lock: queries since the start (vk_mem_mirror_queries)
static MirrorAcc macc;                 // mirror_stat_lock: since the last summary
static PlatMutex mirror_stat_lock = PLAT_MUTEX_INIT;
volatile int64_t m_live_n, m_live_bytes;
static volatile int64_t m_refused_n[MR_N], m_refused_bytes[MR_N];
static volatile int64_t m_flush_calls, m_flush_bytes, v_pages, v_skipped, v_mismatch;


static void range_add(MRange **a, int *n, int *cap, PoolRec *r, uint64_t off, uint64_t size) {
    if (*n && (*a)[*n - 1].r == r && (*a)[*n - 1].off + (*a)[*n - 1].size == off) {
        (*a)[*n - 1].size += size;
        return;
    }
    if (*n == *cap) vk_mem_grow((void **)a, cap, sizeof **a);
    (*a)[(*n)++] = (MRange){r, off, size};
}

static int range_cmp(const void *x, const void *y) {
    const MRange *a = x, *b = y;
    if (a->r != b->r) return (uintptr_t)a->r < (uintptr_t)b->r ? -1 : 1;
    return a->off < b->off ? -1 : a->off > b->off;
}

// Records the ranges as one vkCmdCopyBuffer per pool, overlapping and adjacent ranges merged; to_mirror: buf -> mbuf,
// else mbuf -> buf. Returns the commands recorded; adds what they move to *bytes and *copies.
static int copy_ranges(VkCommandBuffer cb, MRange *a, int n, int to_mirror, uint64_t *bytes, uint64_t *copies) {
    qsort(a, (size_t)n, sizeof *a, range_cmp);
    int rec = 0;
    for (int i = 0; i < n;) {
        PoolRec *r = a[i].r;
        uint64_t lim = r->import_hi - r->import_lo;
        int k = 0;
        for (; i < n && a[i].r == r; i++) {
            uint64_t lo = a[i].off, hi = a[i].off + a[i].size;
            if (hi > lim) hi = lim;
            if (lo >= hi) continue;
            if (k && lo <= mregions[k - 1].srcOffset + mregions[k - 1].size) {
                uint64_t end = mregions[k - 1].srcOffset + mregions[k - 1].size;
                if (hi > end) mregions[k - 1].size += hi - end;
                continue;
            }
            if (k == cregions) vk_mem_grow((void **)&mregions, &cregions, sizeof *mregions);
            mregions[k++] = (VkBufferCopy){lo, lo, hi - lo};
        }
        if (!k) continue;
        if (to_mirror) vkCmdCopyBuffer(cb, r->buf, r->mbuf, (uint32_t)k, mregions);
        else vkCmdCopyBuffer(cb, r->mbuf, r->buf, (uint32_t)k, mregions);
        rec++;
        for (int j = 0; j < k; j++) *bytes += mregions[j].size;
        *copies += (uint64_t)k;
    }
    return rec;
}

static void mbarrier(VkCommandBuffer cb, VkPipelineStageFlags2 ss, VkAccessFlags2 sa, VkPipelineStageFlags2 ds,
                     VkAccessFlags2 da) {
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = ss, .srcAccessMask = sa,
                           .dstStageMask = ds, .dstAccessMask = da};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &di);
}

static void refuse(PoolRec *r, int why, const char *what) {
    r->mstate = MS_REFUSED;
    uint64_t n = r->import_hi - r->import_lo;
    if (plat_inc64(&m_refused_n[why]) <= 4) {
        char f[160];
        flag_names(r->flags, f, sizeof f);
        rt_log("mem: pool %#llx+%#llx (%s) stays imported: %s", (unsigned long long)r->lo, (unsigned long long)r->size,
               f, what);
    }
    plat_add64(&m_refused_bytes[why], (int64_t)n);
}

// Replay thread: the pool's mirror on its first buffer use.
static void mirror_create(PoolRec *r) {
    VkCtx *c = vk_ctx();
    uint64_t n = r->import_hi - r->import_lo;
    r->mstate = MS_REFUSED;
    __atomic_add_fetch(&mirror_gen, 1, __ATOMIC_RELEASE);
    if (r->kind != POOL_IMPORT || !r->buf || !n) return;
    plat_mutex_lock_shared(&pool_lock);
    int i = pidx_upper(&pool_index, r->lo) - 1;
    while (i >= 0 && pool_index.e[i].buf != r) i--;
    int alone = i >= 0 && (i == 0 || pool_index.maxhi[i - 1] <= pool_index.e[i].lo) &&
                (i + 1 == pool_index.n || pool_index.e[i + 1].lo >= pool_index.e[i].hi);
    plat_mutex_unlock_shared(&pool_lock);
    if (i < 0) return;   // finalized meanwhile
    if (!alone) return refuse(r, MR_OVERLAP, "it overlaps another pool");
    uint64_t r0 = r->import_lo >> SNAP_SHIFT, r1 = (r->import_hi - 1) >> SNAP_SHIFT;
    if (r1 >= SNAP_REGIONS) return refuse(r, MR_UNTRACKED, "outside the write-watched address space");
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n, .usage = pool_usage(c),
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VkBuffer fb;   // made in free space VMA already holds: no new block, so no budget check (MKW_MIRROR_FREE)
    VmaAllocation fa;
    int where = mirror_in_free_space(c, &bi, &fb, &fa);
    uint64_t used, budget;
    int exact;
    if (where == MF_NEW && vk_mem_vram(&used, &budget, &exact) && used + n + budget / 8 > budget) {
        char why[128];
        snprintf(why, sizeof why, "its %.1f MiB mirror does not fit the VRAM budget (%.0f of %.0f MiB in use)",
                 n / 1048576.0, used / 1048576.0, budget / 1048576.0);
        return refuse(r, MR_BUDGET, why);
    }
    gen_lock_x();
    ww_who = WW_MCREATE;
    uint64_t nq = snap_regions(r0, r1, mepoch);
    mrep.sync_queries += nq, sync_q_tot += nq;
    int untracked = 0;
    for (uint64_t k = r0; k <= r1; k++) untracked |= snap_untracked[k];
    r->mgen = gen_now;   // the whole-range copy below holds every write observed so far
    plat_mutex_unlock(&gen_lock);
    if (untracked) {
        if (where != MF_NEW) vmaDestroyBuffer(c->vma, fb, fa);
        return refuse(r, MR_UNTRACKED, "its range is not write-watched");
    }
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
                                  .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    VkResult res = VK_SUCCESS;
    if (where != MF_NEW) r->mbuf = fb, r->malloc_ = fa;
    else res = vmaCreateBuffer(c->vma, &bi, &ai, &r->mbuf, &r->malloc_, NULL);
    if (res != VK_SUCCESS) {
        r->mbuf = VK_NULL_HANDLE, r->malloc_ = NULL;
        char why[96];
        snprintf(why, sizeof why, "device-local allocation of %.1f MiB failed (%d)", n / 1048576.0, (int)res);
        return refuse(r, MR_ALLOC, why);
    }
    plat_mutex_lock(&pool_lock);
    if (nm == mcap) vk_mem_grow((void **)&mlist, &mcap, sizeof *mlist);
    int at = nm;
    while (at > 0 && mlist[at - 1]->import_lo > r->import_lo) at--;
    memmove(mlist + at + 1, mlist + at, (size_t)(nm - at) * sizeof *mlist);
    mlist[at] = r;
    nm++;
    plat_mutex_unlock(&pool_lock);
    range_add(&pend, &npend, &cpend, r, 0, n);
    __atomic_store_n(&r->acc_sub, msub, __ATOMIC_RELEASE);
    // After mbuf, the copy queued and acc_sub: vk_mem_use reads it without use_lock, and what it returns goes to the GPU
    // with the copies queued by then.
    __atomic_store_n(&r->mstate, MS_ON, __ATOMIC_RELEASE);
    mrep.first_n++, mrep.first_bytes += n;
    plat_inc64(&m_live_n);
    plat_add64(&m_live_bytes, (int64_t)n);
    plat_inc64(&m_made_n[where]), plat_add64(&m_made_bytes[where], (int64_t)n);
    if (where == MF_TEXPOOL) {   // the priority thread sees textures only: the block holds a hot buffer now
        VmaAllocationInfo vi;
        vmaGetAllocationInfo(c->vma, r->malloc_, &vi);
        if ((r->mheld = vi.deviceMemory)) vk_mem_prio_hold(r->mheld, 1);
    }
}

void mirror_forget(PoolRec *r) {
    __atomic_add_fetch(&mirror_gen, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < nm; i++)
        if (mlist[i] == r) {
            memmove(mlist + i, mlist + i + 1, (size_t)(nm - i - 1) * sizeof *mlist);
            nm--;
            plat_dec64(&m_live_n);
            plat_add64(&m_live_bytes, -(int64_t)(r->import_hi - r->import_lo));
            break;
        }
}

// Finalized mirrored pools waiting for mirror_retire; vk_mem_shutdown destroys those whose callback never ran.
static PoolRec **retiring;
static int nretiring, cretiring;
static PlatMutex retire_lock = PLAT_MUTEX_INIT;

void mirror_retiring(PoolRec *r) {
    plat_mutex_lock(&retire_lock);
    if (nretiring == cretiring) vk_mem_grow((void **)&retiring, &cretiring, sizeof *retiring);
    retiring[nretiring++] = r;
    plat_mutex_unlock(&retire_lock);
}

int retiring_count(void) {
    plat_mutex_lock(&retire_lock);
    int n = nretiring;
    plat_mutex_unlock(&retire_lock);
    return n;
}

void mirror_retire(void *arg) {
    plat_mutex_lock(&retire_lock);
    for (int i = 0; i < nretiring; i++)
        if (retiring[i] == arg) { retiring[i] = retiring[--nretiring]; break; }
    plat_mutex_unlock(&retire_lock);
    destroy_rec(vk_ctx(), arg);
}

// vk_mem_shutdown, pool_lock held, after the indexed pools went: mirrors went with their pools; finalized pools whose
// callback never ran go now.
void mirror_reset(VkCtx *c) {
    nm = npend = nwbl = 0;
    mmerge_shutdown(c);
    mm_inited = mm_active = 0;
    for (int i = 0; i < nretiring; i++) destroy_rec(c, retiring[i]);
    nretiring = 0;
}

// Replay thread, the first access of this submission: queues the copies of the pages written since the last sync.
static void mirror_sync(PoolRec *r) {
    uint64_t t0 = qpc();
    uint64_t lo = r->import_lo, hi = r->import_hi;
    uint64_t r0 = lo >> SNAP_SHIFT, r1 = (hi - 1) >> SNAP_SHIFT;
    int excl = 0;
    gen_lock_s();
    for (uint64_t k = r0; k <= r1; k++)
        if (snap_at[k] != mepoch) { excl = 1; break; }
    if (excl) {
        plat_mutex_unlock_shared(&gen_lock);
        gen_lock_x();
        ww_who = WW_MSYNC;
        uint64_t nq = snap_regions(r0, r1, mepoch);
        mrep.sync_queries += nq, sync_q_tot += nq;
    }
    uint32_t since = r->mgen;
    for (uint64_t k = r0; k <= r1; k++) {
        if (reg_max[k] <= since) continue;
        uint64_t a = k << SNAP_SHIFT, b = a + (1ull << SNAP_SHIFT);
        if (a < lo) a = lo;
        if (b > hi) b = hi;
        const uint32_t *ch = gen_chunk[a >> GEN_CHUNK_SHIFT];   // a 2 MiB region lies in one chunk
        if (!ch) continue;
        // pages only the GPU wrote since the last sync (their fence stamped gen_chunk, not cpu_gen_chunk) are in the
        // mirror already; a chunk without a CPU stamp ever has none to copy
        const uint32_t *cc = RT_KNOB_ON(mirror_cpu_gen) ? cpu_gen_chunk[a >> GEN_CHUNK_SHIFT] : ch;
        for (uint64_t x = a; x < b; x += 1ull << GEN_PAGE_SHIFT)
            if (ch[(x >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)] > since) {
                if (!cc || cc[(x >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)] <= since) {
                    mrep.gpu_kept_bytes += 1ull << GEN_PAGE_SHIFT;
                    continue;
                }
                range_add(&pend, &npend, &cpend, r, x - lo, 1ull << GEN_PAGE_SHIFT);
                if (reup_diag > 0)
                    for (int i = 0; i < nwbprev; i++)
                        if (wbprev[i].r == r && wbprev[i].off < x - lo + (1ull << GEN_PAGE_SHIFT) &&
                            wbprev[i].off + wbprev[i].size > x - lo) {
                            mrep.reup_bytes += 1ull << GEN_PAGE_SHIFT;
                            break;
                        }
            }
    }
    r->mgen = gen_now;
    if (excl) plat_mutex_unlock(&gen_lock);
    else plat_mutex_unlock_shared(&gen_lock);
    if (__atomic_load_n(&r->fl_hi, __ATOMIC_ACQUIRE)) {
        plat_mutex_lock(&flush_lock);
        uint64_t a = r->fl_lo, b = r->fl_hi;
        r->fl_hi = 0;
        plat_mutex_unlock(&flush_lock);
        a = a > lo ? a & ~0xfffull : lo;
        b = b < hi ? (b + 0xfff) & ~0xfffull : hi;
        if (a < b) range_add(&pend, &npend, &cpend, r, a - lo, b - a);
    }
    mrep.syncs++;
    mrep.sync_t += qpc() - t0;
    __atomic_store_n(&r->acc_prev, r->acc_sub, __ATOMIC_RELAXED);   // the sync period vk_mem_mirror_begin reads
    // Last: a thread that finds it set uses the mirror without use_lock, and its chunk may be sent at once, so the copies
    // are in pend by then. Set first, a chunk used a mirror whose copies were not queued yet, ~900 times every 600
    // frames of a four-player race.
    __atomic_store_n(&r->acc_sub, msub, __ATOMIC_RELEASE);
}

void vk_mem_use(VkMemSpan *sp) {
    PoolRec *r = sp->pool;
    if (__atomic_load_n(&r->mstate, __ATOMIC_ACQUIRE) != MS_ON || __atomic_load_n(&r->acc_sub, __ATOMIC_ACQUIRE) != msub) {
        plat_mutex_lock(&use_lock);
        if (r->mstate == MS_NONE) mirror_create(r);
        if (r->mstate == MS_ON && r->acc_sub != msub) mirror_sync(r);
        plat_mutex_unlock(&use_lock);
        if (r->mstate != MS_ON) return;
    }
    sp->buffer = r->mbuf;
}

void vk_mem_pick(VkMemSpan *sp) {
    PoolRec *r = sp->pool;
    if (!r || __atomic_load_n(&r->mstate, __ATOMIC_ACQUIRE) != MS_ON) return;
    if (__atomic_load_n(&r->acc_sub, __ATOMIC_ACQUIRE) != msub) {
        plat_mutex_lock(&use_lock);
        if (r->acc_sub != msub) mirror_sync(r);
        plat_mutex_unlock(&use_lock);
    }
    sp->buffer = r->mbuf;
}

int vk_mem_mirror_probe(uint64_t addr) {
    VkMemSpan sp;
    if (!vk_mirror_on || !vk_mem_resolve(addr, 1, &sp) || !sp.pool) return 0;
    mepoch = vk_texture_epoch();
    vk_mem_use(&sp);
    return ((PoolRec *)sp.pool)->mstate == MS_ON;
}

void vk_mem_mirror_queries(uint64_t *pre, uint64_t *sync) {
    gen_lock_x();
    *pre = presnap_q_tot, *sync = sync_q_tot;
    plat_mutex_unlock(&gen_lock);
}

void vk_mem_gpu_wrote(const VkMemSpan *sp, uint64_t size) {
    PoolRec *r = sp->pool;
    if (!r || r->mstate != MS_ON || sp->buffer != r->mbuf || !size) return;
    plat_mutex_lock(&use_lock);
    range_add(&wbl, &nwbl, &cwbl, r, sp->offset, size);
    if (merged(r)) mmerge_note(r, sp->offset, size);
    plat_mutex_unlock(&use_lock);
}

void nvn_pool_flushed(const pool_t *p, uint64_t off, uint64_t size) {
    if (!vk_mirror_on || !size || !p->mem) return;
    plat_inc64(&m_flush_calls);
    plat_add64(&m_flush_bytes, (int64_t)size);
    plat_mutex_lock_shared(&pool_lock);
    const pidx_ent *e = pidx_find(&pool_index, (uintptr_t)p->mem, 0);
    PoolRec *r = e && e->key == p ? e->buf : NULL;
    if (r && r->mstate == MS_ON) {
        uint64_t a = (uintptr_t)p->mem + off, b = a + size;
        plat_mutex_lock(&flush_lock);
        if (!r->fl_hi) r->fl_lo = a, r->fl_hi = b;
        else {
            if (a < r->fl_lo) r->fl_lo = a;
            if (b > r->fl_hi) r->fl_hi = b;
        }
        plat_mutex_unlock(&flush_lock);
    }
    plat_mutex_unlock_shared(&pool_lock);
}


void vk_mem_mirror_begin(void) {
    if (!vk_mirror_on) {   // import mode: the texture checks' snapshots still skip frozen regions
        if (!freeze_idle) return;
        gen_lock_x();
        ww_ep++;
        freeze_pass();
        plat_mutex_unlock(&gen_lock);
        return;
    }
    uint64_t t0 = qpc();
    if (!mm_inited) mm_inited = 1, mmerge_init(vk_ctx());
    mm_active = mmerge_ready();
    uint32_t prev = msub;
    msub = msub + 1 ? msub + 1 : 1;
    __atomic_add_fetch(&mirror_gen, 1, __ATOMIC_RELEASE);
    mepoch = vk_texture_epoch();
    uint64_t q = 0, run0 = 0, run1 = 0;
    int have = 0;
    // The pools whose own sync period says they sync in this submission: as long since their last sync as between
    // their last two (MKW_PRESNAP_PERIOD, default 1; a period of one submission is taken too). The pools synced in the
    // submission before (MKW_PRESNAP_PERIOD=0) are not the next one's in a race, where a frame is three submissions
    // and one of them syncs the mirrors: in a race's write-watch trace (6,000 frames, 02/12/2026) that rule took none
    // of the ~143 regions a frame the syncs needed, and the syncs queried them again one pool at a time; the period
    // took 97.9 % of them (92.1 % before the race), and 1.4 regions a frame not needed. A/B in two 24-kart races, 152
    // paired windows: write watch 1.97 -> 1.45 ms a frame, replay -0.42 ms. A pair read while mirror_sync writes it
    // only mispredicts.
    int period = RT_KNOB_ON(presnap_period_mode);
    plat_mutex_lock_shared(&pool_lock);
    gen_lock_x();
    ww_ep++;
    ww_who = WW_MPRE;
    uint64_t b0 = ww_bytes;
    for (int i = 0; i < nm; i++) {
        const PoolRec *r = mlist[i];
        uint32_t last = __atomic_load_n(&r->acc_sub, __ATOMIC_ACQUIRE);
        if (period) {
            uint32_t before = __atomic_load_n(&r->acc_prev, __ATOMIC_RELAXED);
            if (!last || !before || msub - last != last - before) continue;
        } else if (last != prev)
            continue;
        uint64_t a = r->import_lo >> SNAP_SHIFT, b = (r->import_hi - 1) >> SNAP_SHIFT;
        if (have && a <= run1 + 1 + (uint64_t)mirror_gap) {
            if (b > run1) run1 = b;
            continue;
        }
        if (have) q += snap_regions(run0, run1, mepoch);
        run0 = a, run1 = b, have = 1;
    }
    if (have) q += snap_regions(run0, run1, mepoch);
    mrep.presnap_bytes += ww_bytes - b0;
    presnap_q_tot += q;
    if (freeze_idle) freeze_pass();
    plat_mutex_unlock(&gen_lock);
    plat_mutex_unlock_shared(&pool_lock);
    mrep.subs++;
    mrep.presnap_queries += q;
    mrep.presnap_t += qpc() - t0;
}

int vk_mem_mirror_pending(void) {
    plat_mutex_lock(&use_lock);
    int n = npend;
    plat_mutex_unlock(&use_lock);
    return n + mmerge_pending();
}

void vk_mem_mirror_prologue(VkCommandBuffer cb) {
    plat_mutex_lock(&use_lock);
    MRange *a = pend;
    int n = npend, cap = cpend;
    pend = psend, cpend = csend, npend = 0;
    psend = a, csend = cap;
    plat_mutex_unlock(&use_lock);
    if (!n) {   // only the bases of the merged write-backs (vk_mem_mmerge.c), which need no barrier before them
        mmerge_prologue(cb, 0);
        return;
    }
    // A shadowed pool's mirror is copied from its shadow, which holds the writes stamped up to its sgen only. A pool
    // already synced for this submission (by the early thread or an earlier part) is not synced again, so the shadow
    // keeps the bytes of that sync, but the mirror sync's query stamps the writes made since and listed them, and its
    // mgen claimed them: they were never copied again (#61, the menu labels drew another frame's glyphs). Measured
    // after the shadow sync: 1,242-2,101 of every ~200,000 mirror pages copied had a stamp above their pool's sgen; at
    // the mirror sync, ~3,400 listed pages per 20,000 syncs were of pools already synced for the submission and none of
    // a pool left untouched (g61d, g61h, 13/11/2026). Capped here, those pages go again at the next mirror sync, once
    // the shadow has them.
    gen_lock_x();
    for (int i = 0; i < n; i++) {
        PoolRec *r = a[i].r;
        if (r->smap && r->mgen > r->sgen) r->mgen = r->sgen;
    }
    plat_mutex_unlock(&gen_lock);
    // #43 (RX 6650 XT, a discrete card: mirror mode) hung after every marked command had finished
    uint32_t crumb = vk_crumb_op(cb, "mirror copies at the submission's start", (uint32_t)n, 0);
    mbarrier(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
             VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
    copy_ranges(cb, a, n, 1, &mrep.upload_bytes, &mrep.upload_copies);
    mmerge_prologue(cb, 1);   // the bases of the ranges this part writes, from the mirror just uploaded
    mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
             VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    vk_crumb_end(cb, VK_CRUMB_OP, crumb);
    mrep.prologues++;
}

// ---- verify mode
typedef struct { PoolRec *r; uint64_t off, len, dst; uint32_t mgen; } VSample;
typedef struct { uint32_t sub; int n; VkBuffer buf; VmaAllocation alloc; const uint8_t *map; VSample s[VERIFY_SAMPLES]; } VJob;
static int ver_i;
static uint64_t ver_off;

// The CPU wrote the page since the mirror's sync that mgen records: stamped later, or its write-watch bit is set.
static int page_dirty(uint64_t a, uint32_t mgen) {
    uint32_t *s = gen_slot(a, 0);
    if (s && __atomic_load_n(s, __ATOMIC_RELAXED) > mgen) return 1;
    uint64_t p[1];
    return mem_written_peek(a, 1ull << GEN_PAGE_SHIFT, p, 1) != 0;   // UINT64_MAX (not watched) counts as written
}

static void verify_cb(void *arg) {   // completion thread
    VJob *j = arg;
    static volatile int32_t logged;
    uint64_t pages = 0, skipped = 0, bad = 0;
    for (int i = 0; i < j->n; i++) {
        const VSample *s = &j->s[i];
        PoolRec *r = s->r;
        uint32_t wb = __atomic_load_n(&r->wb_sub, __ATOMIC_RELAXED);
        if (wb != j->sub && wb - j->sub < 0x80000000u) {   // a later submission wrote back into it
            skipped += s->len >> GEN_PAGE_SHIFT;
            continue;
        }
        for (uint64_t o = 0; o < s->len; o += 1ull << GEN_PAGE_SHIFT) {
            uint64_t a = r->import_lo + s->off + o;
            const uint8_t *m = j->map + s->dst + o, *g = (const uint8_t *)(uintptr_t)a;
            pages++;
            if (!memcmp(m, g, 1ull << GEN_PAGE_SHIFT)) continue;
            if (page_dirty(a, s->mgen)) { skipped++; continue; }
            bad++;
            if (plat_inc32(&logged) <= VERIFY_LOG) {
                int k = 0, e = (1 << GEN_PAGE_SHIFT) - 1;
                while (k < e && m[k] == g[k]) k++;
                while (e > k && m[e] == g[e]) e--;
                char f[160];
                flag_names(r->flags, f, sizeof f);
                rt_log("mem: verify mismatch: pool %#llx+%#llx (%s) offset %#llx: bytes %#x..%#x of the page differ, "
                       "mirror %02x guest %02x at the first (submission %u)", (unsigned long long)r->lo,
                       (unsigned long long)r->size, f, (unsigned long long)(a - r->lo), k, e, m[k], g[k], j->sub);
            }
        }
    }
    plat_add64(&v_pages, (int64_t)pages);
    plat_add64(&v_skipped, (int64_t)skipped);
    plat_add64(&v_mismatch, (int64_t)bad);
    vmaDestroyBuffer(vk_ctx()->vma, j->buf, j->alloc);
    free(j);
}

static int verify_record(VkCommandBuffer cb, uint64_t fence) {
    VJob *j = calloc(1, sizeof *j);
    if (!j) rt_fatal("vk: out of memory");
    uint64_t left = VERIFY_BYTES, dst = 0;
    plat_mutex_lock_shared(&pool_lock);
    for (int tries = 0; nm && left && j->n < VERIFY_SAMPLES && tries <= nm; tries++) {
        if (ver_i >= nm) ver_i = 0, ver_off = 0;
        PoolRec *r = mlist[ver_i];
        uint64_t size = r->import_hi - r->import_lo;
        if (ver_off >= size) { ver_i++, ver_off = 0; continue; }
        uint64_t len = size - ver_off < left ? size - ver_off : left;
        j->s[j->n++] = (VSample){r, ver_off, len, dst, r->mgen};
        dst += len, left -= len, ver_off += len;
        if (ver_off >= size) ver_i++, ver_off = 0;
    }
    plat_mutex_unlock_shared(&pool_lock);
    if (!j->n) { free(j); return 0; }
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = dst,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                                  .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT};
    VmaAllocationInfo info;
    if (vmaCreateBuffer(vk_ctx()->vma, &bi, &ai, &j->buf, &j->alloc, &info) != VK_SUCCESS) { free(j); return 0; }
    j->map = info.pMappedData;
    j->sub = msub;
    mbarrier(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
             VK_ACCESS_2_TRANSFER_READ_BIT);
    for (int i = 0; i < j->n; i++) {
        VkBufferCopy c = {j->s[i].off, j->s[i].dst, j->s[i].len};
        vkCmdCopyBuffer(cb, j->s[i].r->mbuf, j->buf, 1, &c);
    }
    mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
             VK_ACCESS_2_HOST_READ_BIT);
    vk_completion_add(fence, verify_cb, j);
    return j->n + 2;
}

int vk_mem_mirror_end(VkCommandBuffer cb, uint64_t fence) {
    if (!vk_mirror_on) return 0;
    int rec = 0, tq = nwbl ? mmerge_time_begin(cb) : -1;
    if (mm_active) rec += mmerge_end(cb, fence, &mrep.wb_bytes);   // the ranges in wbl, by bytes
    if (nwbl) {
        for (int i = 0; i < nwbl; i++) wbl[i].r->wb_sub = msub;
        mrep.wb_ranges += (uint64_t)nwbl;
        int ncopy = 0;   // the ranges not merged first
        for (int i = 0; i < nwbl; i++)
            if (!merged(wbl[i].r)) {
                MRange t = wbl[ncopy];
                wbl[ncopy++] = wbl[i], wbl[i] = t;
            }
        if (ncopy) {
            mbarrier(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                     VK_ACCESS_2_TRANSFER_READ_BIT);
            rec += copy_ranges(cb, wbl, ncopy, 0, &mrep.wb_bytes, &mrep.wb_copies) + 2;
        }
        if (reup_diag < 0) {
            const char *e = cfg_get("MKW_MIRROR_REUP");
            reup_diag = e && *e && strcmp(e, "0") != 0;
        }
        if (reup_diag) {
            while (cwbprev < nwbl) vk_mem_grow((void **)&wbprev, &cwbprev, sizeof *wbprev);
            memcpy(wbprev, wbl, (size_t)nwbl * sizeof *wbl);
            nwbprev = nwbl;
        }
        if (ncopy)
            mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_HOST_BIT | VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                     VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        nwbl = 0;
    }
    mmerge_time_end(cb, tq, fence, mm_active);
    if (mirror_verify) rec += verify_record(cb, fence);
    plat_mutex_lock(&mirror_stat_lock);
    uint64_t *d = (uint64_t *)&macc, *s = (uint64_t *)&mrep;
    for (size_t i = 0; i < sizeof macc / sizeof(uint64_t); i++) d[i] += s[i];
    plat_mutex_unlock(&mirror_stat_lock);
    memset(&mrep, 0, sizeof mrep);
    return rec;
}

// One summary line: with MKW_TRACE=perf every 60 frames, else at frames 600 and 1800.
void mirror_log(uint64_t frame) {
    static uint64_t last;
    ww_log(frame);
    if (!vk_mirror_on) return;
    plat_mutex_lock(&mirror_stat_lock);
    MirrorAcc a = macc;
    memset(&macc, 0, sizeof macc);
    plat_mutex_unlock(&mirror_stat_lock);
    double f = frame > last ? (double)(frame - last) : 1.0, M = 1048576.0;
    last = frame;
    uint64_t fc = (uint64_t)plat_xchg64(&m_flush_calls, 0), fb = (uint64_t)plat_xchg64(&m_flush_bytes, 0);
    char ver[160] = "";
    if (mirror_verify)
        snprintf(ver, sizeof ver, "; verify: pages compared %lld, skipped %lld (written since), mismatches %lld",
                 (long long)plat_xchg64(&v_pages, 0), (long long)plat_xchg64(&v_skipped, 0),
                 (long long)plat_xchg64(&v_mismatch, 0));
    char mm[384];
    mmerge_log(mm, sizeof mm, f);
    char mf[192];   // where the live and gone mirrors were made (MKW_MIRROR_FREE)
    snprintf(mf, sizeof mf, "; mirrors made in VMA's free space %lld (%.1f MiB), the texture pool's %lld (%.1f MiB), "
             "new blocks %lld (%.1f MiB)", (long long)m_made_n[MF_VMA], m_made_bytes[MF_VMA] / M,
             (long long)m_made_n[MF_TEXPOOL], m_made_bytes[MF_TEXPOOL] / M, (long long)m_made_n[MF_NEW],
             m_made_bytes[MF_NEW] / M);
    rt_log("mem: mirror frame %llu: pools %lld, %.1f MiB device-local; stay imported: budget %lld (%.1f MiB), untracked "
           "%lld, overlapping %lld, failed %lld; per frame: submits %.2f, syncs %.1f, upload %.3f MiB in %.1f ranges, "
           "first use %.2f pools %.3f MiB, write-back %.3f MiB in %.1f ranges, flush calls %.1f (%.3f MiB), queries "
           "%.1f pre-snap (%.1f MiB) + %.1f sync, prologues %.2f, tracking cpu %.3f ms (pre-snap %.3f, syncs %.3f)%s%s%s"
           "; GPU-written kept %.3f MiB%s%.3f MiB uploaded again after only the GPU wrote them (MKW_MIRROR_REUP)",
           (unsigned long long)frame, (long long)m_live_n, m_live_bytes / M, (long long)m_refused_n[MR_BUDGET],
           m_refused_bytes[MR_BUDGET] / M, (long long)m_refused_n[MR_UNTRACKED], (long long)m_refused_n[MR_OVERLAP],
           (long long)m_refused_n[MR_ALLOC], a.subs / f, a.syncs / f, a.upload_bytes / f / M, a.upload_copies / f,
           a.first_n / f, a.first_bytes / f / M, a.wb_bytes / f / M, a.wb_copies / f, fc / f, fb / f / M,
           a.presnap_queries / f, a.presnap_bytes / f / M, a.sync_queries / f, a.prologues / f, qpc_ms(a.presnap_t + a.sync_t) / f,
           qpc_ms(a.presnap_t) / f, qpc_ms(a.sync_t) / f, ver, mm, mf, a.gpu_kept_bytes / f / M, reup_diag > 0 ? "; " : "",
           a.reup_bytes / f / M);
}

