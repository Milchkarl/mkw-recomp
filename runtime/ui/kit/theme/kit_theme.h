// The UI kit's design tokens: colours (light / dark, four contrast steps), metrics, type scale and motion, in stage
// units (the stage is 1080 units high whatever the window; scale = pixel height / 1080).
// Ported from MKWMP (github.com/anarqz/mkwmp, launcher/src/Mkwmp.App/Themes/Colors.Light.xaml, Colors.Dark.xaml,
// Palette.cs, Typography.xaml, Controls.xaml and Controls/Buttons.cs GeneratedArt, commit 77bbef6), released under MIT
// in this repo by its author.
#pragma once

#include <cstdint>

namespace kit {

enum class Scheme : uint8_t { Light, Dark };
enum class Contrast : uint8_t { Low, Normal, High, Higher }; // 0.6, 1.0, 1.5, 2.0

// Every colour is 0xAARRGGBB, as the palette files write them.
struct Palette {
    uint32_t background;  // page, sheets, panels
    uint32_t surface;     // cards, text boxes
    uint32_t surface_alt; // quiet cards, the dock pill
    uint32_t modal;       // the modal card
    uint32_t text, text_muted, text_faint;
    uint32_t accent, accent_soft, on_accent;
    uint32_t rule; // 1.5-unit rules
    uint32_t bar;  // the 5 x 34 bar of a section header
    uint32_t good, warn, bad;
    uint32_t dim;        // the scrim behind layers
    uint32_t focus_fill; // the card under the focus ring
    uint32_t track;      // switch, slider and progress tracks
    uint32_t knob;
    uint32_t hover, pressed; // pointer feedback, washes over a surface
    uint32_t glyph, on_glyph; // hint discs and their letters
    uint32_t toast;
    uint32_t outline; // control outlines (2.5 units)
};

// Sizes in stage units.
struct Metrics {
    float stage_height = 1080, min_stage_width = 1600; // a narrower window scales by its width instead
    float row = 104, header = 126, hint_bar = 112, top_bar = 188, margin = 72;
    float row_pad = 20, row_focus_grow = 10; // the focus card is 10 wider than its row on each side
    float tile = 372, tile_gap = 28, tile_wide = 661;
    float dock_button = 104, dock_gap = 16, dock_pad_x = 30, dock_pad_y = 18;
    float button_height = 88, button_min_width = 280, button_pad = 44;
    float sidebar = 520, sidebar_item = 110, sidebar_edge = 130, sidebar_fade = 120;
    float modal_width = 1080, toast_width = 640, toast_top = 40, toast_right = 48, toast_gap = 14;
    float outline = 2.5f, rule = 1.5f;
    float spinner = 44;
    float radius_control = 12, radius_card = 14, radius_tile = 20, radius_toast = 18, radius_sheet = 30;
    float radius_ring_tile = 28, radius_dock = 70;
    float ring = 5, ring_tile = 6;
    float tap_slop = 10; // a press that stays within it is a tap and acts on release; past it, a drag
};

// Font sizes (the em, in stage units). A line of Nunito is 1.364 em high.
struct TypeScale {
    float display = 56; // ExtraBold
    float title = 42;   // SemiBold (a page header: Regular)
    float heading = 34; // SemiBold
    float body = 30, body_line = 42;
    float caption = 25, caption_line = 36;
    float small = 21; // the smallest allowed
    float row = 32, hint = 34, section = 28, button = 30;
    float toast_title = 28, toast_body = 24, toast_body_line = 32;
    float tile_title = 38, tile_subtitle = 23, dock_label = 28;
};

// Durations in milliseconds.
struct Motion {
    float ring_turn = 5000, ring_in = 140;
    float page_slide = 220, page_fade = 180; // cubic out
    float modal_backdrop = 140, modal_fade = 160, modal_scale = 200;
    float panel_in = 240, panel_out = 180; // cubic out in, cubic in out
    float toast_in = 240, toast_fade = 200, toast_out = 220, toast_gone = 260;
    float tile_pop = 130, switch_knob = 120, spinner_turn = 900;
    float repeat_first = 340, repeat_slow = 95, repeat_fast = 48, repeat_ramp = 1500; // a held direction
    float scroll_glide = 45; // the scroll spring's time constant
};

struct Theme {
    Scheme scheme = Scheme::Light;
    Contrast contrast = Contrast::Normal;
    Palette pal{};
    Metrics m;
    TypeScale type;
    Motion motion;

    Theme() : Theme(Scheme::Light, Contrast::Normal) {}
    Theme(Scheme scheme, Contrast contrast);
};

// The palette files' colours (the Normal step).
Palette BasePalette(Scheme scheme);
float ContrastFactor(Contrast contrast);
// The palette at a contrast factor: every raised surface and line stands `factor` times as far from the background
// (the background moves instead where a channel would leave 0..255), the washes' opacity is scaled, and the text
// colours are pushed toward black or white until they reach 4.5:1 (WCAG AA) on every surface. The accent never moves.
Palette DerivePalette(const Palette &base, double factor);
double Luminance(uint32_t argb);                  // WCAG 2 relative luminance
double ContrastRatio(uint32_t a, uint32_t b);     // 1..21

// The stage for a target of `px_w` x `px_h` pixels: 1080 units high, never narrower than 1600 (then it scales by width).
struct Stage {
    float scale = 1;            // pixels per unit
    float w = 1920, h = 1080;   // units
};
Stage FitStage(float px_w, float px_h, const Metrics &m = Metrics());

// Generated art: a tile's gradient (top left to bottom right) and a name's disc colour, stable for a seed.
// "#0".."#7" picks one of the eight gradients directly.
struct Gradient {
    uint32_t from, to;
};
uint32_t Fnv1a(const char *text);
Gradient TileGradient(const char *seed);
uint32_t DiscColour(const char *name);

// The dock's fixed tints.
constexpr uint32_t kTintFullscreen = 0xFF0E9DB8, kTintMods = 0xFF2F9E5B, kTintMenu = 0xFF5B5BD6, kTintQuit = 0xFFE5484D,
                   kTintOrange = 0xFFF08A1A;

} // namespace kit
