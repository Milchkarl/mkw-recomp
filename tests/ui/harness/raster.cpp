#include "raster.h"

#include <algorithm>
#include <cmath>

namespace uitest {
namespace {

struct Tex {
    const uint8_t* px = nullptr; // RGBA32
    int w = 0, h = 0;
};

struct Vtx {
    float x, y, u, v;
    float r, g, b, a; // 0..1, non-premultiplied
};

Vtx make_vtx(const ImDrawVert& s, ImVec2 off, ImVec2 scale) {
    Vtx d;
    d.x = (s.pos.x - off.x) * scale.x;
    d.y = (s.pos.y - off.y) * scale.y;
    d.u = s.uv.x;
    d.v = s.uv.y;
    d.r = (float)((s.col >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f;
    d.g = (float)((s.col >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f;
    d.b = (float)((s.col >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f;
    d.a = (float)((s.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
    return d;
}

// Bilinear sample with clamp-to-edge, texel centres at +0.5 (what the GPU back ends do with a linear sampler).
void sample(const Tex& t, float u, float v, float out[4]) {
    float fx = u * (float)t.w - 0.5f, fy = v * (float)t.h - 0.5f;
    float x0f = std::floor(fx), y0f = std::floor(fy);
    float tx = fx - x0f, ty = fy - y0f;
    int x0 = (int)x0f, y0 = (int)y0f;
    int xa = std::clamp(x0, 0, t.w - 1), xb = std::clamp(x0 + 1, 0, t.w - 1);
    int ya = std::clamp(y0, 0, t.h - 1), yb = std::clamp(y0 + 1, 0, t.h - 1);
    const uint8_t* p00 = t.px + ((size_t)ya * (size_t)t.w + (size_t)xa) * 4;
    const uint8_t* p10 = t.px + ((size_t)ya * (size_t)t.w + (size_t)xb) * 4;
    const uint8_t* p01 = t.px + ((size_t)yb * (size_t)t.w + (size_t)xa) * 4;
    const uint8_t* p11 = t.px + ((size_t)yb * (size_t)t.w + (size_t)xb) * 4;
    for (int c = 0; c < 4; c++) {
        float top = (float)p00[c] + ((float)p10[c] - (float)p00[c]) * tx;
        float bot = (float)p01[c] + ((float)p11[c] - (float)p01[c]) * tx;
        out[c] = (top + (bot - top) * ty) / 255.0f;
    }
}

// Edge function: positive on one side of a->b. Cross product of (b - a) and (p - a).
inline float edge(const Vtx& a, const Vtx& b, float px, float py) {
    return (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
}

// Top-left rule for a triangle wound so that its area is positive (edge() > 0 inside): an edge owns the pixels
// whose centre lies exactly on it when it is a top edge (horizontal, interior below) or a left edge (interior to
// its right). With y down and positive area the interior is on the side where edge() > 0.
inline bool top_left(const Vtx& a, const Vtx& b) {
    float dx = b.x - a.x, dy = b.y - a.y;
    return (dy == 0.0f && dx > 0.0f) || dy < 0.0f;
}

inline uint8_t to_u8(float v) {
    v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    return (uint8_t)(v * 255.0f + 0.5f);
}

void draw_tri(Image& img, const Tex& tex, Vtx a, Vtx b, Vtx c, int cx0, int cy0, int cx1, int cy1) {
    float area = edge(a, b, c.x, c.y);
    if (area == 0.0f || area != area)
        return;
    if (area < 0.0f) { // normalise the winding (ImGui emits both)
        std::swap(b, c);
        area = -area;
    }
    float minx = std::min({a.x, b.x, c.x}), maxx = std::max({a.x, b.x, c.x});
    float miny = std::min({a.y, b.y, c.y}), maxy = std::max({a.y, b.y, c.y});
    int x0 = std::max(cx0, (int)std::floor(minx - 0.5f)), x1 = std::min(cx1 - 1, (int)std::ceil(maxx - 0.5f));
    int y0 = std::max(cy0, (int)std::floor(miny - 0.5f)), y1 = std::min(cy1 - 1, (int)std::ceil(maxy - 0.5f));
    bool tl_ab = top_left(a, b), tl_bc = top_left(b, c), tl_ca = top_left(c, a);
    float inv = 1.0f / area;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float wc = edge(a, b, px, py), wa = edge(b, c, px, py), wb = edge(c, a, px, py);
            if (wa < 0.0f || wb < 0.0f || wc < 0.0f)
                continue;
            if ((wa == 0.0f && !tl_bc) || (wb == 0.0f && !tl_ca) || (wc == 0.0f && !tl_ab))
                continue;
            float la = wa * inv, lb = wb * inv, lc = wc * inv;
            float col[4] = {la * a.r + lb * b.r + lc * c.r, la * a.g + lb * b.g + lc * c.g,
                            la * a.b + lb * b.b + lc * c.b, la * a.a + lb * b.a + lc * c.a};
            if (tex.px) {
                float t[4];
                sample(tex, la * a.u + lb * b.u + lc * c.u, la * a.v + lb * b.v + lc * c.v, t);
                for (int k = 0; k < 4; k++)
                    col[k] *= t[k];
            }
            uint8_t* d = &img.rgba[((size_t)y * (size_t)img.w + (size_t)x) * 4];
            float sa = col[3], isa = 1.0f - sa;
            // Colour: SRC_ALPHA, ONE_MINUS_SRC_ALPHA. Alpha: ONE, ONE_MINUS_SRC_ALPHA (as ImGui's back ends).
            d[0] = to_u8(col[0] * sa + ((float)d[0] / 255.0f) * isa);
            d[1] = to_u8(col[1] * sa + ((float)d[1] / 255.0f) * isa);
            d[2] = to_u8(col[2] * sa + ((float)d[2] / 255.0f) * isa);
            d[3] = to_u8(sa + ((float)d[3] / 255.0f) * isa);
        }
    }
}

} // namespace

void raster_draw_data(const ImDrawData* dd, Image& img, ImU32 clear) {
    for (size_t i = 0; i < img.rgba.size(); i += 4) {
        img.rgba[i + 0] = (uint8_t)((clear >> IM_COL32_R_SHIFT) & 0xFF);
        img.rgba[i + 1] = (uint8_t)((clear >> IM_COL32_G_SHIFT) & 0xFF);
        img.rgba[i + 2] = (uint8_t)((clear >> IM_COL32_B_SHIFT) & 0xFF);
        img.rgba[i + 3] = (uint8_t)((clear >> IM_COL32_A_SHIFT) & 0xFF);
    }
    if (!dd || !dd->Valid)
        return;
    Tex tex;
    {
        unsigned char* px = nullptr;
        int w = 0, h = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        tex.px = px;
        tex.w = w;
        tex.h = h;
    }
    ImVec2 off = dd->DisplayPos, scale = dd->FramebufferScale;
    for (int n = 0; n < dd->CmdListsCount; n++) {
        const ImDrawList* cl = dd->CmdLists[n];
        const ImDrawVert* vb = cl->VtxBuffer.Data;
        const ImDrawIdx* ib = cl->IdxBuffer.Data;
        for (const ImDrawCmd& cmd : cl->CmdBuffer) {
            if (cmd.UserCallback) // callbacks are the back end's business; none in headless tests
                continue;
            // Scissor as the Vulkan back end sets it: integer offset, extent truncated.
            float mnx = (cmd.ClipRect.x - off.x) * scale.x, mny = (cmd.ClipRect.y - off.y) * scale.y;
            float mxx = (cmd.ClipRect.z - off.x) * scale.x, mxy = (cmd.ClipRect.w - off.y) * scale.y;
            if (mnx < 0.0f) mnx = 0.0f;
            if (mny < 0.0f) mny = 0.0f;
            if (mxx <= mnx || mxy <= mny)
                continue;
            int cx0 = (int)mnx, cy0 = (int)mny;
            int cx1 = std::min(img.w, cx0 + (int)(mxx - mnx)), cy1 = std::min(img.h, cy0 + (int)(mxy - mny));
            for (unsigned k = 0; k + 2 < cmd.ElemCount; k += 3) {
                const ImDrawIdx* t = ib + cmd.IdxOffset + k;
                const ImDrawVert* base = vb + cmd.VtxOffset;
                draw_tri(img, tex, make_vtx(base[t[0]], off, scale), make_vtx(base[t[1]], off, scale),
                         make_vtx(base[t[2]], off, scale), cx0, cy0, cx1, cy1);
            }
        }
    }
}

Image render_frame(int w, int h, ImU32 clear, void (*draw)(void*), void* user, void (*setup)(void*)) {
    // CreateContext makes the new context current only when none is: a caller's own context (a test bench) would get
    // this frame's settings. Switch to ours and give the caller's back at the end.
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2((float)w, (float)h);
    io.DeltaTime = 1.0f / 60.0f;
    if (setup)
        setup(user);
    if (io.Fonts->Fonts.Size == 0)
        io.Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int tw = 0, th = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &tw, &th);
    Image img(w, h);
    for (int frame = 0; frame < 2; frame++) {
        ImGui::NewFrame();
        if (draw)
            draw(user);
        ImGui::Render();
        if (frame == 1)
            raster_draw_data(ImGui::GetDrawData(), img, clear);
    }
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev);
    return img;
}

} // namespace uitest
