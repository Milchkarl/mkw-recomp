// Whose each of the mods' UI textures is (registry_tex.c): MkwUiApi.texture_create / _update / _destroy go through here,
// so a mod updates, destroys and draws only its own textures, within a quota, and they are freed when its UI closes or
// faults. The textures themselves are the host's (ui_reg_set_textures).
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    UI_TEX_MAX = 128,         // handles tracked, every owner's
    UI_TEX_PER_OWNER = 32,    // textures one mod may hold
};
#define UI_TEX_BYTES_PER_OWNER ((size_t)64 << 20)   // RGBA8 pixels one mod may hold

// 0 when refused: no host textures, a bad size, owner's quota full, or the host refused it.
uint32_t ui_tex_create(uint32_t owner, int width, int height, const uint8_t *rgba, int row_bytes, int flags);
int ui_tex_update(uint32_t owner, uint32_t texture, const uint8_t *rgba, int row_bytes);   // 0: not owner's
void ui_tex_destroy(uint32_t owner, uint32_t texture);                                      // not owner's: nothing
// texture when owner holds it (or owner is the runtime's own, UI_OWNER_CORE), else 0: what a descriptor or a canvas's
// command may name.
uint32_t ui_tex_own(uint32_t owner, uint32_t texture);
void ui_tex_drop(uint32_t owner);   // every texture of owner's, destroyed (its UI closed or faulted)
int ui_tex_count(uint32_t owner);   // for the tests

#ifdef __cplusplus
}
#endif
