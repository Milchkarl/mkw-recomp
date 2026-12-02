// The look both hosts of the native UI take from the settings (shell_look.cpp): the theme (ui_theme, ui_contrast) and
// the kit's fonts for the menu language. The start screen (shell_host.cpp) puts them in its own atlas, the in-game
// overlay (ui/overlay) in the menu's, beside the menu's own font.
#pragma once

#include <cstdint>
#include <vector>

#include "imgui.h"
#include "kit.h"

namespace shell {

// The theme of mkw.ini's [ui] (MKW_UI_THEME light | dark, MKW_UI_CONTRAST low | normal | high | higher) into ui, when
// the settings changed since *seen (cfg_version; start it at ~0u).
void ReadTheme(kit::Ui &ui, unsigned *seen);

// What a font set built for a menu language needs alive for as long as its atlas.
struct MenuFonts {
    const char *lang = nullptr;       // the menu language the bakes were made for (menu_lang()'s pointer)
    std::vector<uint8_t> system_font; // a Japanese, Korean, Chinese or Thai menu: the system's font
    ImVector<ImWchar> system_ranges;
    bool merged = false;              // the system's font is in the bakes
};

// Adds the kit's bakes at `scale` for the menu language to `atlas` (the host builds it and makes its texture): Nunito,
// the Arabic or Devanagari glyphs those catalogs are written with, and for a Japanese, Korean, Chinese or Thai menu
// the glyphs of that catalog from the system's font (Nunito has none; without that font those menus show boxes, as
// the classic one's). cjk false: without the system font (an atlas that did not fit a texture with it). max_bake_scale: the
// largest scale the bakes are made at (a larger picture draws them scaled up), 0 the kit's own 1.5. NULL when the
// fonts cannot be made; free the set with kit::FreeFonts.
kit::FontSet *AddMenuFonts(ImFontAtlas *atlas, float scale, bool cjk, MenuFonts *keep, float max_bake_scale = 0);

} // namespace shell
