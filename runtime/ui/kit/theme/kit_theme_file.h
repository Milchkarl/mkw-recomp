// A theme a player or the community writes (kit_theme_file.cpp): a mod's theme.ini (ours: [theme], [colors], [shape])
// or a Base16 scheme (theme.yaml: base00..base0F), read from its text into a palette and shapes over the built-in
// light or dark theme. Pure: no files, the host reads them (ui/shell/host/shell_themes.cpp). What the file leaves out is
// the base's; what it gets wrong (an unknown key, a colour that is not one, a size out of range) is skipped and told in
// `warnings`, never a broken screen. The contrast steps (Contrast) still apply on top, with the text at 4.5:1.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "kit_theme.h"

namespace kit {

struct ThemeFile {
    std::string name, author;        // empty when the file names none (the host puts the mod's folder)
    Scheme base = Scheme::Light;     // the built-in theme under it
    Palette pal = BasePalette(Scheme::Light);
    Metrics shape;                   // Metrics() with the file's [shape] keys
    std::vector<std::string> warnings;
};

// Our format: INI, `key = value`, `;` or `#` starts a comment. [theme] name, author, base = light | dark (first: the
// colours below start from it); [colors] any Palette field as #RRGGBB or #AARRGGBB; [shape] the radii, ring and
// outline sizes (ShapeKeys). false: nothing usable (no [colors] or [shape] key read).
bool ParseThemeIni(std::string_view text, ThemeFile *out);
// A Base16 scheme (tinted-theming's YAML, old `scheme:` / `base00:` or new `name:` / `palette:` layout): its sixteen
// colours spread over the palette, dark or light from `variant:` or base00's luminance. false: a base0X is missing.
bool ParseBase16(std::string_view text, ThemeFile *out);
// The theme to draw with: the file's palette at that contrast step, its shapes.
Theme MakeTheme(const ThemeFile &file, Contrast contrast);

// The names a theme.ini may set, for its documentation and the tests.
std::vector<std::string> ColorKeys();
std::vector<std::string> ShapeKeys();

} // namespace kit
