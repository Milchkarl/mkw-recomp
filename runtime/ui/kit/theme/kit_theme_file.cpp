// A community theme's text into a palette and shapes (kit_theme_file.h): our theme.ini and Base16 schemes.
// Base16: https://github.com/tinted-theming/home (styling guidelines: base00 background ... base05 text, base08..0F
// the accents); the mapping onto our palette is ours.
#include "kit_theme_file.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace kit {

namespace {

struct ColorKey {
    const char *name;
    uint32_t Palette::*field;
};
const ColorKey kColors[] = {
    {"background", &Palette::background}, {"surface", &Palette::surface}, {"surface_alt", &Palette::surface_alt},
    {"modal", &Palette::modal}, {"text", &Palette::text}, {"text_muted", &Palette::text_muted},
    {"text_faint", &Palette::text_faint}, {"accent", &Palette::accent}, {"accent_soft", &Palette::accent_soft},
    {"on_accent", &Palette::on_accent}, {"rule", &Palette::rule}, {"bar", &Palette::bar}, {"good", &Palette::good},
    {"warn", &Palette::warn}, {"bad", &Palette::bad}, {"dim", &Palette::dim}, {"focus_fill", &Palette::focus_fill},
    {"track", &Palette::track}, {"knob", &Palette::knob}, {"hover", &Palette::hover}, {"pressed", &Palette::pressed},
    {"glyph", &Palette::glyph}, {"on_glyph", &Palette::on_glyph}, {"toast", &Palette::toast},
    {"outline", &Palette::outline},
};

// Sizes a theme may change: the shapes, not the layout (rows, tiles and margins stay, so nothing overflows).
struct ShapeKey {
    const char *name;
    float Metrics::*field;
    float lo, hi;
};
const ShapeKey kShapes[] = {
    {"radius_control", &Metrics::radius_control, 0, 44}, {"radius_card", &Metrics::radius_card, 0, 44},
    {"radius_tile", &Metrics::radius_tile, 0, 80},       {"radius_toast", &Metrics::radius_toast, 0, 44},
    {"radius_sheet", &Metrics::radius_sheet, 0, 60},     {"radius_ring_tile", &Metrics::radius_ring_tile, 0, 88},
    {"radius_dock", &Metrics::radius_dock, 0, 70},       {"ring", &Metrics::ring, 2, 12},
    {"ring_tile", &Metrics::ring_tile, 2, 14},           {"outline", &Metrics::outline, 1, 6},
    {"rule", &Metrics::rule, 1, 4},
};

std::string_view Trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// "value ; comment" or "value # comment" outside quotes, and the quotes around it.
std::string_view Value(std::string_view s) {
    s = Trim(s);
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'')) {
        const size_t end = s.find(s.front(), 1);
        return end == std::string_view::npos ? s.substr(1) : s.substr(1, end - 1);
    }
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == ';' || (s[i] == '#' && i > 0 && std::isspace(static_cast<unsigned char>(s[i - 1]))))
            return Trim(s.substr(0, i));
    return s;
}

// #RRGGBB, #AARRGGBB, with or without '#'. false: not a colour.
bool Colour(std::string_view s, uint32_t *out) {
    if (!s.empty() && s.front() == '#') s.remove_prefix(1);
    if (s.size() != 6 && s.size() != 8) return false;
    uint32_t v = 0;
    for (char c : s) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
        v = v * 16 + static_cast<uint32_t>(std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : std::tolower(c) - 'a' + 10);
    }
    *out = s.size() == 6 ? 0xFF000000u | v : v;
    return true;
}

uint32_t WithAlpha(uint32_t c, uint32_t alpha) { return (alpha << 24) | (c & 0x00FFFFFFu); }

// Each line as (key, value), with the [section] it is in; YAML's indentation is ignored (its keys are unique here).
template <typename Fn> void Lines(std::string_view text, Fn fn) {
    std::string section;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = Trim(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[') {
            section = Lower(Trim(line.substr(1, line.find(']') - 1)));
            continue;
        }
        const size_t eq = line.find_first_of("=:");
        if (eq == std::string_view::npos) continue;
        fn(section, Lower(Trim(line.substr(0, eq))), Value(line.substr(eq + 1)));
    }
}

void SetBase(ThemeFile *out, Scheme base) {
    out->base = base;
    out->pal = BasePalette(base);
}

} // namespace

std::vector<std::string> ColorKeys() {
    std::vector<std::string> out;
    for (const ColorKey &k : kColors) out.emplace_back(k.name);
    return out;
}

std::vector<std::string> ShapeKeys() {
    std::vector<std::string> out;
    for (const ShapeKey &k : kShapes) out.emplace_back(k.name);
    return out;
}

bool ParseThemeIni(std::string_view text, ThemeFile *out) {
    *out = ThemeFile{};
    // [theme] base first: the colours start from it wherever it is written
    Lines(text, [&](const std::string &sec, const std::string &key, std::string_view v) {
        if (sec == "theme" && key == "base") SetBase(out, Lower(v) == "dark" ? Scheme::Dark : Scheme::Light);
    });
    int read = 0;
    Lines(text, [&](const std::string &sec, const std::string &key, std::string_view v) {
        if (sec == "theme") {
            if (key == "name") out->name = std::string(v.substr(0, 64));
            else if (key == "author") out->author = std::string(v.substr(0, 64));
            else if (key == "base") {
                if (Lower(v) != "dark" && Lower(v) != "light") out->warnings.push_back("base: " + std::string(v) + " is neither light nor dark");
            } else out->warnings.push_back("[theme] " + key + ": unknown");
        } else if (sec == "colors" || sec == "colours") {
            const auto k = std::find_if(std::begin(kColors), std::end(kColors), [&](const ColorKey &c) { return key == c.name; });
            uint32_t c = 0;
            if (k == std::end(kColors)) out->warnings.push_back("[colors] " + key + ": unknown");
            else if (!Colour(v, &c)) out->warnings.push_back("[colors] " + key + ": " + std::string(v) + " is not #RRGGBB or #AARRGGBB");
            else out->pal.*(k->field) = c, ++read;
        } else if (sec == "shape") {
            const auto k = std::find_if(std::begin(kShapes), std::end(kShapes), [&](const ShapeKey &s) { return key == s.name; });
            char *end = nullptr;
            const std::string num(v);
            const float f = std::strtof(num.c_str(), &end);
            if (k == std::end(kShapes)) out->warnings.push_back("[shape] " + key + ": unknown");
            else if (end == num.c_str() || *end || !(f >= k->lo && f <= k->hi))
                out->warnings.push_back("[shape] " + key + ": " + num + " is not a number from " + std::to_string(static_cast<int>(k->lo)) +
                                        " to " + std::to_string(static_cast<int>(k->hi)));
            else out->shape.*(k->field) = f, ++read;
        } else out->warnings.push_back("[" + sec + "]: unknown section");
    });
    return read > 0;
}

bool ParseBase16(std::string_view text, ThemeFile *out) {
    *out = ThemeFile{};
    uint32_t b[16] = {};
    bool have[16] = {};
    std::string variant;
    Lines(text, [&](const std::string &, const std::string &key, std::string_view v) {
        if (key == "scheme" || key == "name") out->name = std::string(v.substr(0, 64));
        else if (key == "author") out->author = std::string(v.substr(0, 64));
        else if (key == "variant") variant = Lower(v);
        else if (key.size() == 6 && key.compare(0, 4, "base") == 0) {
            const int i = static_cast<int>(std::strtol(key.c_str() + 4, nullptr, 16));
            uint32_t c = 0;
            if (i >= 0 && i < 16 && Colour(v, &c)) b[i] = c, have[i] = true;
        }
    });
    for (int i = 0; i < 16; ++i)
        if (!have[i]) {
            char name[8];
            std::snprintf(name, sizeof name, "base%02X", i);
            out->warnings.push_back(std::string(name) + ": missing");
            return false;
        }
    const bool dark = variant.empty() ? Luminance(b[0]) < 0.5 : variant != "light";
    SetBase(out, dark ? Scheme::Dark : Scheme::Light);
    Palette &p = out->pal;
    // base00 background, 01 lighter background, 02 selection, 03 comments, 04 dark text, 05 text, 06 light text,
    // 07 lightest background; 08 red, 09 orange, 0A yellow, 0B green, 0C cyan, 0D blue, 0E magenta, 0F brown
    p.background = b[0], p.surface = b[1], p.surface_alt = b[1], p.modal = b[1];
    p.text = b[5], p.text_muted = b[4], p.text_faint = b[3];
    p.accent = b[0xD], p.accent_soft = WithAlpha(b[0xD], 0x2E);
    p.on_accent = ContrastRatio(b[0], b[0xD]) >= ContrastRatio(b[7], b[0xD]) ? b[0] : b[7];
    p.rule = b[2], p.bar = b[5];
    p.good = b[0xB], p.warn = b[0xA], p.bad = b[8];
    p.focus_fill = b[2], p.track = b[2], p.toast = b[2], p.outline = b[3];
    p.glyph = b[5], p.on_glyph = b[0];
    p.hover = WithAlpha(b[5], 0x12), p.pressed = WithAlpha(b[5], 0x24);
    return true;
}

Theme MakeTheme(const ThemeFile &file, Contrast contrast) {
    Theme t(file.base, contrast);
    t.pal = DerivePalette(file.pal, ContrastFactor(contrast));
    t.m = file.shape;
    return t;
}

} // namespace kit
