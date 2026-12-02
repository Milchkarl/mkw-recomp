// The native UI's theme and fonts from the settings (shell_look.h), for the start screen and the in-game overlay.
#include "shell_look.h"

#include <string>

#include "shell_themes.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "cfg.h"
#include "platform/platform.h"
#include "ui_text.h"
}

// Noto Sans Arabic Medium and the Devanagari syllables (SIL OFL 1.1, ui/fonts/LICENSE-NotoSansArabic.txt and
// LICENSE-NotoSansDevanagari.txt), as ui/menu/menu_look.cpp merges them into the menu's font: the Arabic and Hindi
// catalogs are written with these glyphs (tools/i18n/arabic.py, devanagari.py), and every language list names both in
// their own script. The path is relative to this file: #embed does not search the -I directories.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions" // #embed in C++
static const unsigned char kArabicTtf[] = {
#embed "../../fonts/NotoSansArabic-Medium.ttf"
};
static const unsigned char kDevanagariTtf[] = {
#embed "../../fonts/NotoSansDevanagari-Syllables-Medium.ttf"
};
#pragma clang diagnostic pop
static_assert(sizeof kArabicTtf > 10000, "NotoSansArabic-Medium.ttf not embedded");
static_assert(sizeof kDevanagariTtf > 10000, "NotoSansDevanagari-Syllables-Medium.ttf not embedded");

namespace shell {

namespace {

// The kit's own ranges with Vietnamese (the horned O and U, Latin Extended Additional): a menu language Nunito has.
const ImWchar kLatin[] = {0x0020, 0x017F, 0x01A0, 0x01B0, 0x0218, 0x021B, 0x0400, 0x045F, 0x0490, 0x0491, 0x1EA0, 0x1EF9, 0x2010, 0x2027,
                          0x2030, 0x203A, 0x20AC, 0x20AC, 0x2122, 0x2122, 0x2190, 0x2193, 0};
const ImWchar kArabic[] = {0x060C, 0x060C, 0x061B, 0x061B, 0x061F, 0x061F, 0x0640, 0x0640, 0x066A, 0x066A, 0xFE70, 0xFEFC, 0};
const ImWchar kDevanagari[] = {0xF100, 0xF7FF, 0};

} // namespace

void ReadTheme(kit::Ui &ui, unsigned *seen) {
    const unsigned version = cfg_version();
    if (version == *seen) return;
    *seen = version;
    const char *theme = cfg_value("MKW_UI_THEME"), *contrast = cfg_value("MKW_UI_CONTRAST");
    const kit::Contrast step = !strcmp(contrast, "low")      ? kit::Contrast::Low
                               : !strcmp(contrast, "high")   ? kit::Contrast::High
                               : !strcmp(contrast, "higher") ? kit::Contrast::Higher
                                                             : kit::Contrast::Normal;
    // a mod's theme ("mod:<folder>", shell_themes.h) over the built-in one it names as its base; read again on every
    // settings change, so a theme edited while the screen is open shows at the next change
    kit::ThemeFile file;
    if (!strncmp(theme, "mod:", 4) && LoadModTheme(theme, &file)) {
        ui.theme = kit::MakeTheme(file, step);
        return;
    }
    const kit::Scheme scheme = !strcmp(theme, "dark") ? kit::Scheme::Dark : kit::Scheme::Light;
    ui.theme = kit::Theme(scheme, step);
}

kit::FontSet *AddMenuFonts(ImFontAtlas *atlas, float scale, bool cjk, MenuFonts *keep, float max_bake_scale) {
    keep->lang = menu_lang();
    keep->merged = false;
    kit::FontSpec spec;
    spec.scale = scale;
    spec.atlas = atlas;
    spec.ranges = kLatin;
    if (max_bake_scale > 0) spec.max_bake_scale = max_bake_scale;
    kit::FontFallback arabic;
    arabic.font = {kArabicTtf, sizeof kArabicTtf}, arabic.ranges = kArabic, arabic.size_scale = 1.3f, arabic.offset_y = 0.12f;
    kit::FontFallback devanagari;
    devanagari.font = {kDevanagariTtf, sizeof kDevanagariTtf}, devanagari.ranges = kDevanagari, devanagari.size_scale = 1.15f, devanagari.offset_y = 0.12f;
    // only for their own menu language: 1800 syllables in each of the kit's 27 bakes made the atlas 4096 x 8192 for
    // every player (29/11/2026); the price is that the language list names Arabic and Hindi in boxes elsewhere
    if (!strcmp(keep->lang, "ar")) spec.fallbacks.push_back(arabic);
    if (!strcmp(keep->lang, "hi")) spec.fallbacks.push_back(devanagari), spec.max_bake_scale = std::min(spec.max_bake_scale, 1.0f);
    keep->system_font.clear();
    static const char *const kSystem[] = {"ja", "ko", "zh-Hans", "zh-Hant", "th"};
    for (const char *lang : kSystem) {
        char path[512];
        uint64_t size = 0;
        if (!cjk || strcmp(lang, keep->lang) || !plat_font_path(lang, path, sizeof path)) continue;
        uint8_t *data = plat_file_read(path, &size);
        if (!data) continue;
        keep->system_font.assign(data, data + size);
        free(data);
        ImFontGlyphRangesBuilder b;
        for (int id = 0; id < UI_TEXT_COUNT; id++) b.AddText(ui_text_in(keep->lang, static_cast<UiTextId>(id)));
        keep->system_ranges.clear();
        b.BuildRanges(&keep->system_ranges);
        kit::FontFallback system;
        system.font = {keep->system_font.data(), keep->system_font.size()}, system.ranges = keep->system_ranges.Data;
        spec.fallbacks.push_back(system);
        spec.max_bake_scale = std::min(spec.max_bake_scale, 1.0f); // a thousand glyphs in every bake: the atlas stays within a texture
        keep->merged = true;
    }
    return kit::BuildFonts(spec);
}

} // namespace shell
