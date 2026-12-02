// The themes a player can pick for the native UI (shell_themes.cpp): the built-in light and dark, and every mod with a
// theme of its own (mods/<folder>/theme.ini, our format, or theme.yaml, a Base16 scheme; ui/kit/theme/kit_theme_file.h).
// mkw.ini's [ui] theme holds "light", "dark" or "mod:<folder>"; shell_look.cpp ReadTheme draws with it.
#pragma once

#include <string>
#include <vector>

#include "kit_theme_file.h"

namespace shell {

struct ThemeChoice {
    std::string value; // what MKW_UI_THEME holds
    std::string name;  // what the settings row shows: the theme's own name, else its mod's folder
};

// The mods' themes, read again at most every two seconds (the settings row asks every frame). Built-ins not included.
const std::vector<ThemeChoice> &ModThemes();
// The theme a "mod:<folder>" value names, read now; false (and why in the log, once per value) when it cannot be used.
bool LoadModTheme(const std::string &value, kit::ThemeFile *out);

} // namespace shell
