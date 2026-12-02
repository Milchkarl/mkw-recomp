// The mods' images in the start screen (shell_textures.cpp): what MkwUiApi.texture_create hands over (RGBA8, from
// any thread) kept until the UI thread makes an SDL texture of it, and the handle a descriptor or a canvas's command
// names resolved to that texture. In the game the same handles are the plugin API's Vulkan textures; here there is
// only SDL's renderer.
#pragma once

#include <SDL3/SDL.h>
#include <cstdint>

#include "imgui.h"

namespace shell {

void TexturesInstall();                // the registry's texture hooks (registry.h ui_reg_set_textures)
void TexturesFrame(SDL_Renderer *ren); // the UI thread, each frame: uploads what is new or changed, frees what went
ImTextureID TextureOf(uint32_t handle); // 0 for one that is unknown or not uploaded yet
void TexturesFree();                   // before the renderer goes

} // namespace shell
