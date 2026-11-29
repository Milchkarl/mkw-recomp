// MKW_TEX_DUP=1 (diagnosis, off by default: it hashes each texture's whole storage at its first upload): how many
// textures uploaded from the game's memory hold the same texels (same format, size, levels and storage bytes) as one
// uploaded before, and the bytes those repeats take. The figure behind sharing one image between them (smo-recomp's
// texture-share idea; run47 made 31 541 textures by frame 157). Counted over every first upload, freed or not: an upper
// bound of what sharing live images would save. Printed with the "mem: vram" line (MKW_VRAM_LOG, ctl vram) and at exit.
#include <stdlib.h>
#include <string.h>

#include "vk_tex_internal.h"
#include "cfg.h"
#include "host.h"

#define DUP_SLOTS (1u << 18)   // run47's 31 541 textures fill an eighth
typedef struct { uint64_t key; uint32_t n; } DupSlot;
static DupSlot *slots;
static int on = -1;
static PlatMutex dup_lock = PLAT_MUTEX_INIT;
static uint64_t n_tex, n_unique, n_dup, dup_bytes, all_bytes, n_full;

static uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
}

void vk_tex_dup_note(const Tex *e) {
    if (on < 0) {
        const char *v = cfg_get("MKW_TEX_DUP");
        on = v && *v && *v != '0';
        if (on) rt_log("vk: texture duplicate census on (MKW_TEX_DUP): each texture's storage hashed at first upload");
    }
    if (!on || !e->t.mem || !e->t.L.size) return;
    const nvn_texdesc *d = &e->t.d;
    uint64_t size = e->t.L.size, key = vk_texpre_hash(e->t.mem, size);
    key = mix(mix(key, (uint64_t)d->format), (uint64_t)d->width << 32 | d->height);
    key = mix(mix(key, d->depth), (uint64_t)d->levels << 32 | size);
    if (!key) key = 1;   // 0 marks an empty slot
    plat_mutex_lock(&dup_lock);
    if (!slots) slots = calloc(DUP_SLOTS, sizeof *slots);
    n_tex++, all_bytes += size;
    uint32_t i = (uint32_t)key & (DUP_SLOTS - 1), probes = 0;
    while (slots && slots[i].key && slots[i].key != key && probes++ < 64) i = (i + 1) & (DUP_SLOTS - 1);
    if (!slots || probes > 64) n_full++;
    else if (slots[i].key == key) slots[i].n++, n_dup++, dup_bytes += size;
    else slots[i] = (DupSlot){key, 1}, n_unique++;
    plat_mutex_unlock(&dup_lock);
}

void vk_tex_dup_log(void) {
    if (on <= 0) return;
    plat_mutex_lock(&dup_lock);
    uint32_t top = 0;
    for (uint32_t i = 0; slots && i < DUP_SLOTS; i++)
        if (slots[i].n > top) top = slots[i].n;
    rt_log("mem: texture duplicates (MKW_TEX_DUP): %llu textures, %llu MiB of storage; %llu distinct, %llu repeats of "
           "one before with %llu MiB (most copies of one: %u); %llu not counted (table full)",
           (unsigned long long)n_tex, (unsigned long long)(all_bytes >> 20), (unsigned long long)n_unique,
           (unsigned long long)n_dup, (unsigned long long)(dup_bytes >> 20), top, (unsigned long long)n_full);
    plat_mutex_unlock(&dup_lock);
}
