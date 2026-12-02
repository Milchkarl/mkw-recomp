// Headless CPU rasteriser of Dear ImGui draw data, for golden-image tests of the UI kit (no GPU, no backend).
// Deterministic: single thread, plain float math, no SIMD paths. Build with -ffp-contract=off.
#pragma once

#include <cstdint>
#include <vector>

#include "imgui.h"

namespace uitest {

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba; // w * h * 4, row 0 on top, non-premultiplied
    Image() = default;
    Image(int w_, int h_) : w(w_), h(h_), rgba((size_t)w_ * (size_t)h_ * 4, 0) {}
};

// Fills `img` with `clear` (0xAABBGGRR as IM_COL32) and draws every command of `dd` over it. Textures: every
// command samples the font atlas of the current context (the kit has no other texture in headless tests).
void raster_draw_data(const ImDrawData* dd, Image& img, ImU32 clear);

// Creates a context with no backend, builds the default font atlas, runs two frames of `draw` (the first lets
// windows size themselves) and rasterises the second one into a w x h image. The context is destroyed on return.
// `draw` runs between NewFrame and Render: use ImGui::GetBackgroundDrawList(), or windows and widgets.
// `setup` (may be null) runs once after CreateContext and before the font atlas is built: add fonts, set the style.
Image render_frame(int w, int h, ImU32 clear, void (*draw)(void*), void* user, void (*setup)(void*) = nullptr);

} // namespace uitest
