// MKW_USNAP_AT_SUBMIT (default 0; "ab"): the uniform snapshot's bytes taken at the submit, on the game's thread, instead
// of where the replay starts recording the submission (vk_usnap.c). With the replay ~3 submits behind the game, the
// game is already writing the next frame's per-object blocks when the snapshot reads them: an object drawn with
// another's matrix for one frame, the flickering cacti and bushes (16 in 2 400 race frames
// without MKW_SUBMIT_CATCHUP, pop0p). The take collects the submission's uniform ranges as vk_usnap_begin does, merges
// them and copies their bytes; vk_usnap_begin pops it in submit order and copies regions from it. Costs the game's
// thread the walk and the copy (~0.3-1 ms a submission, the snapshot's own cost when it ran there, vk_usnap.c).
// MKW_USNAP_CMP=1 (a measurement, without MKW_USNAP_AT_SUBMIT): taken, but the snapshot still copies guest memory where
// the recording starts; vk_usnap.c counts
// per frame the ranges whose bytes changed in between (the replay drawing with the next frame's uniforms or handles,
// Hookshot's "MKW shadows in bands for a frame"; candados-lectura, the kart's shadow).
// The take travels with its submission (the replay item, or the held submission of the queue order: nvn_qorder.c,
// taken when its ops are filled in) and is handed to the recording by vk_usnap_take_use. A queue in submit order lost
// them: about half the submissions of a race are held and reordered (2-player race, Steam Machine, 29/11/2026: 0.4 of
// ~1450 regions a submission came from the take, the rest from guest memory at the recording).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "vk.h"
#include "vk_usnap_int.h"
#include "platform/platform.h"

// MKW_USNAP_CMP_X=1 (a measurement, with MKW_USNAP_AT_SUBMIT): the take also copies the storage and vertex buffer
// ranges the submission binds (xr), and the recording counts per frame those the game rewrote since the submit: what
// else the GPU reads late with MKW_UDMABUF=1, where it reads guest memory itself.
typedef struct { uint64_t lo, hi, off; int kind; } XRng;   // kind 0 SSBO, 1 vertex buffer

struct UsnapTake {
    UsnapTake *next;
    XRng *xr;
    int nxr;
    uint8_t *xbytes;
    uint64_t h0;   // the submission's first handle: a take that does not match its submission is dropped
    int n;
    Rng *rng;      // merged ranges, sorted by lo
    uint64_t *off; // where each range's bytes start in bytes
    int nrng;
    uint8_t *bytes;
};

static _Thread_local UsnapTake *pending;   // vk_usnap_take_use: the replay thread's next submission's take
static int x_vbuf;   // MKW_USNAP_CMP_X=2: vertex buffers too (none changed in a 2-player race)
static void take_extra(UsnapTake *t, const uint64_t *handles, int n);   // MKW_USNAP_CMP_X

static int cmp_on = -1;

static int mode(void) {
    static int m = -1;
    if (m < 0) {
        m = rt_knob("USNAP_AT_SUBMIT", "0");
        cmp_on = !m && cfg_get("MKW_USNAP_CMP") && atoi(cfg_get("MKW_USNAP_CMP")) > 0;
        if (cmp_on) m = 1, rt_log("vk_usnap: uniform ranges the game rewrites between its submit and the recording "
                                  "counted per frame (MKW_USNAP_CMP)");
    }
    return m;
}

void *vk_usnap_take(const uint64_t *handles, int n) {
    int m = mode();
    if (!m || !RT_KNOB_ON(m) || n <= 0) return NULL;
    static _Thread_local RngVec v;
    v.n = 0;
    for (int i = 0; i < n; i++)
        if (handles[i]) usnap_collect(&v, nvn_op_first(handles[i]), 0);
    usnap_sort(&v);
    UsnapTake *t = calloc(1, sizeof *t);
    if (!t) rt_fatal("vk_usnap: out of memory (take)");
    t->h0 = handles[0], t->n = n;
    if (v.n && (!(t->rng = malloc(sizeof *t->rng * (size_t)v.n)) || !(t->off = malloc(sizeof *t->off * (size_t)v.n))))
        rt_fatal("vk_usnap: out of memory (take)");
    uint64_t total = 0;
    for (int i = 0; i < v.n;) {
        uint64_t lo = v.r[i].lo, hi = v.r[i].hi;
        for (i++; i < v.n && v.r[i].lo <= hi; i++)
            if (v.r[i].hi > hi) hi = v.r[i].hi;
        t->rng[t->nrng] = (Rng){lo, hi}, t->off[t->nrng++] = total, total += hi - lo;
    }
    if (total && !(t->bytes = malloc(total))) rt_fatal("vk_usnap: out of memory (take of %llu bytes)", (unsigned long long)total);
    for (int i = 0; i < t->nrng; i++) mem_copy_out(t->bytes + t->off[i], t->rng[i].lo, t->rng[i].hi - t->rng[i].lo);
    static int xon = -1;
    if (xon < 0) xon = cfg_get("MKW_USNAP_CMP_X") ? atoi(cfg_get("MKW_USNAP_CMP_X")) > 0 : 0, x_vbuf = xon && atoi(cfg_get("MKW_USNAP_CMP_X")) > 1;
    if (xon) take_extra(t, handles, n);
    return t;
}

static void xr_add(XRng **v, int *n, int *cap, uint64_t a, uint64_t size, int kind) {
    if (!a || !size) return;
    if (size > (64u << 10)) size = 64u << 10;
    if (*n == *cap && !(*v = realloc(*v, sizeof **v * (size_t)(*cap = *cap ? *cap * 2 : 256))))
        rt_fatal("vk_usnap: out of memory (cmp x)");
    (*v)[(*n)++] = (XRng){a, a + size, 0, kind};
}

static int xr_cmp(const void *a, const void *b) {
    const XRng *x = a, *y = b;
    return x->lo != y->lo ? (x->lo < y->lo ? -1 : 1) : x->hi != y->hi ? (x->hi < y->hi ? -1 : 1) : 0;
}

static void x_collect(XRng **v, int *n, int *cap, const op_hdr *h, int depth) {
    for (;;) {
        const void *a = nvn_op_payload(h);
        if (h->op == OP_END) return;
        if (h->op == OP_JUMP) { h = (const op_hdr *)(uintptr_t)((const p_jump *)a)->target; continue; }
        if (h->op == OP_CALL && depth < 8) x_collect(v, n, cap, nvn_op_first(((const p_jump *)a)->target), depth + 1);
        if (h->op == OP_BIND_SSBO) {   // those the snapshot copies itself (MKW_USNAP_SSBO) are not late reads
            const p_bind_buf *b = a;
            if (!usnap_ssbo_wanted(b)) xr_add(v, n, cap, b->addr, b->size, 0);
        }
        if (h->op == OP_BIND_VBUF && x_vbuf) {
            const p_bind_vbuf *b = a;
            for (int i = 0; i < b->n && i < 16; i++)   // those the snapshot copies (MKW_USNAP_VBUF) left out
                if (!(vk_usnap_vbuf_max() && b->r[i].size <= vk_usnap_vbuf_max() && usnap_dynamic(b->r[i].address, b->r[i].size)))
                    xr_add(v, n, cap, b->r[i].address, b->r[i].size, 1);
        }
        h = nvn_op_next(h);
    }
}

static void take_extra(UsnapTake *t, const uint64_t *handles, int n) {
    int cap = 0;
    for (int i = 0; i < n; i++)
        if (handles[i]) x_collect(&t->xr, &t->nxr, &cap, nvn_op_first(handles[i]), 0);
    if (t->nxr > 1) {   // each range once: a buffer bound by many draws was compared as often (0.07x speed)
        qsort(t->xr, (size_t)t->nxr, sizeof *t->xr, xr_cmp);
        int m = 1;
        for (int i = 1; i < t->nxr; i++)
            if (t->xr[i].lo != t->xr[m - 1].lo || t->xr[i].hi != t->xr[m - 1].hi) t->xr[m++] = t->xr[i];
        t->nxr = m;
    }
    uint64_t total = 0;
    for (int i = 0; i < t->nxr; i++) t->xr[i].off = total, total += t->xr[i].hi - t->xr[i].lo;
    if (total && !(t->xbytes = malloc(total))) rt_fatal("vk_usnap: out of memory (cmp x)");
    for (int i = 0; i < t->nxr; i++) mem_copy_out(t->xbytes + t->xr[i].off, t->xr[i].lo, t->xr[i].hi - t->xr[i].lo);
}

// The recording begins: the extra ranges compared with guest memory now (MKW_USNAP_CMP_X), logged once per frame.
void usnap_take_cmp_extra(const UsnapTake *t) {
    static uint64_t frame, nr[2], ch[2], bytes[2];
    static char first[400];
    static int k;
    if (!t || !t->nxr) return;
    uint64_t f = __atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED);
    if (f != frame) {
        if (ch[0] || ch[1])
            rt_log("vk_usnap: f%llu cmp x: storage %llu of %llu ranges changed, vertex %llu of %llu (%llu bytes) since the "
                   "submit:%s", (unsigned long long)frame, (unsigned long long)ch[0], (unsigned long long)nr[0],
                   (unsigned long long)ch[1], (unsigned long long)nr[1], (unsigned long long)(bytes[0] + bytes[1]), first);
        frame = f, nr[0] = nr[1] = ch[0] = ch[1] = bytes[0] = bytes[1] = 0, k = 0, first[0] = 0;
    }
    uint8_t live[512];
    for (int i = 0; i < t->nxr; i++) {
        const XRng *r = &t->xr[i];
        uint64_t n = r->hi - r->lo, diff = 0;
        nr[r->kind]++;
        for (uint64_t o = 0; o < n; o += sizeof live) {
            uint64_t m = n - o < sizeof live ? n - o : sizeof live;
            mem_copy_out(live, r->lo + o, m);
            for (uint64_t b = 0; b < m; b++) diff += live[b] != t->xbytes[r->off + o + b];
        }
        if (!diff) continue;
        ch[r->kind]++, bytes[r->kind] += diff;
        if (k < (int)sizeof first - 60)
            k += snprintf(first + k, sizeof first - (size_t)k, " %c%#llx+%#llx(%llu)", r->kind ? 'v' : 's',
                          (unsigned long long)r->lo, (unsigned long long)n, (unsigned long long)diff);
    }
}

void vk_usnap_take_use(void *take) {
    usnap_take_free(pending);   // one the recording did not begin with
    pending = take;
}

int usnap_take_compare(void) { return mode() && cmp_on; }

UsnapTake *usnap_take_pop(const uint64_t *handles, int n) {
    UsnapTake *t = pending;
    pending = NULL;
    if (t && (n <= 0 || t->h0 != handles[0] || t->n != n)) {   // not this submission's: guest memory as before
        static volatile int32_t said;
        if (plat_inc32(&said) <= 3) rt_log("vk_usnap: a submit's copy did not match its submission: left out");
        usnap_take_free(t);
        return NULL;
    }
    return t;
}

const uint8_t *usnap_take_bytes(const UsnapTake *t, uint64_t lo, uint64_t hi) {
    int a = 0, b = t->nrng;   // the last range starting at or before lo
    while (b - a > 1) {
        int m = (a + b) / 2;
        if (t->rng[m].lo <= lo) a = m;
        else b = m;
    }
    if (!t->nrng || t->rng[a].lo > lo || t->rng[a].hi < hi) return NULL;
    return t->bytes + t->off[a] + (lo - t->rng[a].lo);
}

void usnap_take_free(UsnapTake *t) {
    if (!t) return;
    free(t->rng), free(t->off), free(t->bytes), free(t->xr), free(t->xbytes), free(t);
}
