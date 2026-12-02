// Self-test of the headless ImGui rasteriser (tests/ui/harness/): a headless context draws shapes, text and a
// clipped rectangle with ImDrawList; each image is compared with a golden PNG.
// Usage: t_ui_raster GOLDEN_DIR OUT_DIR     (UPDATE_GOLDEN=1 rewrites the goldens)
#include <cstdio>
#include <string>

#include "golden.h"
#include "raster.h"

using namespace uitest;

static void draw_shapes(void*) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRectFilled(ImVec2(8, 8), ImVec2(72, 56), IM_COL32(220, 40, 40, 255));
    dl->AddRectFilled(ImVec2(80.5f, 8.5f), ImVec2(136, 56), IM_COL32(40, 200, 80, 255), 10.0f);
    dl->AddRect(ImVec2(144, 8), ImVec2(216, 56), IM_COL32(250, 250, 250, 255), 6.0f, 0, 2.0f);
    dl->AddCircleFilled(ImVec2(40, 100), 28.0f, IM_COL32(60, 120, 250, 255), 32);
    dl->AddCircle(ImVec2(108, 100), 28.0f, IM_COL32(250, 200, 40, 255), 0, 3.0f);
    dl->AddTriangleFilled(ImVec2(150, 128), ImVec2(214, 128), ImVec2(182, 76), IM_COL32(200, 60, 220, 255));
    dl->AddLine(ImVec2(8, 140), ImVec2(216, 150), IM_COL32(255, 255, 255, 255), 1.0f);
    // Per-vertex colour and alpha blending over what is below.
    dl->AddRectFilledMultiColor(ImVec2(8, 156), ImVec2(120, 188), IM_COL32(255, 0, 0, 255), IM_COL32(0, 255, 0, 255),
                                IM_COL32(0, 0, 255, 255), IM_COL32(255, 255, 0, 255));
    dl->AddRectFilled(ImVec2(80, 170), ImVec2(216, 200), IM_COL32(255, 255, 255, 128));
}

static void draw_text(void*) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddText(ImVec2(8, 8), IM_COL32(255, 255, 255, 255), "The quick brown fox 0123456789");
    dl->AddText(ImVec2(8, 28), IM_COL32(255, 200, 60, 255), "jumps over the lazy dog!? {}[]()");
    dl->AddText(ImGui::GetFont(), 26.0f, ImVec2(8, 52), IM_COL32(120, 200, 255, 255), "Scaled 26px");
    dl->AddText(ImVec2(8, 92), IM_COL32(255, 255, 255, 110), "Half transparent text");
}

static void draw_clip(void*) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(160, 96), IM_COL32(30, 30, 60, 255));
    dl->PushClipRect(ImVec2(20, 16), ImVec2(100, 60), true);
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(160, 96), IM_COL32(250, 120, 40, 255));
    dl->AddCircleFilled(ImVec2(100, 60), 40.0f, IM_COL32(40, 40, 40, 200), 24);
    dl->AddText(ImVec2(24, 30), IM_COL32(255, 255, 255, 255), "clipped text spills out");
    dl->PopClipRect();
}

static void no_aa(void*) { ImGui::GetStyle().AntiAliasedFill = false; }

// Two triangles sharing a diagonal: the fill rule must leave no gap and no double blend at 50% alpha.
static void draw_fill_rule(void*) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < 4; i++) {
        float x = 4.0f + (float)i * 28.0f, y = 4.0f;
        dl->AddTriangleFilled(ImVec2(x, y), ImVec2(x + 24, y), ImVec2(x, y + 24), IM_COL32(255, 255, 255, 128));
        dl->AddTriangleFilled(ImVec2(x + 24, y), ImVec2(x + 24, y + 24), ImVec2(x, y + 24), IM_COL32(255, 255, 255, 128));
        y += 28.0f;
        dl->AddTriangleFilled(ImVec2(x + 0.5f, y + 0.5f), ImVec2(x + 24.5f, y + 0.5f), ImVec2(x + 0.5f, y + 24.5f),
                              IM_COL32(255, 0, 0, 128));
        dl->AddTriangleFilled(ImVec2(x + 24.5f, y + 0.5f), ImVec2(x + 24.5f, y + 24.5f), ImVec2(x + 0.5f, y + 24.5f),
                              IM_COL32(255, 0, 0, 128));
    }
}

// Not a golden: the rule checked directly. Pixels on the shared edge are blended exactly once.
static int check_fill_rule_once() {
    Image img = render_frame(120, 64, IM_COL32(0, 0, 0, 255), draw_fill_rule, nullptr, no_aa);
    for (int y = 4; y < 28; y++)
        for (int x = 4; x < 28; x++) {
            // Integer-aligned square of two half-alpha white triangles: every pixel is 128 (one blend), never 192.
            int v = img.rgba[((size_t)y * (size_t)img.w + (size_t)x) * 4];
            if (v != 128) {
                std::printf("FAIL fill rule: pixel (%d,%d) = %d, expected 128\n", x, y, v);
                return 1;
            }
        }
    std::printf("ok fill rule (shared edge blended once)\n");
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s GOLDEN_DIR OUT_DIR\n", argv[0]);
        return 2;
    }
    std::string gold = argv[1], out = argv[2];
    int fails = 0;
    const ImU32 bg = IM_COL32(24, 24, 32, 255);
    struct Case {
        const char* name;
        int w, h;
        void (*fn)(void*);
        void (*setup)(void*);
    } cases[] = {
        {"raster_shapes", 224, 208, draw_shapes, nullptr},
        {"raster_text", 256, 112, draw_text, nullptr},
        {"raster_clip", 160, 96, draw_clip, nullptr},
        {"raster_fill_rule", 120, 64, draw_fill_rule, no_aa},
    };
    for (const Case& c : cases) {
        Image img = render_frame(c.w, c.h, bg, c.fn, nullptr, c.setup);
        // Rendering twice must give the same bytes (no state, no randomness).
        Image again = render_frame(c.w, c.h, bg, c.fn, nullptr, c.setup);
        if (img.rgba != again.rgba) {
            std::printf("FAIL %s: two renders differ\n", c.name);
            fails++;
            continue;
        }
        if (!golden_check(gold, out, c.name, img))
            fails++;
    }
    fails += check_fill_rule_once();
    std::printf(fails ? "FAILED %d\n" : "ok\n", fails);
    return fails ? 1 : 0;
}
