// Memory priorities (MKW_VK_MEM_PRIORITY: 0 off, 1 on, ab). When a card's VRAM is full, the driver and Windows keep in
// VRAM the allocations that matter most and move the others to system memory, where the GPU reads them over PCIe. A
// priority (VK_EXT_memory_priority) says which matter; pageable memory (VK_EXT_pageable_device_local_memory) lets it
// change while the game runs. A priority holds for a whole VkDeviceMemory, so it only means something for a block
// whose contents are of one kind:
// - the render target reserve's blocks, and a target too large for them in memory of its own: 0.9;
// - the texture pool's blocks: 0.5 while one of its textures was used lately or it holds a mirror, 0.2 when neither;
// - VMA's shared blocks (mirrors, sparse tile slots, textures outside the pool, buffers, mixed together) stay at the
//   Vulkan default 0.5: lowering one for its cold textures would push the hot mirrors and tiles beside them out too
//   (vc-1080-3, 02/12/2026: the 4 terrain arrays held 1 678 MiB of tile slots in those blocks).
// Never 0.0, which VMA gives a dedicated allocation or a pool that asks for none (vk_device.c turns it into 0.5).
// Why on by default: without them NVIDIA's driver on Windows moves into VRAM, as soon as it can, what VMA put in a
// system-memory type (texture blocks, tile slots), so a full card is over-committed and Windows demotes blocks of its
// own choosing; when it takes the render targets' the race falls. On this PC as a 3.5 GB card (MKW_VRAM_SIM=3584) at
// 1080p the process held 1.5-2.6 GB of VRAM past VMA's blocks, and two races with the same placement in VMA ran at
// 0.93x and 0.47x (d-def-a/b, 03/12/2026). With them on it holds VMA's blocks and ~0.5 GB, and the placement is VMA's:
// the slowdowns left were render targets in system memory (vk_tex_image.c's reserve takes them first). An earlier note
// here credited MKW_VK_RT_RESERVE=512 with 2 races of 2 at 30 fps (qr-rt512-1080-a/b, 01/12/2026): neither run had a
// reserve ("no pool in memory type 1"), so they were the lucky side of that choice.
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "vk.h"
#include "platform/platform.h"

// The default when MKW_VK_MEM_PRIORITY is unset or not understood.
#define PRIO_DEFAULT VK_MEM_PRIO_ON

int vk_mem_prio_parse(const char *v, int has_priority, int has_pageable) {
    int m = PRIO_DEFAULT;
    if (v && *v) {
        if (!strcmp(v, "0")) m = VK_MEM_PRIO_OFF;
        else if (!strcmp(v, "1")) m = VK_MEM_PRIO_ON;
        else if (!strcmp(v, "ab")) m = VK_MEM_PRIO_AB;
        else rt_log("vk: MKW_VK_MEM_PRIORITY=%s is not 0, 1 or ab: default used", v);
    }
    if (!has_priority) return VK_MEM_PRIO_OFF;
    if (m == VK_MEM_PRIO_AB && !has_pageable) {
        // The priorities are set once, at allocation, without pageable memory: no side can change them later.
        rt_log("vk: MKW_VK_MEM_PRIORITY=ab needs VK_EXT_pageable_device_local_memory: on instead");
        m = VK_MEM_PRIO_ON;
    }
    return m;
}

// Read once the device exists (its extensions decide what the switch can do); OFF before, without caching that.
int vk_mem_prio_mode(void) {
    static int mode = -1;
    int m = __atomic_load_n(&mode, __ATOMIC_ACQUIRE);
    if (m >= 0) return m;
    VkCtx *c = vk_ctx();
    if (!c || !c->device) return VK_MEM_PRIO_OFF;
    m = vk_mem_prio_parse(cfg_get("MKW_VK_MEM_PRIORITY"), c->has_memory_priority, c->has_pageable);
    int expect = -1;
    if (!__atomic_compare_exchange_n(&mode, &expect, m, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) m = expect;
    return m;
}

float vk_mem_prio_block(int place, int hot, int on) {
    if (place == TEX_PLACE_RT) return on ? 0.9f : 0.5f;
    if (place == TEX_PLACE_POOL && !hot) return on ? 0.2f : 0.5f;
    return 0.5f;
}

// ---- the thread (pageable memory only): every 5 s, each block of the reserve and of the texture pool gets the priority
// of what it holds now, through vkSetDeviceMemoryPriorityEXT, called only when that changed.
// - cold: no texture of the block, released ones aside, was looked up in the last 4096 submissions. vc-1080-3 made 4
//   a frame (submit_epoch 12095 at frame 3000, 38495 at frame 9600), so 17-34 s at 60-30 fps.
// - MKW_VK_MEM_PRIORITY=ab: side B of rt_ab() is on (as vk_pstate.c and vk_framegen.c); side A puts every block at 0.5.
// - MKW_VK_MEM_PRIORITY_DRY=1: the same rounds and log, without the calls (how many texture pool blocks go cold).
// The work is the block walk under tex_lock (vk_texture_mem_blocks), on a thread of its own, off the game and replay
// threads. A block freed and another made with the same handle between two rounds may keep its creation priority until
// its class changes: the table is rebuilt from each round's walk, so a stale entry lives one round at most.
#define COLD_SUBMITS 4096
typedef struct { VkDeviceMemory mem; float prio; } Applied;
static struct {
    PlatMutex lock;
    PlatCond cv;
    PlatThread *thr;
    int stop, dry;                     // lock
    uint32_t period_ms;                // lock
    uint64_t rounds, calls;            // atomics: since start
    Applied *tab, *tab2;               // the thread's own: what each block was set to, last round and this one
    uint32_t n_tab;                    // slots of both, a power of two
} P = {.lock = PLAT_MUTEX_INIT, .cv = PLAT_COND_INIT};

typedef struct {
    int on, dry;
    uint32_t n[3], calls;              // blocks: of the reserve, of the pool used, of the pool cold
    uint64_t bytes[3];
} Round;

static uint32_t slot_of(const Applied *t, uint32_t n, VkDeviceMemory mem) {
    uint32_t h = (uint32_t)(((uint64_t)(uintptr_t)mem * 0x9e3779b97f4a7c15ull) >> 32) & (n - 1);
    while (t[h].mem && t[h].mem != mem) h = (h + 1) & (n - 1);
    return h;
}

// Texture pool blocks that hold a mirror (vk_mem_mirror.c, MKW_MIRROR_FREE), with how many: the walk sees only
// textures, so a block of cold textures and hot mirrors went to 0.2, and one of mirrors alone was not walked and kept
// what it had. A held block is used; a hold goes before its buffer is freed, so a held block is allocated. hold_lock is
// taken last (in apply, under tex_lock) and nothing is taken under it.
typedef struct { VkDeviceMemory mem; uint32_t n; } Held;
static PlatMutex hold_lock = PLAT_MUTEX_INIT;
static Held *held;              // hold_lock; distinct blocks, a handful (the pool's)
static uint32_t n_held, cap_held;

void vk_mem_prio_hold(VkDeviceMemory mem, int add) {
    plat_mutex_lock(&hold_lock);
    uint32_t i = 0;
    while (i < n_held && held[i].mem != mem) i++;
    if (add) {
        if (i == n_held) {
            if (n_held == cap_held) {
                cap_held = cap_held ? cap_held * 2 : 16;
                if (!(held = realloc(held, sizeof *held * cap_held))) rt_fatal("vk: out of memory for the held blocks");
            }
            held[n_held++] = (Held){mem, 0};
        }
        held[i].n++;
    } else if (i < n_held && !--held[i].n) held[i] = held[--n_held];
    plat_mutex_unlock(&hold_lock);
}

static int is_held(VkDeviceMemory mem) {   // hold_lock held
    for (uint32_t i = 0; i < n_held; i++)
        if (held[i].mem == mem) return 1;
    return 0;
}

// Under tex_lock (vk_texture_mem_blocks): every b[i].mem is allocated while this runs, and every held block too.
static void apply(VkMemBlock *b, uint32_t n, void *arg) {
    Round *r = arg;
    VkCtx *c = vk_ctx();
    plat_mutex_lock(&hold_lock);
    uint32_t most = n + n_held;   // blocks this round: the walked ones and the held ones, walked or not
    if (2 * most > P.n_tab) {   // both tables at most half full; the old one's entries are found again by the lookup
        uint32_t n2 = P.n_tab ? P.n_tab : 256;
        while (2 * most > n2) n2 *= 2;
        Applied *t1 = calloc(n2, sizeof *t1), *t2 = calloc(n2, sizeof *t2);
        if (!t1 || !t2) rt_fatal("vk: out of memory for the memory priority table");
        for (uint32_t j = 0; j < P.n_tab; j++)
            if (P.tab[j].mem) t1[slot_of(t1, n2, P.tab[j].mem)] = P.tab[j];
        free(P.tab), free(P.tab2);
        P.tab = t1, P.tab2 = t2, P.n_tab = n2;
    }
    if (!P.n_tab) {
        plat_mutex_unlock(&hold_lock);
        return;
    }
    memset(P.tab2, 0, sizeof *P.tab2 * P.n_tab);
    for (uint32_t i = 0; i < n + n_held; i++) {
        // the walked blocks, then the held ones it did not walk (a texture pool block of mirrors alone)
        VkMemBlock hb = {.place = TEX_PLACE_POOL, .hot = 1};
        const VkMemBlock *e = &b[i];
        if (i >= n) {
            hb.mem = held[i - n].mem;
            if (P.tab2[slot_of(P.tab2, P.n_tab, hb.mem)].mem) continue;   // walked already
            e = &hb;
        }
        int hot = e->hot || (e->place == TEX_PLACE_POOL && is_held(e->mem));
        int cls = e->place == TEX_PLACE_RT ? 0 : hot ? 1 : 2;
        r->n[cls]++, r->bytes[cls] += e->bytes;
        float want = vk_mem_prio_block(e->place, hot, r->on);
        const Applied *had = &P.tab[slot_of(P.tab, P.n_tab, e->mem)];
        if (!had->mem || had->prio != want) {
            if (!r->dry) c->set_memory_priority(c->device, e->mem, want);
            r->calls++;
        }
        P.tab2[slot_of(P.tab2, P.n_tab, e->mem)] = (Applied){e->mem, want};
    }
    plat_mutex_unlock(&hold_lock);
    Applied *t = P.tab;   // this round's table is the next round's past; blocks not walked are gone from it
    P.tab = P.tab2, P.tab2 = t;
}

static void prio_main(void *arg) {
    (void)arg;
    plat_thread_background();   // off the frame's fast cores (MKW_FAST_CORES)
    uint64_t last_log = plat_now_ns();
    plat_mutex_lock(&P.lock);
    while (!P.stop) {
        plat_cond_wait_ms(&P.cv, &P.lock, P.period_ms);
        if (P.stop) break;
        Round r = {.dry = P.dry};
        plat_mutex_unlock(&P.lock);
        int mode = vk_mem_prio_mode(), ab = mode == VK_MEM_PRIO_AB;
        r.on = mode == VK_MEM_PRIO_ON || (ab && rt_ab());
        uint64_t t0 = plat_now_ns();
        vk_texture_mem_blocks(apply, &r, COLD_SUBMITS);
        uint64_t t1 = plat_now_ns();
        __atomic_add_fetch(&P.rounds, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&P.calls, r.calls, __ATOMIC_RELAXED);
        if (r.calls || t1 - last_log >= 60000000000ull) {
            rt_log("mem: prio: reserve %u blocks %.0f MiB, texture pool used %u %.0f MiB, cold %u %.0f MiB; %u %s; walk "
                   "%.2f ms (tex_lock wait included)%s",
                   r.n[0], r.bytes[0] / 1048576.0, r.n[1], r.bytes[1] / 1048576.0, r.n[2], r.bytes[2] / 1048576.0,
                   r.calls, r.dry ? "would change (MKW_VK_MEM_PRIORITY_DRY)" : "changed", (t1 - t0) / 1e6,
                   ab ? (r.on ? ", A/B side B (on)" : ", A/B side A (all 0.5)") : "");
            last_log = t1;
        }
        plat_mutex_lock(&P.lock);
    }
    plat_mutex_unlock(&P.lock);
}

void vk_mem_prio_start_ms(uint32_t ms) {
    VkCtx *c = vk_ctx();
    if (!c || !c->set_memory_priority || vk_mem_prio_mode() == VK_MEM_PRIO_OFF) return;
    plat_mutex_lock(&P.lock);
    if (!P.thr) {
        const char *d = cfg_get("MKW_VK_MEM_PRIORITY_DRY");
        P.stop = 0, P.dry = d && *d && strcmp(d, "0"), P.period_ms = ms ? ms : 5000;
        if ((P.thr = plat_thread_new(prio_main, NULL, "vk mem prio")))
            rt_log("vk: memory priorities: a thread every %u ms sets them as textures are used%s", P.period_ms,
                   P.dry ? " (MKW_VK_MEM_PRIORITY_DRY: counted, not set)" : "");
        else rt_log("vk: memory priorities: no thread, they stay as allocated");
    }
    plat_mutex_unlock(&P.lock);
}

void vk_mem_prio_start(void) { vk_mem_prio_start_ms(5000); }

// Before the textures go (vk_mem_shutdown): the walk must not outlive them.
void vk_mem_prio_stop(void) {
    plat_mutex_lock(&P.lock);
    PlatThread *t = P.thr;
    P.thr = NULL, P.stop = 1;
    plat_cond_broadcast(&P.cv);
    plat_mutex_unlock(&P.lock);
    if (t) plat_thread_join(t);
}

void vk_mem_prio_counts(uint64_t *rounds, uint64_t *calls) {
    *rounds = __atomic_load_n(&P.rounds, __ATOMIC_RELAXED);
    *calls = __atomic_load_n(&P.calls, __ATOMIC_RELAXED);
}

// A discrete GPU's reserve has no cap unless MKW_VK_RT_RESERVE sets one: every render target of a GPU-only pool then
// gets a block of the reserve, and none spills into the shared blocks. Past the part taken at start
// (vk_rt_reserve_min_blocks) its blocks are made as targets ask (vk_tex_image.c rt_pool). An integrated GPU makes its
// whole reserve at its first target and has no cap past it (VMA's maxBlockCount 0), as before.
size_t vk_rt_reserve_max_blocks(int discrete, int set_by_user, int blocks) {
    return discrete && set_by_user && blocks > 0 ? (size_t)blocks : 0;
}

// The blocks taken first, before the textures fill the card. A discrete GPU takes them at start, before the texture
// pool's blocks: the part its resolution's targets need (early_blocks, vk_default_rt_early_mib; 0: none, all made as
// targets ask), or the whole size MKW_VK_RT_RESERVE sets (players with 4 GB were told 512 in #481; taken only at the
// first target it found no room there and was never made, 01/12/2026). An integrated GPU takes its whole reserve at
// its first target, as before.
size_t vk_rt_reserve_min_blocks(int discrete, int set_by_user, int blocks, int early_blocks) {
    if (!discrete || set_by_user) return blocks > 0 ? (size_t)blocks : 0;
    return early_blocks > 0 ? (size_t)early_blocks : 0;
}
