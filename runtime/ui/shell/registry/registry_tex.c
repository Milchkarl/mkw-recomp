// Whose each of the mods' UI textures is (registry_tex.h). The host's create / update / destroy (ui_reg_textures) run
// outside the lock: a slot is reserved first, so the quota holds while they copy the pixels.
#include "registry_tex.h"

#include <string.h>

#include "platform/platform.h"
#include "registry.h"

static struct {
    PlatMutex lock;
    struct {
        uint32_t owner;   // 0: free
        uint32_t handle;  // 0: reserved, the host's create not back yet
        size_t bytes;
        uint32_t gen;     // bumped at each reservation: a create that finds another one there lost its slot
    } t[UI_TEX_MAX];
} T;   // zeroed: an unlocked lock (platform.h) and every slot free

static int held_locked(uint32_t owner, size_t *bytes) {
    int n = 0;
    *bytes = 0;
    for (int i = 0; i < UI_TEX_MAX; i++)
        if (T.t[i].owner == owner) n++, *bytes += T.t[i].bytes;
    return n;
}

static int find_locked(uint32_t owner, uint32_t handle) {
    for (int i = 0; handle && i < UI_TEX_MAX; i++)
        if (T.t[i].owner == owner && T.t[i].handle == handle) return i;
    return -1;
}

uint32_t ui_tex_create(uint32_t owner, int width, int height, const uint8_t *rgba, int row_bytes, int flags) {
    const UiTextures *h = ui_reg_textures();
    if (!owner || owner >= UI_OWNERS || !h->create || width <= 0 || height <= 0 || width > 8192 || height > 8192)
        return 0;
    size_t bytes = (size_t)width * (size_t)height * 4, have;
    int slot = -1;
    uint32_t gen = 0;
    plat_mutex_lock(&T.lock);
    if (held_locked(owner, &have) < UI_TEX_PER_OWNER && bytes <= UI_TEX_BYTES_PER_OWNER - have)
        for (int i = 0; i < UI_TEX_MAX && slot < 0; i++)
            if (!T.t[i].owner)
                slot = i, T.t[i].owner = owner, T.t[i].handle = 0, T.t[i].bytes = bytes, gen = ++T.t[i].gen;
    plat_mutex_unlock(&T.lock);
    if (slot < 0) return 0;
    uint32_t handle = h->create(width, height, rgba, row_bytes, flags);
    plat_mutex_lock(&T.lock);
    int gone = T.t[slot].owner != owner || T.t[slot].gen != gen;   // dropped while it was being made (its UI closed)
    if (!gone && handle) T.t[slot].handle = handle;
    else if (!gone) T.t[slot].owner = 0;
    plat_mutex_unlock(&T.lock);
    if (gone && handle && h->destroy) h->destroy(handle), handle = 0;
    return handle;
}

int ui_tex_update(uint32_t owner, uint32_t texture, const uint8_t *rgba, int row_bytes) {
    const UiTextures *h = ui_reg_textures();
    plat_mutex_lock(&T.lock);
    int mine = find_locked(owner, texture) >= 0;
    plat_mutex_unlock(&T.lock);
    return mine && h->update ? h->update(texture, rgba, row_bytes) : 0;
}

void ui_tex_destroy(uint32_t owner, uint32_t texture) {
    const UiTextures *h = ui_reg_textures();
    plat_mutex_lock(&T.lock);
    int i = find_locked(owner, texture);
    if (i >= 0) T.t[i].owner = 0, T.t[i].handle = 0, T.t[i].bytes = 0;
    plat_mutex_unlock(&T.lock);
    if (i >= 0 && h->destroy) h->destroy(texture);
}

uint32_t ui_tex_own(uint32_t owner, uint32_t texture) {
    if (owner == UI_OWNER_CORE || !texture) return texture;
    plat_mutex_lock(&T.lock);
    int mine = find_locked(owner, texture) >= 0;
    plat_mutex_unlock(&T.lock);
    return mine ? texture : 0;
}

void ui_tex_drop(uint32_t owner) {
    const UiTextures *h = ui_reg_textures();
    uint32_t gone[UI_TEX_MAX];
    int n = 0;
    if (!owner) return;
    plat_mutex_lock(&T.lock);
    for (int i = 0; i < UI_TEX_MAX; i++)
        if (T.t[i].owner == owner) {
            if (T.t[i].handle) gone[n++] = T.t[i].handle;
            T.t[i].owner = 0, T.t[i].handle = 0, T.t[i].bytes = 0;
        }
    plat_mutex_unlock(&T.lock);
    for (int i = 0; i < n && h->destroy; i++) h->destroy(gone[i]);
}

int ui_tex_count(uint32_t owner) {
    size_t bytes;
    plat_mutex_lock(&T.lock);
    int n = held_locked(owner, &bytes);
    plat_mutex_unlock(&T.lock);
    return n;
}
