// NVN front end, first slice: device, queue, memory pool, buffer, sync and
// event objects. Ported from MacNativeGames games/totk/third_party/d2r_gfx/gfx/nvn/hle_nvn.c @ b75be8cf (MIT,
// Copyright (c) 2026 jhaizhou; origin d2r-mobile), lines 137-253, 534-645 and 1975-2001; Metal, mach, the translation
// thread and Apple diagnostics dropped. Calls that reached Metal go to gfx_backend() (gfx.h). nvnQueuePresentTexture
// belongs to the window slice; nvnDeviceGetProcAddress lives in nvn_procs.c.
//
// Objects are stored in place in the NVN object memory the game provides (nvn_obj.h); every argument is read from the
// AAPCS64 registers (host.h arg_x / arg_p) and every result returned with ret_x.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "host.h"
#include "nvn_api.h"
#include "prof.h"
#include "nvn_pool_index.h"
#include "platform/platform.h"
#include "version.h"

#define DEV_MAGIC MAGIC('D', 'E', 'V', 0)
#define QUEUE_MAGIC MAGIC('Q', 'U', 'E', 'U')
#define BUF_MAGIC MAGIC('B', 'U', 'F', 0)
#define SYNC_MAGIC MAGIC('S', 'Y', 'N', 'C')
#define EVENT_MAGIC MAGIC('E', 'V', 'N', 'T')

// ---------- shared helpers (nvn_api.h)
// The call count goes to the shared counter 1024 at a time: the main thread and the job workers all record command
// buffers, and one locked add per call kept the counter's cache line moving between their cores (0.8k samples a
// fight). The count lags by at most 1023 calls per thread.
void nvn_called(uint8_t *seen, const char *name) {
    static _Thread_local uint32_t calls;
    if (++calls == 1024) {
        __atomic_fetch_add(&gfx_counters.nvn_calls, calls, __ATOMIC_RELAXED);
        calls = 0;
    }
    if (__atomic_load_n(seen, __ATOMIC_RELAXED) || __atomic_exchange_n(seen, 1, __ATOMIC_RELAXED)) return;
    uint64_t n = __atomic_add_fetch(&gfx_counters.nvn_distinct, 1, __ATOMIC_RELAXED);
    NVN_LOG("first call %llu: %s", (unsigned long long)n, name);
}

uint64_t nvn_new_serial(void) {
    static uint64_t n;
    return __atomic_add_fetch(&n, 1, __ATOMIC_RELAXED);
}

static uint64_t last_fence;
uint64_t nvn_fence_last(void) { return __atomic_load_n(&last_fence, __ATOMIC_ACQUIRE); }

static int depth_minus_w;
int nvn_depth_minus_w(void) { return __atomic_load_n(&depth_minus_w, __ATOMIC_RELAXED); }
void nvn_depth_minus_w_set(int on) { __atomic_store_n(&depth_minus_w, on, __ATOMIC_RELAXED); }

void nvn_guest_written(uint64_t addr, uint64_t size) {
    if (size) gfx_backend()->guest_written(addr, size);
}

// memcpy of pool storage the GPU rendered into must copy what the GPU wrote: TotK moves its generated grass maps
// between pools with memcpy. Copies below 1 KiB skip the check; the copy itself is memmove, as overlapping
// arguments are undefined for memcpy anyway.
static void ov_memcpy(Cpu *c) {
    uint64_t dst = arg_x(c, 0), src = arg_x(c, 1), n = arg_x(c, 2);
    if (n >= 1024) gfx_backend()->guest_read(src, n);
    memmove((void *)(uintptr_t)dst, (const void *)(uintptr_t)src, n);
    ret_x(c, dst);
}
HOST_OVERRIDE("memcpy", ov_memcpy);

__attribute__((weak)) void nvn_submit_prepare(const uint64_t *handles, int n) { (void)handles, (void)n; }
__attribute__((weak)) void nvn_event_cpu_signal(volatile uint32_t *val) { (void)val; }
__attribute__((weak)) void nvn_submit_prepare_async(const uint64_t *handles, uint64_t *out, int n) {
    memcpy(out, handles, sizeof *out * (size_t)n);
}
__attribute__((weak)) int gfx_replay_async(void) { return 0; }
__attribute__((weak)) uint64_t gfx_replayed_submits(void) { return nvn_submit_count(); }

// ---------- pools: GPU window (section 3.1) and the address index
static PlatMutex pool_lock = PLAT_MUTEX_INIT;   // guards gva and index
typedef struct { uint64_t lo, hi; } Span;
enum { GVA_MAX = 1024 };
static Span gva[GVA_MAX];   // ranges handed out in the GPU window, sorted by lo
static int ngva;
static pidx pool_index;

// First fit in [RT_GPU_VA_BASE, +RT_GPU_VA_SIZE); size is a multiple of 64 KiB, so every range stays 64 KiB aligned.
static uint64_t gva_alloc(uint64_t size) {
    plat_mutex_lock(&pool_lock);
    uint64_t at = RT_GPU_VA_BASE, r = 0;
    int i = 0;
    for (; i < ngva && gva[i].lo - at < size; i++) at = gva[i].hi;
    if (ngva < GVA_MAX && size <= RT_GPU_VA_BASE + RT_GPU_VA_SIZE - at) {
        memmove(gva + i + 1, gva + i, (size_t)(ngva - i) * sizeof *gva);
        gva[i] = (Span){at, at + size};
        ngva++;
        r = at;
    }
    plat_mutex_unlock(&pool_lock);
    return r;
}

static void gva_free(uint64_t lo) {
    plat_mutex_lock(&pool_lock);
    for (int i = 0; i < ngva; i++)
        if (gva[i].lo == lo) {
            memmove(gva + i, gva + i + 1, (size_t)(ngva - i - 1) * sizeof *gva);
            ngva--;
            break;
        }
    plat_mutex_unlock(&pool_lock);
}

static void index_add(const pool_t *o) {
    uintptr_t lo = (uintptr_t)o->mem;
    pidx_ent e = {.lo = lo, .hi = lo + o->size, .base = lo, .gpu = lo, .key = o};
    plat_mutex_lock(&pool_lock);
    pidx_remove(&pool_index, o, NULL);   // a pool object initialized again without Finalize
    int ok = pidx_insert(&pool_index, &e);
    plat_mutex_unlock(&pool_lock);
    if (!ok) rt_fatal("nvn: out of memory for the pool index");
}

static void index_del(const pool_t *o) {
    plat_mutex_lock(&pool_lock);
    pidx_remove(&pool_index, o, NULL);
    plat_mutex_unlock(&pool_lock);
}

const pool_t *nvn_pool_find(uint64_t addr, uint64_t len) {
    plat_mutex_lock_shared(&pool_lock);
    const pidx_ent *e = pidx_find(&pool_index, (uintptr_t)addr, len);
    const pool_t *p = e ? e->key : NULL;
    plat_mutex_unlock_shared(&pool_lock);
    return p;
}

// Physical and virtual pools (MacNativeGames mkw_vpool.c checks). A CPU-invisible one gets a GPU window range.
// A CPU-visible physical pool (1.4.3: flags 0x18c, GPU_NO_ACCESS) keeps the game's storage for the CPU; the back end
// gives it device memory as any physical pool (vk_memory.c vk_pool_init), which the GPU reaches through virtual pools.
static int pool_place(pool_t *o) {
    int phys = (o->flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL) != 0, virt = (o->flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL) != 0;
    if (!phys && !virt) return 1;
    const char *kind = phys ? "physical" : "virtual";
    if (phys && virt) { rt_log("nvn: pool flags %#x are both PHYSICAL and VIRTUAL", o->flags); return 0; }
    if (!o->size || o->size % NVN_VPOOL_PAGE) {
        rt_log("nvn: %s pool size %#llx is not a multiple of 64 KiB", kind, (unsigned long long)o->size);
        return 0;
    }
    if (virt && o->mem) { rt_log("nvn: virtual pool given storage %p", (void *)o->mem); return 0; }
    if (phys && !o->mem) { rt_log("nvn: physical pool without storage"); return 0; }
    if (!(o->flags & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS)) {
        if (virt) {
            rt_log("nvn: CPU-visible virtual pool (flags %#x, size %#llx) refused", o->flags, (unsigned long long)o->size);
            return 0;
        }
        rt_log("nvn: CPU-visible physical pool %p (flags %#x, size %#llx) keeps the game's storage", (void *)o->mem,
               o->flags, (unsigned long long)o->size);
        return 1;
    }
    uint64_t a = gva_alloc(o->size);
    if (!a) {
        rt_log("nvn: GPU address window full, %s pool of %#llx bytes refused", kind, (unsigned long long)o->size);
        return 0;
    }
    o->mem = (uint8_t *)(uintptr_t)a;
    o->span = o->size;
    return 1;
}

static int pool_gpu_visible(const pool_t *o) { return !(o->flags & NVN_MEMORY_POOL_FLAGS_GPU_NO_ACCESS); }

// ---------- Device
// NVN2 values of the driver of each game version (tools/gpu/gen_nvn2_devinfo.py): 1.0.0 requires API 231.16, 1.8.0's
// sdk answers 231.39 and larger limits (0x7f, 0x82, 0x98). The Tegra X1 table of NVN1 (55.15) stays in git history.
static const int devinfo_100[] = {
#include "nvn2_devinfo.inc"
};
static const int devinfo_180[] = {
#include "nvn2_devinfo_180.inc"
};

// void nvnDeviceBuilderSetDefaults(NVNdeviceBuilder *b)
NVN_API(nvnDeviceBuilderSetDefaults) { memset(arg_p(c, 0), 0, sizeof(dev_builder_t)); }
// void nvnDeviceBuilderSetFlags(NVNdeviceBuilder *b, int flags)
NVN_API(nvnDeviceBuilderSetFlags) { ((dev_builder_t *)arg_p(c, 0))->flags = (uint32_t)arg_x(c, 1); }
// NVNboolean nvnDeviceInitialize(NVNdevice *d, const NVNdeviceBuilder *b)
NVN_API(nvnDeviceInitialize) {
    dev_t_ *o = arg_p(c, 0);
    const dev_builder_t *b = arg_p(c, 1);
    memset(o, 0, sizeof *o);
    o->magic = DEV_MAGIC;
    o->flags = b->flags;
    NVN_LOG("DeviceInitialize %p flags %#x, back end %s", (void *)o, o->flags, gfx_backend()->name);
    ret_x(c, 1);
}
// void nvnDeviceFinalize(NVNdevice *d)
NVN_API(nvnDeviceFinalize) { ((dev_t_ *)arg_p(c, 0))->magic = 0; }
// void nvnDeviceGetInteger(const NVNdevice *d, NVNdeviceInfo what, int *out)
NVN_API(nvnDeviceGetInteger) {
    unsigned w = (unsigned)arg_x(c, 1);
    int *out = arg_p(c, 2);
    int v180 = rt_version()->number >= 180;
    const int *devinfo = v180 ? devinfo_180 : devinfo_100;
    unsigned n = v180 ? sizeof devinfo_180 / sizeof *devinfo_180 : sizeof devinfo_100 / sizeof *devinfo_100;
    if (w >= n) rt_fatal("nvn: unsupported NVN device property %#x", w);
    *out = devinfo[w];
    // each property once: the game asks 0x4 and 0x36 thousands of times a frame, and with MKW_TRACE=gfx those lines
    // (488 627 of them) filled a player's 64 MiB log in 5 minutes (#961)
    static uint8_t logged[256];
    if (w >= 256 || !__atomic_exchange_n(&logged[w], 1, __ATOMIC_RELAXED)) NVN_LOG("DeviceGetInteger %#x -> %d", w, *out);
}
// NVNboolean nvnDeviceRegisterFastClearColor{,i,ui}(NVNdevice *d, const T *color, NVNformat format), ...Depth(d, float):
// fast-clear registration is an optimisation hint; "not registered" keeps the normal clear path.
NVN_API(nvnDeviceRegisterFastClearColor) { ret_x(c, 0); }
NVN_API(nvnDeviceRegisterFastClearColori) { ret_x(c, 0); }
NVN_API(nvnDeviceRegisterFastClearColorui) { ret_x(c, 0); }
NVN_API(nvnDeviceRegisterFastClearDepth) { ret_x(c, 0); }
// NVNimageHandle nvnDeviceGetImageHandle(const NVNdevice *d, int id)
NVN_API(nvnDeviceGetImageHandle) { ret_x(c, (uint64_t)(int64_t)(int)arg_x(c, 1)); }
// NVNtextureHandle nvnDeviceGetTextureHandle(const NVNdevice *d, int texture_id, int sampler_id):
// texture id (20 bits) | sampler id << 20, the encoding the replay decodes (NVN_HANDLE_TEX / NVN_HANDLE_SAMP)
NVN_API(nvnDeviceGetTextureHandle) {
    int tid = (int)arg_x(c, 1), sid = (int)arg_x(c, 2);
    if (tid < 0 || tid >= (1 << 20) || sid < 0 || sid >= (1 << 12)) rt_fatal("nvn: texture handle ids out of range %d/%d", tid, sid);
    ret_x(c, (uint64_t)tid | (uint64_t)sid << 20);
}
// NVNtextureHandle nvnDeviceGetTexelFetchHandle(const NVNdevice *d, int texture_id)
NVN_API(nvnDeviceGetTexelFetchHandle) {
    int tid = (int)arg_x(c, 1);
    if (tid < 0 || tid >= (1 << 20)) rt_fatal("nvn: texel fetch id out of range %d", tid);
    ret_x(c, (uint64_t)tid);
}
// NVNseparateTextureHandle / NVNseparateSamplerHandle nvnDeviceGetSeparate{Texture,Sampler}Handle(const NVNdevice *d,
// int id): the descriptor index; a sampler index sits at bit 20 as in combined handles. One-word structs return in x0.
NVN_API(nvnDeviceGetSeparateTextureHandle) { ret_x(c, (uint64_t)(int64_t)(int)arg_x(c, 1)); }
NVN_API(nvnDeviceGetSeparateSamplerHandle) { ret_x(c, (uint64_t)(int64_t)(int)arg_x(c, 1) << 20); }
// void nvnDeviceInstallDebugCallback(NVNdevice *d, PFNNVNDEBUGCALLBACKPROC cb, void *data, NVNboolean enable)
NVN_API(nvnDeviceInstallDebugCallback) {
    dev_t_ *o = arg_p(c, 0);
    o->dbg_cb = nvn_arg_bool(c, 3) ? arg_p(c, 1) : NULL;
    o->dbg_data = arg_p(c, 2);
}
// void nvnDeviceSetWindowOriginMode(NVNdevice *d, NVNwindowOriginMode mode)
NVN_API(nvnDeviceSetWindowOriginMode) {
    uint32_t m = (uint32_t)arg_x(c, 1);
    ((dev_t_ *)arg_p(c, 0))->origin = m;
    NVN_LOG("window origin %s", m ? "upper left (as D3D and Vulkan)" : "lower left (GL)");
}
// void nvnDeviceSetDepthMode(NVNdevice *d, NVNdepthMode mode)
NVN_API(nvnDeviceSetDepthMode) {
    uint32_t m = (uint32_t)arg_x(c, 1);
    ((dev_t_ *)arg_p(c, 0))->depth_mode = m;
    __atomic_store_n(&depth_minus_w, m == NVN_DEPTH_MODE_NEAR_IS_MINUS_W, __ATOMIC_RELAXED);
    NVN_LOG("depth mode %s", m ? "near is 0 (as D3D and Vulkan)" : "near is -w (GL): vertex shaders map z to (z+w)/2");
}
// void nvnDeviceFinalizeCommandHandle(NVNdevice *d, NVNcommandHandle h)
NVN_API(nvnDeviceFinalizeCommandHandle) { (void)c; }

// ---------- Memory pools
// void nvnMemoryPoolBuilderSetDefaults(NVNmemoryPoolBuilder *b)
NVN_API(nvnMemoryPoolBuilderSetDefaults) { memset(arg_p(c, 0), 0, sizeof(pool_builder_t)); }
// void nvnMemoryPoolBuilderSetDevice(NVNmemoryPoolBuilder *b, NVNdevice *d)
NVN_API(nvnMemoryPoolBuilderSetDevice) { ((pool_builder_t *)arg_p(c, 0))->dev = arg_p(c, 1); }
// void nvnMemoryPoolBuilderSetStorage(NVNmemoryPoolBuilder *b, void *memory, size_t size)
NVN_API(nvnMemoryPoolBuilderSetStorage) {
    pool_builder_t *b = arg_p(c, 0);
    b->mem = arg_p(c, 1);
    b->size = arg_x(c, 2);
}
// void nvnMemoryPoolBuilderSetFlags(NVNmemoryPoolBuilder *b, int flags)
NVN_API(nvnMemoryPoolBuilderSetFlags) { ((pool_builder_t *)arg_p(c, 0))->flags = (uint32_t)arg_x(c, 1); }
// Storage for a GPU-only pool the game gives none (#213): at 21:9 and 2160 lines the output targets' pool (0x7d82000
// bytes, flags 0x21) no longer fits the game's heap, its allocation returns NULL and the game initializes the pool
// with it; every target in it was then left without an image and the screen black. Its CPU never reads such a pool,
// so where the storage comes from does not matter to the game. Kept for the next one when the pool is finalized:
// plat_mem_alloc never frees.
static struct { void *mem; uint64_t size; int used; } own_storage[4];

static void *own_storage_take(uint64_t size) {
    void *m = NULL;
    plat_mutex_lock(&pool_lock);
    for (int i = 0; i < 4 && !m; i++)
        if (own_storage[i].mem && !own_storage[i].used && own_storage[i].size >= size)
            own_storage[i].used = 1, m = own_storage[i].mem;
    for (int i = 0; i < 4 && !m; i++)
        if (!own_storage[i].mem && (m = plat_mem_alloc((size_t)size)))
            own_storage[i].mem = m, own_storage[i].size = size, own_storage[i].used = 1,
            plat_mem_name(m, (size_t)size, "mkw nvn own storage");
    plat_mutex_unlock(&pool_lock);
    return m;
}

static void own_storage_give_back(const void *mem) {
    plat_mutex_lock(&pool_lock);
    for (int i = 0; i < 4; i++)
        if (own_storage[i].mem == mem) own_storage[i].used = 0;
    plat_mutex_unlock(&pool_lock);
}

// MKW_MEM_POOL_LABELS=1 (diagnosis): the game's storage of each pool is labelled with its flags ("[anon:mkw pool
// 0x24]") while the pool lives, so tools/run/memwatch.py tells how much of the game's resident memory each kind of
// pool holds (CPU_NO_ACCESS storage the game never touches, data the GPU already has a copy of). A CPU_NO_ACCESS
// pool's storage in RAM is logged when it is set up and when it goes: in RAM at setup, the game had used that memory
// before; gained in between, something touched it while the pool lived. Off by default: a label takes the process's
// map lock, thousands of times while a course loads.
static void pool_label(const pool_t *o, int live) {
    static int on = -1;
    if (on < 0) {
        const char *e = cfg_get("MKW_MEM_POOL_LABELS");
        on = e && *e && *e != '0';
    }
    if (!on || !o->game_mem || ((uintptr_t)o->game_mem & 0xfff)) return;
    char name[40];
    snprintf(name, sizeof name, live ? "mkw pool %#x" : "mkw guest pool freed", o->flags);
    plat_mem_name(o->game_mem, (size_t)o->size, name);
    if (!(o->flags & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS)) return;
    // At setup, how many of those pages hold only zeros: dropping those loses nothing.
    static const uint8_t zero[4096];
    int64_t zeros = 0;
    for (uint64_t off = 0; live && off + 4096 <= o->size; off += 4096)
        if (plat_mem_resident(o->game_mem + off, 4096) == 4096 && !memcmp(o->game_mem + off, zero, 4096)) zeros += 4;
    rt_log("mem: pool %p+%#llx flags %#x %s: %lld KiB of its storage in RAM, %lld KiB of it zeros", (void *)o->game_mem,
           (unsigned long long)o->size, o->flags, live ? "set up" : "finalized",
           (long long)plat_mem_resident(o->game_mem, (size_t)o->size) / 1024, (long long)zeros);
}

// NVNboolean nvnMemoryPoolInitialize(NVNmemoryPool *p, const NVNmemoryPoolBuilder *b)
// Pool setup imports, mirrors and maps memory in the back end (the driver, VirtualAlloc): up to 20 ms on the game's
// loader threads, which held a virtual core through it while job workers waited (MKW_CORE_DIAG). The thread gives
// the core up, as for any blocking host call.
static void pool_finalize(pool_t *o);
// Pools initialized again while still live (no Finalize in between), and their bytes: the back end's record of the old
// one, with its GPU copy, had no owner left and stayed for the rest of the session.
static int64_t reinit_n, reinit_bytes;

void nvn_pool_reinit_stats(int64_t *n, int64_t *bytes) {
    *n = __atomic_load_n(&reinit_n, __ATOMIC_RELAXED);
    *bytes = __atomic_load_n(&reinit_bytes, __ATOMIC_RELAXED);
}

NVN_API(nvnMemoryPoolInitialize) {
    NVN_BLOCKING();
    pool_t *o = arg_p(c, 0);
    const pool_builder_t *s = arg_p(c, 1);
    // A live pool initialized again: the old one is finalized first, as the game skipped it (the console driver keeps
    // nothing of a pool outside the object and its storage; we keep a GPU copy).
    if (o->magic == NVN_POOL_MAGIC) {
        int64_t k = __atomic_add_fetch(&reinit_n, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&reinit_bytes, (int64_t)o->size, __ATOMIC_RELAXED);
        if (k <= 4 || !(k & (k - 1)))
            rt_log("nvn: MemoryPoolInitialize on live pool %p (mem %p size %#llx flags %#x): finalized first (%lld so far)",
                   (void *)o, (void *)o->mem, (unsigned long long)o->size, o->flags, (long long)k);
        pool_finalize(o);
    }
    memset(o, 0, sizeof *o);
    o->magic = NVN_POOL_MAGIC;
    o->flags = s->flags;
    o->mem = o->game_mem = s->mem;
    o->size = s->size;
    int ok = pool_place(o);
    if (ok && !o->mem && (o->flags & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS) && o->size &&
        (o->mem = own_storage_take(o->size)))
        rt_log("nvn: MemoryPoolInitialize: GPU-only pool without storage (flags %#x size %#llx): the runtime's own",
               o->flags, (unsigned long long)o->size);
    if (ok && !o->mem) {
        rt_log("nvn: MemoryPoolInitialize: pool without storage, flags %#x size %#llx", o->flags,
               (unsigned long long)o->size);
        ok = 0;
    }
    if (ok && !gfx_backend()->pool_init(o)) {
        rt_log("nvn: MemoryPoolInitialize: the %s back end refused pool %p (flags %#x, size %#llx)", gfx_backend()->name,
               (void *)o->mem, o->flags, (unsigned long long)o->size);
        ok = 0;
    }
    if (ok && pool_gpu_visible(o)) index_add(o);
    if (ok) pool_label(o, 1);
    if (!ok) {
        if (nvn_gpu_only((uintptr_t)o->mem)) gva_free((uintptr_t)o->mem);
        o->magic = 0;
    }
    NVN_LOG("MemoryPool %p mem %p size %#llx flags %#x storage %p%s", (void *)o, (void *)o->mem,
            (unsigned long long)o->size, o->flags, (void *)o->game_mem, ok ? "" : " failed");
    ret_x(c, ok);
}
// void nvnMemoryPoolFinalize(NVNmemoryPool *p)
NVN_API(nvnMemoryPoolFinalize) {
    NVN_BLOCKING();   // as nvnMemoryPoolInitialize
    pool_t *o = arg_p(c, 0);
    if (o->magic != NVN_POOL_MAGIC) return;
    pool_finalize(o);
}
static void pool_finalize(pool_t *o) {
    if (pool_gpu_visible(o)) index_del(o);
    pool_label(o, 0);
    gfx_backend()->pool_fini(o);
    if (nvn_gpu_only((uintptr_t)o->mem)) gva_free((uintptr_t)o->mem);
    if (!o->game_mem) own_storage_give_back(o->mem);
    o->mem = o->game_mem;
    o->span = 0;
    o->magic = 0;
}
static uint64_t flush_stat[2][3][2];   // nvn_flush_stats

static void flush_note(int kind, const pool_t *p, uint64_t size) {
    uint32_t f = p ? p->flags : 0;
    int k = f & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS ? 2 : f & NVN_MEMORY_POOL_FLAGS_CPU_CACHED ? 0
          : f & NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED ? 1 : 2;
    __atomic_fetch_add(&flush_stat[kind][k][0], 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&flush_stat[kind][k][1], size, __ATOMIC_RELAXED);
}

void nvn_flush_stats(uint64_t out[2][3][2]) {
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < 3; k++)
            for (int j = 0; j < 2; j++) out[i][k][j] = __atomic_exchange_n(&flush_stat[i][k][j], 0, __ATOMIC_RELAXED);
}

// void nvnMemoryPoolFlushMappedRange(const NVNmemoryPool *p, ptrdiff_t offset, size_t size): storage is coherent; a
// back end with device-side copies hears of it (nvn_pool_flushed)
NVN_API(nvnMemoryPoolFlushMappedRange) {
    const pool_t *p = arg_p(c, 0);
    int64_t off = (int64_t)arg_x(c, 1);
    uint64_t size = arg_x(c, 2);
    if (rt_trace & RT_TRACE_PERF) flush_note(0, p, size);
    if (p && off >= 0 && (uint64_t)off < p->size) nvn_pool_flushed(p, (uint64_t)off, size < p->size - (uint64_t)off ? size : p->size - (uint64_t)off);
}
// NVNmemoryPoolFlags nvnMemoryPoolGetFlags(const NVNmemoryPool *p)
NVN_API(nvnMemoryPoolGetFlags) { ret_x(c, ((const pool_t *)arg_p(c, 0))->flags); }
// void *nvnMemoryPoolMap(const NVNmemoryPool *p): NULL for CPU_NO_ACCESS
NVN_API(nvnMemoryPoolMap) {
    const pool_t *o = arg_p(c, 0);
    if (o->magic != NVN_POOL_MAGIC || (o->flags & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS)) { ret_x(c, 0); return; }
    ret_x(c, (uintptr_t)o->mem);
}
// MacNativeGames mkw_vpool.c: every request is checked before any mapping changes.
static int check_request(const pool_t *v, const nvn_mapping_t *r, int i) {
    uint64_t end = (uint64_t)r->virtual_offset + r->size;
    if (r->virtual_offset < 0 || r->physical_offset < 0 || !r->size) {
        rt_log("nvn: MapVirtual request %d has a negative or empty range", i);
        return 0;
    }
    if (((uint64_t)r->virtual_offset | (uint64_t)r->physical_offset | r->size) % NVN_VPOOL_PAGE) {
        rt_log("nvn: MapVirtual request %d not 64 KiB aligned (v %#llx p %#llx n %#llx)", i,
               (unsigned long long)r->virtual_offset, (unsigned long long)r->physical_offset, (unsigned long long)r->size);
        return 0;
    }
    if (end < r->size || end > v->size) {
        rt_log("nvn: MapVirtual request %d exceeds the virtual pool (%#llx > %#llx)", i, (unsigned long long)end,
               (unsigned long long)v->size);
        return 0;
    }
    if (!r->physical_pool) return 1;   // unmap
    const pool_t *p = (const pool_t *)(const void *)r->physical_pool;
    if (p->magic != NVN_POOL_MAGIC || !(p->flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL)) {
        rt_log("nvn: MapVirtual request %d source %p is not a physical pool", i, (const void *)p);
        return 0;
    }
    uint64_t pend = (uint64_t)r->physical_offset + r->size;
    if (pend < r->size || pend > p->size) {
        rt_log("nvn: MapVirtual request %d exceeds the physical pool (%#llx > %#llx)", i, (unsigned long long)pend,
               (unsigned long long)p->size);
        return 0;
    }
    return 1;
}
// NVNboolean nvnMemoryPoolMapVirtual(NVNmemoryPool *p, int n, const NVNmappingRequest *requests)
NVN_API(nvnMemoryPoolMapVirtual) {
    NVN_BLOCKING();   // as nvnMemoryPoolInitialize
    pool_t *v = arg_p(c, 0);
    int n = (int)arg_x(c, 1);
    const nvn_mapping_t *r = arg_p(c, 2);
    if (v->magic != NVN_POOL_MAGIC || !(v->flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL) || !v->mem) {
        rt_log("nvn: MapVirtual target %p is not a virtual pool", (void *)v);
        ret_x(c, 0);
        return;
    }
    if (n < 0 || (n && !r)) { rt_log("nvn: MapVirtual with %d requests at %p", n, (const void *)r); ret_x(c, 0); return; }
    for (int i = 0; i < n; i++)
        if (!check_request(v, &r[i], i)) { ret_x(c, 0); return; }
    if (!gfx_backend()->pool_map_virtual(v, n, r))
        rt_fatal("nvn: MapVirtual of %d requests failed after validation; virtual pool %p is inconsistent", n, (void *)v);
    uint64_t mapped = 0, unmapped = 0;
    for (int i = 0; i < n; i++) *(r[i].physical_pool ? &mapped : &unmapped) += r[i].size;
    NVN_LOG("MapVirtual pool %p, %d requests, %#llx bytes mapped, %#llx unmapped", (void *)v->mem, n,
            (unsigned long long)mapped, (unsigned long long)unmapped);
    ret_x(c, 1);
}
// NVNbufferAddress nvnMemoryPoolGetBufferAddress(const NVNmemoryPool *p)
NVN_API(nvnMemoryPoolGetBufferAddress) { ret_x(c, (uintptr_t)((const pool_t *)arg_p(c, 0))->mem); }

// ---------- Buffers: they reference their pool and own no storage
// void nvnBufferBuilderSetDevice(NVNbufferBuilder *b, NVNdevice *d)
NVN_API(nvnBufferBuilderSetDevice) { ((buf_builder_t *)arg_p(c, 0))->dev = arg_p(c, 1); }
// void nvnBufferBuilderSetDefaults(NVNbufferBuilder *b): keeps the device
NVN_API(nvnBufferBuilderSetDefaults) {
    buf_builder_t *b = arg_p(c, 0);
    NVNdevice *d = b->dev;
    memset(b, 0, sizeof *b);
    b->dev = d;
}
// void nvnBufferBuilderSetStorage(NVNbufferBuilder *b, NVNmemoryPool *p, ptrdiff_t offset, size_t size)
NVN_API(nvnBufferBuilderSetStorage) {
    buf_builder_t *b = arg_p(c, 0);
    b->pool = arg_p(c, 1);
    b->off = (int64_t)arg_x(c, 2);
    b->size = arg_x(c, 3);
}
// NVNboolean nvnBufferInitialize(NVNbuffer *b, const NVNbufferBuilder *builder)
NVN_API(nvnBufferInitialize) {
    buf_t *o = arg_p(c, 0);
    const buf_builder_t *s = arg_p(c, 1);
    if (!s->pool || s->pool->magic != NVN_POOL_MAGIC || s->off < 0 || (uint64_t)s->off > s->pool->size ||
        s->size > s->pool->size - (uint64_t)s->off) {
        ret_x(c, 0);
        return;
    }
    *o = (buf_t){BUF_MAGIC, s->pool, s->off, s->size};
    ret_x(c, 1);
}
// void nvnBufferFinalize(NVNbuffer *b)
NVN_API(nvnBufferFinalize) { memset(arg_p(c, 0), 0, sizeof(buf_t)); }
static uint64_t buf_address(const buf_t *o) { return o->pool && o->pool->mem ? (uintptr_t)o->pool->mem + (uint64_t)o->off : 0; }
// void *nvnBufferMap(const NVNbuffer *b): NULL in a GPU-window pool, which has no CPU view
NVN_API(nvnBufferMap) {
    uint64_t a = buf_address(arg_p(c, 0));
    ret_x(c, nvn_gpu_only(a) ? 0 : a);
}
// NVNbufferAddress nvnBufferGetAddress(const NVNbuffer *b)
NVN_API(nvnBufferGetAddress) { ret_x(c, buf_address(arg_p(c, 0))); }
// NVNmemoryPool *nvnBufferGetMemoryPool(const NVNbuffer *b)
NVN_API(nvnBufferGetMemoryPool) { ret_x(c, (uintptr_t)((const buf_t *)arg_p(c, 0))->pool); }
// ptrdiff_t nvnBufferGetMemoryOffset(const NVNbuffer *b)
NVN_API(nvnBufferGetMemoryOffset) { ret_x(c, (uint64_t)((const buf_t *)arg_p(c, 0))->off); }
// size_t nvnBufferGetSize(const NVNbuffer *b)
NVN_API(nvnBufferGetSize) { ret_x(c, ((const buf_t *)arg_p(c, 0))->size); }
// void nvnBufferFlushMappedRange(const NVNbuffer *b, ptrdiff_t offset, size_t size): the back end re-reads the range
NVN_API(nvnBufferFlushMappedRange) {
    const buf_t *o = arg_p(c, 0);
    int64_t off = (int64_t)arg_x(c, 1);
    uint64_t size = arg_x(c, 2);
    if (off < 0 || (uint64_t)off > o->size || size > o->size - (uint64_t)off)
        rt_fatal("nvn: BufferFlushMappedRange %#llx+%#llx outside the buffer (%#llx bytes)", (unsigned long long)off,
                 (unsigned long long)size, (unsigned long long)o->size);
    if (rt_trace & RT_TRACE_PERF) flush_note(1, o->pool, size);
    uint64_t a = buf_address(o);
    if (a && !nvn_gpu_only(a)) nvn_guest_written(a + (uint64_t)off, size);
}

// ---------- Sync and events
// A sync is a fence value: fenced = 1 after QueueFenceSync (the newest submit), 3 after WindowAcquireTexture (fence 0).
// NVNboolean nvnSyncInitialize(NVNsync *s, NVNdevice *d)
NVN_API(nvnSyncInitialize) {
    *(sync_t *)arg_p(c, 0) = (sync_t){SYNC_MAGIC, 0, 0};
    ret_x(c, 1);
}
// void nvnSyncFinalize(NVNsync *s)
NVN_API(nvnSyncFinalize) { ((sync_t *)arg_p(c, 0))->magic = 0; }
// void nvnQueueFenceSync(NVNqueue *q, NVNsync *s, NVNsyncCondition condition, int flags): "every command submitted to
// the queue so far has completed"
NVN_API(nvnQueueFenceSync) {
    sync_t *s = arg_p(c, 1);
    s->fenced = 1;
    s->fence = nvn_fence_last();
    if (seqwatch_probe())   // MKW_PROBE: which queue the game fences (the early reads' writers)
        rt_log("nvn: probe fence sync %p on queue %p at fence %llu", (void *)s, arg_p(c, 0), (unsigned long long)s->fence);
}
// NVNsyncWaitResult nvnSyncWait(const NVNsync *s, uint64_t timeout_ns): a sync never fenced reports a timeout at once;
// a fenced one is released only after the back end completed that fence value
// MKW_TRACE=perf: the waits that blocked, by the frame of the waited fence: 0 the frame not presented yet (the game
// waits for the GPU to finish what it is still building, so its next frame cannot overlap that frame's replay and GPU
// work), 1 the frame presented last, and so on. Logged every 600 such waits. present_fence: the newest fence at each of
// the last 4 presents (nvn_present_fence_note, QueuePresentTexture).
static uint64_t present_fence[4];
static uint32_t present_at;

void nvn_present_fence_note(void) {
    __atomic_store_n(&present_fence[__atomic_fetch_add(&present_at, 1, __ATOMIC_RELAXED) % 4], nvn_fence_last(),
                     __ATOMIC_RELAXED);
}

// Also, every 60 presents with waits in them (the loading screens: the loaders wait ~10 ms for each upload they
// submit, 470 waits in the boot, boot-ht1), where the waited value was when the wait began: not yet recorded by the
// replay (the latency is ours, the replay queue), or sent and not finished by the GPU (or its completion).
static uint64_t sw_rep_n, sw_rep_ns, sw_gpu_n, sw_gpu_ns, sw_presents;

static void sync_wait_note(uint64_t fence, uint64_t ns, uint64_t issued_at_start) {
    static uint64_t n[4], t[4], total;
    uint32_t at = __atomic_load_n(&present_at, __ATOMIC_RELAXED);
    int k = 0;
    while (k < 3 && at > (uint32_t)k && fence <= __atomic_load_n(&present_fence[(at - 1 - (uint32_t)k) % 4], __ATOMIC_RELAXED)) k++;
    __atomic_fetch_add(&n[k], 1, __ATOMIC_RELAXED), __atomic_fetch_add(&t[k], ns, __ATOMIC_RELAXED);
    if (fence > issued_at_start) __atomic_fetch_add(&sw_rep_n, 1, __ATOMIC_RELAXED), __atomic_fetch_add(&sw_rep_ns, ns, __ATOMIC_RELAXED);
    else __atomic_fetch_add(&sw_gpu_n, 1, __ATOMIC_RELAXED), __atomic_fetch_add(&sw_gpu_ns, ns, __ATOMIC_RELAXED);
    if (__atomic_add_fetch(&total, 1, __ATOMIC_RELAXED) % 600) return;
    rt_log("nvn: blocking SyncWaits by the frame of the fence: not presented yet %llu (%.1f ms), last presented %llu "
           "(%.1f ms), the one before %llu (%.1f ms), older %llu (%.1f ms)", (unsigned long long)n[0], t[0] / 1e6,
           (unsigned long long)n[1], t[1] / 1e6, (unsigned long long)n[2], t[2] / 1e6, (unsigned long long)n[3], t[3] / 1e6);
    memset(n, 0, sizeof n), memset(t, 0, sizeof t);
}

void nvn_sync_wait_window(void) {   // from the present, MKW_TRACE=perf
    if (++sw_presents % 60) return;
    uint64_t rn = __atomic_exchange_n(&sw_rep_n, 0, __ATOMIC_RELAXED), rt = __atomic_exchange_n(&sw_rep_ns, 0, __ATOMIC_RELAXED);
    uint64_t gn = __atomic_exchange_n(&sw_gpu_n, 0, __ATOMIC_RELAXED), gt = __atomic_exchange_n(&sw_gpu_ns, 0, __ATOMIC_RELAXED);
    if (!rn && !gn) return;
    rt_log("perf: frame %llu: blocking SyncWaits: value not yet recorded by the replay %llu (%.1f ms, %.2f each), "
           "sent and waiting for the GPU %llu (%.1f ms, %.2f each)", (unsigned long long)sw_presents,
           (unsigned long long)rn, rt / 1e6, rn ? rt / 1e6 / (double)rn : 0.0, (unsigned long long)gn, gt / 1e6,
           gn ? gt / 1e6 / (double)gn : 0.0);
}

// A poll (timeout under 1 ms) of a fence not done: on the console the GPU is done with a submit within the frame, here
// the replay records ~3 submits behind (lf6), so a game that polls and goes on without the result sees it a frame late
// (hypothesis for the dark trees, 06/11/2026). MKW_SYNC_POLL_WAIT (a measurement, default 0; "ab") waits for the fence
// instead. One line every 3,000 polls: how many found the fence not done, by stride.
static uint64_t poll_n, poll_late, poll_waited;

static int poll_wait(uint64_t fence) {
    static int mode = -1;
    if (mode < 0) {
        mode = rt_knob("SYNC_POLL_WAIT", "0");
        if (mode) rt_log("nvn: polls of a fence not done wait for it%s (MKW_SYNC_POLL_WAIT, a measurement)",
                         mode == 2 ? " in the B blocks" : "");
    }
    __atomic_fetch_add(&poll_late, 1, __ATOMIC_RELAXED);
    if (!RT_KNOB_ON(mode)) return 0;
    __atomic_fetch_add(&poll_waited, 1, __ATOMIC_RELAXED);
    NVN_BLOCKING();
    return gfx_backend()->fence_wait(fence, 200000000ull);
}

static void poll_note(void) {
    if (__atomic_add_fetch(&poll_n, 1, __ATOMIC_RELAXED) % 3000) return;
    rt_log("nvn: SyncWait polls: 3000, %llu found the fence not done, %llu waited for it (MKW_SYNC_POLL_WAIT)",
           (unsigned long long)__atomic_exchange_n(&poll_late, 0, __ATOMIC_RELAXED),
           (unsigned long long)__atomic_exchange_n(&poll_waited, 0, __ATOMIC_RELAXED));
}

// MKW_FENCE_EARLY (default 0; "ab"; Linux with MKW_EARLY_READ waits only): a fence is done for the game once its submit
// is recorded and handed to the GPU, not when the GPU finishes it. The race's
// game waits for the last presented frame's fence 599 of 600 times, ~15-22 ms a frame (tlp1, lpc1), and the next frame's
// recording only starts after it: the frame is the game, the recording and the GPU's tail in a row. What the game may
// then read early waits on its own (memory_early.c, mem_early_rel), and what it may rewrite waits before the shadow copy
// (vk_sync.c prologue).
static int fence_early(const GfxBackend *b) {
    static int mode = -1;
    if (mode < 0) {
        mode = b->fence_wait_issued && mem_early_waits() ? rt_knob("FENCE_EARLY", "0") : 0;
        if (mode) rt_log("nvn: fence waits end once the submit is recorded%s (MKW_FENCE_EARLY)", mode == 2 ? " in the B blocks" : "");
    }
    int on = RT_KNOB_ON(mode);
    if (on != mem_fence_early) __atomic_store_n(&mem_fence_early, on, __ATOMIC_RELEASE);
    return on;
}

// MKW_FENCE_AHEAD (a measurement, default 0; "ab"; with MKW_FENCE_EARLY on): the wait for a frame's fence ends once the
// frame before it is recorded, so the game builds a frame while the replay records the one before (their sum becomes
// their maximum). The game rewrites in place what the frame before read (~47 KiB a frame in a 2-player race, srf3):
// only sound with the copy at the submit (MKW_SHADOW_SUBMIT=1), and not yet for what the recording reads elsewhere.
static uint64_t fence_ahead(uint64_t fence) {
    static int mode = -1;
    if (mode < 0) {
        mode = rt_knob("FENCE_AHEAD", "0");
        if (mode) rt_log("nvn: a frame's fence wait ends once the frame before is recorded%s (MKW_FENCE_AHEAD)",
                         mode == 2 ? " in the B blocks" : "");
    }
    if (!RT_KNOB_ON(mode)) return fence;
    uint64_t best = 0;
    for (int i = 0; i < 4; i++) {
        uint64_t p = __atomic_load_n(&present_fence[i], __ATOMIC_RELAXED);
        if (p < fence && p > best) best = p;
    }
    return best ? best : fence;   // before the first presents (the boot's loaders), as without it
}

NVN_API(nvnSyncWait) {
    const sync_t *s = arg_p(c, 0);
    uint64_t timeout = arg_x(c, 1);
    if (!s->fenced) { ret_x(c, NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED); return; }
    const GfxBackend *b = gfx_backend();
    if (seqwatch_probe())   // MKW_PROBE: the game's fence waits, against the early-read waits' writers
        rt_log("nvn: probe sync wait %p for fence %llu (GPU at %llu)", (const void *)s, (unsigned long long)s->fence,
               (unsigned long long)b->fence_done());
    if (fence_early(b) && b->fence_done() < s->fence) {
        int ok;
        {
            NVN_BLOCKING();
            uint64_t until = fence_ahead(s->fence);
            ok = b->fence_wait_issued(until, timeout);
        }
        if (ok) {
            uint64_t prev = __atomic_load_n(&mem_early_rel, __ATOMIC_RELAXED);
            while (s->fence > prev && !__atomic_compare_exchange_n(&mem_early_rel, &prev, s->fence, 1, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
            uint64_t d = b->fence_done();
            if (d) b->cpu_synced(d < s->fence ? d : s->fence);   // only what the GPU has finished goes back now
        }
        ret_x(c, ok ? NVN_SYNC_WAIT_RESULT_CONDITION_SATISFIED : NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED);
        return;
    }
    int poll = timeout < 1000000ull;
    if (poll) poll_note();
    if (b->fence_done() >= s->fence) { b->cpu_synced(s->fence); ret_x(c, NVN_SYNC_WAIT_RESULT_ALREADY_SIGNALED); return; }
    if (poll && poll_wait(s->fence)) { b->cpu_synced(s->fence); ret_x(c, NVN_SYNC_WAIT_RESULT_CONDITION_SATISFIED); return; }
    int ok;
    uint64_t t0 = (rt_trace & RT_TRACE_PERF) ? kern_now_ns() : 0, iss0 = t0 ? b->fence_queued() : 0;
    {
        NVN_BLOCKING();
        ok = b->fence_wait(s->fence, timeout);
    }
    if (t0) sync_wait_note(s->fence, kern_now_ns() - t0, iss0);
    if (ok) b->cpu_synced(s->fence);
    ret_x(c, ok ? NVN_SYNC_WAIT_RESULT_CONDITION_SATISFIED : NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED);
}
// void nvnEventBuilderSetDefaults(NVNeventBuilder *b)
NVN_API(nvnEventBuilderSetDefaults) { memset(arg_p(c, 0), 0, sizeof(ev_builder_t)); }
// void nvnEventBuilderSetStorage(NVNeventBuilder *b, const NVNmemoryPool *p, int64_t offset)
NVN_API(nvnEventBuilderSetStorage) { *(ev_builder_t *)arg_p(c, 0) = (ev_builder_t){arg_p(c, 1), (int64_t)arg_x(c, 2)}; }
// NVNboolean nvnEventInitialize(NVNevent *e, const NVNeventBuilder *b): the value lives in pool storage
NVN_API(nvnEventInitialize) {
    const ev_builder_t *s = arg_p(c, 1);
    if (!s->pool || !s->pool->mem || nvn_gpu_only((uintptr_t)s->pool->mem)) {
        rt_log("nvn: EventInitialize without CPU-visible storage (pool %p)", (const void *)s->pool);
        ret_x(c, 0);
        return;
    }
    *(ev_t *)arg_p(c, 0) = (ev_t){EVENT_MAGIC, (volatile uint32_t *)(s->pool->mem + s->off)};
    ret_x(c, 1);
}
// void nvnEventFinalize(NVNevent *e)
NVN_API(nvnEventFinalize) { ((ev_t *)arg_p(c, 0))->magic = 0; }
// The fence of the newest submit that signals each event (open addressing by value address), set at the submit. On the
// console the GPU writes an event soon after the submit; here at the fence, about a frame later, so a game that reads
// an event to learn how far the GPU got sees it behind (hypothesis for the dark trees, 06/11/2026).
// MKW_EVENT_WAIT (a measurement, default 0): EventGetValue waits for that fence. One census line every 3,000 reads.
#define EV_SLOTS 1024
static struct { volatile uint32_t *val; uint64_t fence; } ev_fence[EV_SLOTS];
static PlatMutex ev_lock = PLAT_MUTEX_INIT;
static uint64_t ev_reads, ev_pending, ev_waited;

static uint32_t ev_slot(volatile uint32_t *v) {   // ev_lock held
    uint32_t k = (uint32_t)(((uintptr_t)v >> 2) * 0x9E3779B1u) & (EV_SLOTS - 1);
    for (int i = 0; i < EV_SLOTS; i++, k = (k + 1) & (EV_SLOTS - 1))
        if (ev_fence[k].val == v || !ev_fence[k].val) return k;
    return k;   // full: shares a slot (a census only)
}

static void ev_note_submit(uint64_t f) {
    uint32_t n = nvn_sub_events < 64 ? nvn_sub_events : 64;
    if (!n) return;
    plat_mutex_lock(&ev_lock);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = ev_slot(nvn_sub_event_val[i]);
        ev_fence[k].val = nvn_sub_event_val[i], ev_fence[k].fence = f;
    }
    plat_mutex_unlock(&ev_lock);
}

// uint32_t nvnEventGetValue(const NVNevent *e)
NVN_API(nvnEventGetValue) {
    const ev_t *e = arg_p(c, 0);
    static int wait = -1;
    if (wait < 0) {
        wait = rt_knob("EVENT_WAIT", "0");
        if (wait) rt_log("nvn: EventGetValue waits for the submit that signals it (MKW_EVENT_WAIT, a measurement)");
    }
    plat_mutex_lock(&ev_lock);
    uint32_t k = ev_slot(e->val);
    uint64_t f = ev_fence[k].val == e->val ? ev_fence[k].fence : 0;
    plat_mutex_unlock(&ev_lock);
    const GfxBackend *b = gfx_backend();
    uint64_t r = __atomic_add_fetch(&ev_reads, 1, __ATOMIC_RELAXED);
    if (f && b->fence_done() < f) {
        __atomic_fetch_add(&ev_pending, 1, __ATOMIC_RELAXED);
        if (RT_KNOB_ON(wait)) {
            NVN_BLOCKING();
            b->fence_wait(f, 200000000ull);
            __atomic_fetch_add(&ev_waited, 1, __ATOMIC_RELAXED);
        }
    }
    if (r % 3000 == 0)
        rt_log("nvn: EventGetValue: 3000 reads, %llu of an event whose submit was not done, %llu waited (MKW_EVENT_WAIT)",
               (unsigned long long)__atomic_exchange_n(&ev_pending, 0, __ATOMIC_RELAXED),
               (unsigned long long)__atomic_exchange_n(&ev_waited, 0, __ATOMIC_RELAXED));
    ret_x(c, *e->val);
}
// void nvnEventSignal(NVNevent *e, NVNeventSignalMode mode, uint32_t value)
NVN_API(nvnEventSignal) {
    const ev_t *e = arg_p(c, 0);
    uint32_t v = (uint32_t)arg_x(c, 2);
    if ((uint32_t)arg_x(c, 1) == NVN_EVENT_SIGNAL_MODE_ADD) *e->val += v;
    else *e->val = v;
    nvn_event_cpu_signal(e->val);
}

// ---------- Queue
// void nvnQueueBuilderSetDefaults(NVNqueueBuilder *b): keeps the device; the device's default memory sizes
NVN_API(nvnQueueBuilderSetDefaults) {
    queue_builder_t *b = arg_p(c, 0);
    NVNdevice *d = b->dev;
    memset(b, 0, sizeof *b);
    b->dev = d;
    b->cmd_sz = 65536;
    b->comp_sz = 262144;
    b->ctl_sz = 16384;
    b->flush = 4096;
}
// void nvnQueueBuilderSetDevice(NVNqueueBuilder *b, NVNdevice *d)
NVN_API(nvnQueueBuilderSetDevice) { ((queue_builder_t *)arg_p(c, 0))->dev = arg_p(c, 1); }
// void nvnQueueBuilderSetFlags(NVNqueueBuilder *b, int flags)
NVN_API(nvnQueueBuilderSetFlags) { ((queue_builder_t *)arg_p(c, 0))->flags = (uint32_t)arg_x(c, 1); }
// void nvnQueueBuilderSet{Command,Compute,Control}MemorySize / SetCommandFlushThreshold(NVNqueueBuilder *b, size_t n)
NVN_API(nvnQueueBuilderSetCommandMemorySize) { ((queue_builder_t *)arg_p(c, 0))->cmd_sz = arg_x(c, 1); }
NVN_API(nvnQueueBuilderSetComputeMemorySize) { ((queue_builder_t *)arg_p(c, 0))->comp_sz = arg_x(c, 1); }
NVN_API(nvnQueueBuilderSetControlMemorySize) { ((queue_builder_t *)arg_p(c, 0))->ctl_sz = arg_x(c, 1); }
NVN_API(nvnQueueBuilderSetCommandFlushThreshold) { ((queue_builder_t *)arg_p(c, 0))->flush = arg_x(c, 1); }
// size_t nvnQueueBuilderGetQueueMemorySize(const NVNqueueBuilder *b): command + compute + control rounded to 4 KiB (the
// host does not use it; the game only allocates it)
NVN_API(nvnQueueBuilderGetQueueMemorySize) {
    const queue_builder_t *b = arg_p(c, 0);
    ret_x(c, (b->cmd_sz + b->comp_sz + b->ctl_sz + 4095) & ~(uint64_t)4095);
}
// void nvnQueueBuilderSetQueueMemory(NVNqueueBuilder *b, void *memory, size_t size)
NVN_API(nvnQueueBuilderSetQueueMemory) {
    queue_builder_t *b = arg_p(c, 0);
    b->mem = arg_p(c, 1);
    b->mem_sz = arg_x(c, 2);
}
// NVNboolean nvnQueueInitialize(NVNqueue *q, const NVNqueueBuilder *b)
NVN_API(nvnQueueInitialize) {
    queue_t *q = arg_p(c, 0);
    *q = (queue_t){QUEUE_MAGIC, ((const queue_builder_t *)arg_p(c, 1))->dev, 0};
    NVN_LOG("QueueInitialize %p", (void *)q);
    ret_x(c, 1);
}
// void nvnQueueFinalize(NVNqueue *q)
NVN_API(nvnQueueFinalize) { ((queue_t *)arg_p(c, 0))->magic = 0; }
// NVNqueueGetErrorResult nvnQueueGetError(NVNqueue *q, NVNqueueErrorInfo *info)
NVN_API(nvnQueueGetError) {
    NVNqueueErrorInfo *info = arg_p(c, 1);
    if (info) memset(info, 0, sizeof *info);
    ret_x(c, NVN_QUEUE_GET_ERROR_RESULT_GPU_NO_ERROR);
}
// void nvnQueueFlush(NVNqueue *q): submits are already handed to the back end
NVN_API(nvnQueueFlush) { (void)c; }
// void nvnQueueFinish(NVNqueue *q)
NVN_API(nvnQueueFinish) {
    {
        NVN_BLOCKING();
        gfx_backend()->finish();
    }
    gfx_backend()->cpu_synced(gfx_backend()->fence_done());
}
static uint64_t early_done(void) { return gfx_backend()->fence_done(); }   // MKW_EARLY_READ: the GPU's progress

// MKW_EARLY_READ: what this submit's GPU work writes, watched from now with its fence; under the submit's lock, as the
// list nvn_submit_prepare filled.
static void early_watch_submit(uint64_t f) {
    nvn_subw_commit(f);   // MKW_EARLY_SUBMASK
    if (!nvn_sub_ndst) return;
    mem_early_set_done(early_done, gfx_backend()->fence_wait, gfx_backend()->fence_queued);
    for (int i = 0; i < nvn_sub_ndst; i++) mem_early_watch(nvn_sub_dst[i].addr, nvn_sub_dst[i].size, f, nvn_sub_dst[i].kind);
    nvn_sub_ndst = 0;
}

// void nvnQueueSubmitCommands(NVNqueue *q, int n, const NVNcommandHandle *handles): replayed on this thread with its
// core given up (section 2.2), or queued for the replay thread (MKW_REPLAY_ASYNC, vk_backend.c); the newest fence
// value is what QueueFenceSync records; with the queue the fence covers replay and GPU.
NVN_API(nvnQueueSubmitCommands) {
    queue_t *q = arg_p(c, 0);
    int n = (int)arg_x(c, 1);
    const uint64_t *h = arg_p(c, 2);
    if (n < 0 || (n && !h)) rt_fatal("nvn: QueueSubmitCommands with %d handles at %p", n, (const void *)h);
    NVN_BLOCKING();
    cpuctr_tick(CPUCTR_GAME);   // MKW_CPU_COUNTERS: the game's thread since its last submission
    q->submits++;
    uint64_t f;
    int held = 0;
    if (gfx_replay_async()) {
        // Prepare and queue under one lock: submit numbers follow queue order (gfx_replayed_submits).
        static PlatMutex submit_lock = PLAT_MUTEX_INIT;
        uint64_t local[32], *hs = n <= 32 ? local : malloc(sizeof *hs * (size_t)n);
        if (!hs) rt_fatal("nvn: out of memory (submit of %d handles)", n);
        plat_mutex_lock(&submit_lock);
        nvn_submit_prepare_async(h, hs, n);
        void *fe;
        held = gfx_backend()->submit_held && nvn_qorder_submit(q, hs, n, &fe);
        if (held) {   // (work that waits for another queue's: nvn_qorder.c fills it in)
            void *slot;
            f = gfx_backend()->submit_held(&slot);
            nvn_qorder_attach(fe, slot);
        } else {
            f = gfx_backend()->submit(hs, n);
        }
        early_watch_submit(f);
        simtrace("sub", f, (uint64_t)n, (uint64_t)held);   // MKW_SIMTRACE: in queue order, under the submit lock
        plat_mutex_unlock(&submit_lock);
        if (hs != local) free(hs);
    } else {
        nvn_submit_prepare(h, n);
        f = gfx_backend()->submit(h, n);
        early_watch_submit(f);
        simtrace("sub", f, (uint64_t)n, 0);
    }
    // MKW_SUBMIT_CATCHUP (default 1, 0 when MKW_EARLY_READ waits: Linux; "ab"): the submit returns once its replay and GPU work are done, as on the console,
    // where the GPU runs a submit right after it and what it writes (timestamps the game decides what to draw with,
    // among others) is there when the CPU reads it. With the replay ~3 submits behind, trees and cacti flickered dark for
    // one frame (lf9: 1 such frame with it, ~32 without in the same stretch). It costs ~6 ms a frame (37 against 31 in
    // the race, lf8-lf9); Adrià chose it over the flicker (06/11/2026). 0: the replay runs behind, as before.
    // MKW_SUBMIT_CATCHUP=report: only submits that report a samples-passed count wait (occlusion queries, whose results
    // the CPU reads back: here they reach memory at the fence, a frame later than on the console). One census line every
    // 1,500 submits.
    static int catchup = -1, last = -1, only_reports;
    static uint64_t cs_n, cs_sp, cs_rep, cs_ev, cs_sp_n;
    cs_n++, cs_sp += nvn_sub_sp_reports, cs_rep += nvn_sub_reports, cs_ev += nvn_sub_events, cs_sp_n += nvn_sub_sp_reports != 0;
    if (cs_n == 1500) {
        rt_log("nvn: submits since the last line: 1500, %llu with samples-passed reports (%llu reports), %llu other "
               "reports, %llu event signals", (unsigned long long)cs_sp_n, (unsigned long long)cs_sp,
               (unsigned long long)cs_rep, (unsigned long long)cs_ev);
        cs_n = cs_sp = cs_rep = cs_ev = cs_sp_n = 0;
    }
    if (catchup < 0) {
        const char *e = cfg_get("MKW_SUBMIT_CATCHUP");
        only_reports = e && !strcmp(e, "report");
        catchup = only_reports ? 1 : rt_knob("SUBMIT_CATCHUP", mem_early_waits() ? "0" : "1");
        rt_log("nvn: submits wait for their replay and GPU work%s (MKW_SUBMIT_CATCHUP)",
               !catchup ? ": off" : catchup == 2 ? " in the B blocks" : only_reports ? " when they report samples passed" : "");
    }
    if (catchup == 2 && RT_KNOB_ON(catchup) != last)
        last = RT_KNOB_ON(catchup), rt_log("indb: f%llu catchup %s",
                                           (unsigned long long)__atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED),
                                           last ? "on" : "off");
    ev_note_submit(f);
    if (seqwatch_probe())   // MKW_PROBE: each submit's fence and queue, against the early-read waits' writers
        rt_log("nvn: probe submit fence %llu on queue %p, %d handles (first %p)%s at %.3f ms", (unsigned long long)f,
               (void *)q, n, n ? (void *)(uintptr_t)h[0] : NULL, held ? ", held" : "", (double)plat_now_ns() / 1e6);
    // (not a held one: the console's GPU stops at its wait too, until the other queue's submit; that one waits for both)
    if (catchup && RT_KNOB_ON(catchup) && gfx_replay_async() && !held && (!only_reports || nvn_sub_sp_reports))
        gfx_backend()->fence_wait(f, 500000000ull);
    uint64_t prev = __atomic_load_n(&last_fence, __ATOMIC_RELAXED);
    while (f > prev && !__atomic_compare_exchange_n(&last_fence, &prev, f, 1, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
}

