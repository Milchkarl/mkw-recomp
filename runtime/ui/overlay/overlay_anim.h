// The in-game overlay's opening and closing: where the game's picture is on its way into the Game tab's tile and
// back, and how opaque each part of the overlay is meanwhile. Pure functions of one number `at` (0..1), no clock, no
// drawing: the view (overlay_view.cpp) draws from them and a test checks them.
//
// The recipe is MKWMP's launcher's overlay mode (github.com/anarqz/mkwmp, launcher/src/Mkwmp.App/MainWindow.Overlay.cs,
// commit 77bbef6: the game's picture shrinking into the Play tile in 480 ms and growing back in 350 ms), released
// under MIT in this repo by its author. Changed here: the tile shows the live picture, so the tile fades in with the
// rest of its tab instead of on its own; and without a picture to move (an HDR10 swapchain) everything only fades.
#pragma once

#include "imgui.h"
#include "kit.h"

namespace overlay {

constexpr float kOpenMs = 480, kReturnMs = 350; // with the picture
constexpr float kFadeInMs = 200, kFadeOutMs = 160; // without it
constexpr float kTravel = 0.8f;   // the picture is at the tile by then, 2 % small, and settles over the rest
constexpr float kDim = 0.92f;     // the ground's opacity without a picture: the game stays dimly behind
constexpr float kCard = 0.34f;    // no tile to go to (another tab is shown): a centred card this wide of the stage

inline kit::Rect LerpRect(const kit::Rect &a, const kit::Rect &b, float t) {
    return kit::Rect{kit::Lerp(a.x0, b.x0, t), kit::Lerp(a.y0, b.y0, t), kit::Lerp(a.x1, b.x1, t), kit::Lerp(a.y1, b.y1, t)};
}
inline kit::Rect ScaleRect(const kit::Rect &r, float k) {
    const float cx = (r.x0 + r.x1) / 2, cy = (r.y0 + r.y1) / 2, hw = r.W() / 2 * k, hh = r.H() / 2 * k;
    return kit::Rect{cx - hw, cy - hh, cx + hw, cy + hh};
}

// The centred card the picture goes to and comes from while no tile is on screen, in the shape of the picture.
inline kit::Rect CardRect(float stage_w, float stage_h, const kit::Rect &full) {
    const float w = stage_w * kCard, h = full.W() > 0 ? w * full.H() / full.W() : w * 9 / 16;
    return kit::Rect{(stage_w - w) / 2, (stage_h - h) / 2, (stage_w + w) / 2, (stage_h + h) / 2};
}

struct PictureAt {
    kit::Rect r;      // stage units
    float radius = 0; // of its corners
    float alpha = 1;
};

// Opening: from `full` (where the game shows its picture) to `target` (the tile), arriving 2 % small and settling;
// the corners round as it goes; it fades at the end over the tile, which shows the same picture.
inline PictureAt OpenPicture(float at, const kit::Rect &full, const kit::Rect &target, float corner) {
    const float move = kit::EaseOutCubic(at / kTravel);
    const float settle = 0.98f + 0.02f * kit::EaseOutCubic((at - kTravel) / (1 - kTravel));
    PictureAt p;
    p.r = LerpRect(full, ScaleRect(target, settle), move);
    p.radius = corner * move;
    p.alpha = 1 - kit::Smooth((at - 0.82f) / 0.18f);
    return p;
}

// Closing: from the tile back to the game's own place.
inline PictureAt ReturnPicture(float at, const kit::Rect &full, const kit::Rect &target, float corner) {
    const float move = kit::EaseInOutCubic(at);
    PictureAt p;
    p.r = LerpRect(target, full, move);
    p.radius = corner * (1 - move);
    p.alpha = kit::Smooth(at / 0.12f);
    return p;
}

// How opaque each part is: the ground (the page's background over the game), the tab bar, the tab's content, the
// hint bar.
struct Parts {
    float ground = 1, tabs = 1, content = 1, hints = 1;
};

inline Parts OpenParts(float at, bool picture) {
    Parts p;
    if (!picture) {
        const float a = kit::Smooth(at);
        p.ground = kDim * a, p.tabs = p.content = p.hints = a;
        return p;
    }
    p.ground = kit::Smooth(at / 0.06f); // at once: the picture on top is the game from here on
    p.tabs = kit::EaseOutCubic((at - 0.08f) / 0.46f);
    p.content = kit::EaseOutCubic((at - 0.14f) / 0.44f);
    p.hints = kit::EaseOutCubic((at - 0.32f) / 0.48f);
    return p;
}

inline Parts ReturnParts(float at, bool picture) {
    Parts p;
    if (!picture) {
        const float a = 1 - kit::Smooth(at);
        p.ground = kDim * a, p.tabs = p.content = p.hints = a;
        return p;
    }
    p.tabs = p.content = p.hints = 1 - kit::EaseInCubic(at / 0.6f);
    p.ground = 1 - kit::Smooth((at - 0.85f) / 0.15f); // the picture covers nearly all of it by then
    return p;
}

// The part of a picture pic_w x pic_h that a box of another shape shows, cropped to fill it (as the kit's tile).
inline void CropToFill(float pic_w, float pic_h, const kit::Rect &box, ImVec2 *uv0, ImVec2 *uv1) {
    *uv0 = ImVec2(0, 0), *uv1 = ImVec2(1, 1);
    if (pic_w <= 0 || pic_h <= 0 || box.W() <= 0 || box.H() <= 0) return;
    const float shape = box.W() / box.H(), pic = pic_w / pic_h;
    if (pic > shape) uv0->x = (1 - shape / pic) / 2, uv1->x = 1 - uv0->x;
    else if (pic < shape) uv0->y = (1 - pic / shape) / 2, uv1->y = 1 - uv0->y;
}

} // namespace overlay
