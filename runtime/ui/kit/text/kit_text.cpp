// The UI kit's fonts and text helpers (kit_text.h).
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/kit.cpp, commit 77bbef6), released under MIT in
// this repo by its author.
#include "kit_text.h"

#include <cfloat>
#include <cmath>
#include <cstring>

// The atlas is baked per size with 1.91's API; 1.92 rewrote fonts (dynamic atlas, ImTextureRef): port, do not bump.
static_assert(IMGUI_VERSION_NUM >= 19100 && IMGUI_VERSION_NUM < 19200, "the UI kit's font baking is written for Dear ImGui 1.91.x");

namespace kit {

ImU32 Col(uint32_t argb, float alpha) {
    const float a = static_cast<float>(argb >> 24) * (alpha < 0 ? 0 : alpha > 1 ? 1 : alpha);
    return IM_COL32((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF, static_cast<int>(a + 0.5f));
}

ImVec2 Measure(ImFont *font, float em, float s, const char *text, const char *end) {
    if (!font || !text) return ImVec2(0, 0);
    return font->CalcTextSizeA(Px(em, s), FLT_MAX, 0, text, end);
}

std::vector<std::pair<const char *, const char *>> Wrap(ImFont *font, float size, const std::string &text, float width) {
    std::vector<std::pair<const char *, const char *>> lines;
    const char *at = text.c_str(), *end = at + text.size();
    if (!font) {
        lines.emplace_back(at, end);
        return lines;
    }
    const float scale = size / font->FontSize;
    // each paragraph (a line break of the text) on lines of its own; ImGui's word wrap does not break at '\n' itself
    while (at <= end) {
        const char *para_end = static_cast<const char *>(memchr(at, '\n', static_cast<size_t>(end - at)));
        if (!para_end) para_end = end;
        if (para_end == at) lines.emplace_back(at, at); // an empty paragraph: an empty line
        while (at < para_end) {
            const char *cut = font->CalcWordWrapPositionA(scale, at, para_end, width);
            if (cut <= at) cut = at + 1; // a glyph wider than the line: one per line
            const char *line_end = cut;
            while (line_end > at && line_end[-1] == ' ') --line_end;
            lines.emplace_back(at, line_end);
            at = cut;
            while (at < para_end && *at == ' ') ++at;
        }
        if (para_end == end) break;
        at = para_end + 1;
    }
    if (lines.empty()) lines.emplace_back(text.c_str(), text.c_str());
    return lines;
}

std::string Trim(ImFont *font, float size, const std::string &text, float width) {
    if (!font || font->CalcTextSizeA(size, FLT_MAX, 0, text.c_str()).x <= width) return text;
    std::string cut = text;
    while (!cut.empty()) {
        size_t n = cut.size() - 1;
        while (n > 0 && (static_cast<unsigned char>(cut[n]) & 0xC0) == 0x80) --n;
        cut.resize(n);
        const std::string shown = cut + "\xE2\x80\xA6";
        if (font->CalcTextSizeA(size, FLT_MAX, 0, shown.c_str()).x <= width) return shown;
    }
    return "\xE2\x80\xA6";
}

// ---------------------------------------------------------------- the fonts
namespace {

// Latin with Latin-1 and Extended-A (Polish, Turkish, Czech...), the Romanian letters, Cyrillic with the Ukrainian Ґ,
// the general punctuation (… – — “ ” •), €, ™ and the arrows. Not CJK nor Thai (Nunito has neither: FontSpec.fallbacks).
const ImWchar kRanges[] = {0x0020, 0x017F, 0x0218, 0x021B, 0x0400, 0x045F, 0x0490, 0x0491, 0x2010, 0x2027, 0x2030, 0x203A,
                           0x20AC, 0x20AC, 0x2122, 0x2122, 0x2190, 0x2193, 0};

struct Want {
    Weight weight;
    float em;
};
// Every size and weight the kit's widgets draw, each baked at its own size (none is drawn scaled from another bake
// below max_bake_scale). A size missing here still draws, from the next larger bake.
const Want kWants[] = {
    {Weight::Regular, 21},   // Text.Small
    {Weight::Regular, 24},   // a toast's body, the keyboard's rule
    {Weight::Regular, 25},   // Text.Caption: a row's caption, a note
    {Weight::Regular, 27},   // a modal's body
    {Weight::Regular, 28},   // SectionHeader
    {Weight::Regular, 30},   // Text.Body, a binding's cell, a text field
    {Weight::Regular, 32},   // a row's label and value, the sidebar list
    {Weight::Regular, 34},   // a modal's title and Bottom button, the hint labels
    {Weight::Regular, 38},   // the keyboard's text
    {Weight::Regular, 42},   // PageHeader's title
    {Weight::SemiBold, 23},  // the sidebar's group heading, a tile's subtitle
    {Weight::SemiBold, 24},  // the keyboard's title line
    {Weight::SemiBold, 25},  // a settings group's heading
    {Weight::SemiBold, 26},  // the keyboard's Space
    {Weight::SemiBold, 27},  // a modal's warning paragraph
    {Weight::SemiBold, 28},  // a dock button's caption
    {Weight::SemiBold, 30},  // a button
    {Weight::SemiBold, 34},  // Text.Heading
    {Weight::SemiBold, 36},  // a key of the keyboard
    {Weight::SemiBold, 42},  // Text.Title
    {Weight::Bold, 19},      // a tile's footer pill
    {Weight::Bold, 22},      // a tile's badge
    {Weight::Bold, 28},      // a toast's title
    {Weight::Bold, 30},      // a document's bold in Text.Body (kit_doc.h)
    {Weight::Bold, 34},      // a document's bold in its headings
    {Weight::Bold, 42},      // the What's new page's version numbers
    {Weight::ExtraBold, 22}, // a key cap of the hint bar
    {Weight::ExtraBold, 26}, // a pad button's letter of the hint bar
    {Weight::ExtraBold, 38}, // a tile's title
    {Weight::ExtraBold, 56}, // Text.Display
};

ImFont *AddFace(FontSet &set, const FontSpec &spec, Weight weight, float px, const ImWchar *ranges) {
    FontData face = spec.faces[static_cast<int>(weight)];
    if (!face.data || !face.size) face = EmbeddedNunito(weight);
    ImFont *font = nullptr;
    if (face.data && face.size >= 1024) {
        ImFontConfig config;
        config.FontDataOwnedByAtlas = false; // the caller's bytes
        config.OversampleH = 1;              // baked at the size drawn, snapped to pixels: as sharp, a quarter of the memory
        config.OversampleV = 1;
        config.PixelSnapH = true;
        font = set.atlas->AddFontFromMemoryTTF(const_cast<void *>(face.data), static_cast<int>(face.size), px, &config, ranges);
    }
    if (!font) {
        set.nunito = false;
        return set.atlas->AddFontDefault();
    }
    for (const FontFallback &fb : spec.fallbacks) {
        if (!fb.font.data || fb.font.size < 1024 || !fb.ranges) continue;
        ImFontConfig merge;
        merge.MergeMode = true;
        merge.FontDataOwnedByAtlas = false;
        merge.OversampleH = 1;
        merge.OversampleV = 1;
        merge.PixelSnapH = true;
        merge.GlyphOffset.y = fb.offset_y * px;
        set.atlas->AddFontFromMemoryTTF(const_cast<void *>(fb.font.data), static_cast<int>(fb.font.size), px * fb.size_scale, &merge, fb.ranges);
    }
    return font;
}

} // namespace

FontSet *BuildFonts(const FontSpec &spec) {
    FontSet *set = new FontSet;
    set->owns_atlas = spec.atlas == nullptr;
    set->atlas = spec.atlas ? spec.atlas : new ImFontAtlas;
    if (set->owns_atlas) set->atlas->Flags |= ImFontAtlasFlags_NoMouseCursors; // the hosts draw their own cursor
    set->nunito = true;
    const float s = spec.scale < 0.5f ? 0.5f : spec.scale;
    const float cap = spec.max_bake_scale < 0.5f ? 0.5f : spec.max_bake_scale;
    set->scale = s;
    set->bake_scale = s > cap ? cap : s;
    const ImWchar *ranges = spec.ranges ? spec.ranges : kRanges;
    for (const Want &w : kWants) set->bakes.push_back({w.weight, w.em, AddFace(*set, spec, w.weight, Px(w.em, set->bake_scale), ranges)});
    if (set->owns_atlas && !set->atlas->Build()) {
        FreeFonts(set);
        return nullptr;
    }
    return set;
}

void FreeFonts(FontSet *set) {
    if (!set) return;
    if (set->owns_atlas) delete set->atlas;
    delete set;
}

ImFont *FontFor(const FontSet *set, Weight weight, float em) {
    if (!set) return nullptr;
    ImFont *best = nullptr, *largest = nullptr, *any = nullptr;
    float best_em = FLT_MAX, largest_em = 0;
    for (const FontSet::Bake &b : set->bakes) {
        if (!b.font) continue;
        if (!any) any = b.font;
        if (b.weight != weight) continue;
        if (std::fabs(b.em - em) < 0.01f) return b.font;
        if (b.em >= em && b.em < best_em) best = b.font, best_em = b.em;
        if (b.em > largest_em) largest = b.font, largest_em = b.em;
    }
    return best ? best : largest ? largest : any;
}

} // namespace kit
