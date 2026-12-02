// The mods' images in the start screen (shell_textures.h).
#include "shell_textures.h"

#include <cstring>
#include <mutex>
#include <vector>

#include "registry.h"

namespace shell {

namespace {

// As the plugin API's textures in the game (plugin_overlay.cpp): 64 of them, 8192 pixels a side.
enum { kMax = 64, kSide = 8192 };

struct Tex {
    uint32_t handle = 0; // 0: free
    int w = 0, h = 0;
    std::vector<uint8_t> pixels; // waiting for the UI thread; empty once uploaded
    bool dirty = false, dead = false;
    SDL_Texture *tex = nullptr; // the UI thread's
};

std::mutex g_lock;
Tex g_tex[kMax];
uint32_t g_next = 1;

Tex *Find(uint32_t handle) {
    if (!handle) return nullptr;
    for (Tex &t : g_tex)
        if (t.handle == handle && !t.dead) return &t;
    return nullptr;
}

void Copy(Tex &t, const uint8_t *rgba, int row_bytes) {
    t.pixels.resize(static_cast<size_t>(t.w) * static_cast<size_t>(t.h) * 4);
    for (int y = 0; y < t.h; y++) memcpy(&t.pixels[static_cast<size_t>(y) * static_cast<size_t>(t.w) * 4], rgba + static_cast<size_t>(y) * static_cast<size_t>(row_bytes), static_cast<size_t>(t.w) * 4);
    t.dirty = true;
}

uint32_t Create(int w, int h, const uint8_t *rgba, int row_bytes, int flags) {
    (void)flags;
    if (w <= 0 || h <= 0 || w > kSide || h > kSide || !rgba || row_bytes < w * 4) return 0;
    std::lock_guard<std::mutex> lock(g_lock);
    for (Tex &t : g_tex) {
        if (t.handle) continue;
        t.handle = g_next++;
        if (!g_next) g_next = 1;
        t.w = w, t.h = h;
        t.dead = false;
        Copy(t, rgba, row_bytes);
        return t.handle;
    }
    return 0;
}

int Update(uint32_t handle, const uint8_t *rgba, int row_bytes) {
    std::lock_guard<std::mutex> lock(g_lock);
    Tex *t = Find(handle);
    if (!t || !rgba || row_bytes < t->w * 4) return 0;
    Copy(*t, rgba, row_bytes);
    return 1;
}

void Destroy(uint32_t handle) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (Tex *t = Find(handle)) t->dead = true; // its SDL texture is the UI thread's to free
}

} // namespace

void TexturesInstall() {
    UiTextures hooks;
    hooks.create = Create, hooks.update = Update, hooks.destroy = Destroy;
    ui_reg_set_textures(&hooks);
}

void TexturesFrame(SDL_Renderer *ren) {
    std::lock_guard<std::mutex> lock(g_lock);
    for (Tex &t : g_tex) {
        if (!t.handle) continue;
        if (t.dead) {
            if (t.tex) SDL_DestroyTexture(t.tex);
            t = Tex();
            continue;
        }
        if (!t.dirty) continue;
        if (!t.tex) {
            t.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, t.w, t.h);
            if (t.tex) SDL_SetTextureBlendMode(t.tex, SDL_BLENDMODE_BLEND);
        }
        if (t.tex) SDL_UpdateTexture(t.tex, nullptr, t.pixels.data(), t.w * 4);
        t.pixels = std::vector<uint8_t>(); // a camera picture comes again every frame: keep no second copy
        t.dirty = false;
    }
}

ImTextureID TextureOf(uint32_t handle) {
    std::lock_guard<std::mutex> lock(g_lock);
    const Tex *t = Find(handle);
    return t && t->tex ? static_cast<ImTextureID>(reinterpret_cast<intptr_t>(t->tex)) : 0;
}

void TexturesFree() {
    ui_reg_set_textures(nullptr);
    std::lock_guard<std::mutex> lock(g_lock);
    for (Tex &t : g_tex) {
        if (t.tex) SDL_DestroyTexture(t.tex);
        t = Tex();
    }
}

} // namespace shell
