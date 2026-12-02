// The UI kit's fonts and text helpers: Nunito in four weights (embedded, kit_fonts_data.cpp) baked at every size the
// kit draws, a hook to merge fallback fonts (CJK, Arabic...) into each bake, and measure / wrap / trim.
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/kit.h, commit 77bbef6), released under MIT in
// this repo by its author. Changed here: no global font set (the Ui instance holds the one it draws with), the faces
// and fallbacks are injectable, and the bakes can go into an atlas the host owns.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "imgui.h"

namespace kit {

constexpr float kLine = 1.364f; // Nunito's line spacing (hhea 1011 + 353 per 1000): the line height of a font size

// 0xAARRGGBB to ImGui's colour, with an opacity over it.
ImU32 Col(uint32_t argb, float alpha = 1.0f);
// A font size in stage units (the em) as ImGui's size (the line height) in pixels at scale `s`.
inline float Px(float em, float s) { return em * kLine * s; }

enum class Weight : uint8_t { Regular, SemiBold, Bold, ExtraBold };

struct FontData {
    const void *data = nullptr; // a TTF, kept alive by the caller for as long as the atlas
    size_t size = 0;
};
// The embedded Nunito face of a weight (SIL OFL 1.1, ui/fonts/LICENSE-Nunito.txt).
FontData EmbeddedNunito(Weight weight);

// A font merged into every bake for the glyphs Nunito lacks. The ranges must outlive the atlas build.
struct FontFallback {
    FontData font;
    const ImWchar *ranges = nullptr;
    float size_scale = 1; // drawn this much larger than Nunito beside it
    float offset_y = 0;   // lowered by this fraction of the pixel size
};

struct FontSpec {
    float scale = 1;            // pixels per stage unit (target height / 1080)
    float max_bake_scale = 1.5f; // larger targets draw the 1.5x bakes scaled up (a 4K atlas stays small)
    // Where the bakes go. NULL: an atlas of the set's own, built here (on any thread: no ImGui context is touched);
    // hand it to ImGui::CreateContext. Else the host's atlas (io.Fonts): the fonts are added, the host builds it.
    // Either way the draw list the kit draws on must belong to a context that uses this atlas.
    ImFontAtlas *atlas = nullptr;
    FontData faces[4];                   // by Weight; empty: the embedded Nunito
    const ImWchar *ranges = nullptr;     // NULL: Latin, Latin Extended-A, Cyrillic, punctuation, arrows
    std::vector<FontFallback> fallbacks; // TODO(native-ui): the Noto CJK subsets and the menu's Arabic / Devanagari go here
};

struct FontSet {
    struct Bake {
        Weight weight;
        float em;
        ImFont *font = nullptr;
    };
    ImFontAtlas *atlas = nullptr;
    bool owns_atlas = false;
    std::vector<Bake> bakes;
    float scale = 1;      // the scale it was asked for
    float bake_scale = 1; // the scale the bakes were made at (at most max_bake_scale)
    bool nunito = false;  // false: a face could not be read, ImGui's own font stands in for it
};

// NULL when the atlas cannot be built.
FontSet *BuildFonts(const FontSpec &spec);
void FreeFonts(FontSet *set);
// The baked font to draw `em` of that weight with: the bake of that size, else the nearest larger one (drawn scaled
// down), else the largest. NULL only for an empty set.
ImFont *FontFor(const FontSet *set, Weight weight, float em);

ImVec2 Measure(ImFont *font, float em, float s, const char *text, const char *end = nullptr);
// The lines of `text` wrapped at `width` pixels, at word breaks; a '\n' starts a new line. The pairs point into `text`.
std::vector<std::pair<const char *, const char *>> Wrap(ImFont *font, float size, const std::string &text, float width);
// As much of `text` as fits in `width` pixels, then "…".
std::string Trim(ImFont *font, float size, const std::string &text, float width);

} // namespace kit
