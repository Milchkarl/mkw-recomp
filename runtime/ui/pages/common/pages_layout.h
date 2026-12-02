// What the smaller core pages (setup, update, profiles, whats_new, about, tools) share: the content column, cards,
// a text block that measures before it draws, a progress bar, a formatted string. Header only, drawn through a
// kit::Ui in stage units (runtime/ui/kit); no state of its own.
#ifndef MKW_UI_PAGES_LAYOUT_H
#define MKW_UI_PAGES_LAYOUT_H

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>

#include "pages.h"

namespace pages {
namespace lay {

// printf into a std::string (the format is a catalog text, so it is not a literal at the call).
inline std::string fmt(const char *format, ...) {
    char buf[1536];
    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof buf, format, ap);
    va_end(ap);
    return buf;
}

struct Column {
    float x0, x1;
    float w() const { return x1 - x0; }
};

// The page's column: as wide as the content area less its margins, at most max_w, centred.
inline Column column(const kit::Ui &ui, const PageRect &r, float max_w = 1280) {
    const float w = std::min(max_w, r.w - 2 * ui.theme.m.margin);
    const float x0 = r.x + (r.w - w) / 2;
    return {x0, x0 + w};
}

// The scroll viewer over the whole content area: the offset to subtract from every y.
inline float begin_scroll(kit::Ui &ui, const char *key, const PageRect &r) {
    kit::ScrollSpec spec;
    spec.edge = 120;
    return ui.BeginScroll(key, kit::Rect{r.x, r.y, r.x + r.w, r.y + r.h}, spec);
}

// y: where the next thing would go (offset included), so the content is y + off - r.y plus the bottom room.
inline void end_scroll(kit::Ui &ui, float y, float off, const PageRect &r) { ui.EndScroll(y + off - r.y + 40); }

enum class Tone { Plain, Accent, Good, Warn, Bad };

inline uint32_t tone_colour(const kit::Ui &ui, Tone t) {
    const kit::Palette &p = ui.theme.pal;
    switch (t) {
    case Tone::Accent: return p.accent;
    case Tone::Good: return p.good;
    case Tone::Warn: return p.warn;
    case Tone::Bad: return p.bad;
    default: return p.text_muted;
    }
}

// A card behind what the caller draws on top of it: a faint wash of the tone, an outline in the tone.
inline void card(kit::Ui &ui, float x0, float y0, float x1, float y1, Tone tone) {
    const kit::Palette &p = ui.theme.pal;
    const uint32_t c = tone_colour(ui, tone);
    ui.RectFill(x0, y0, x1, y1, tone == Tone::Plain ? p.surface : c, ui.theme.m.radius_card, tone == Tone::Plain ? 1.0f : 0.12f);
    ui.RectLine(x0, y0, x1, y1, tone == Tone::Plain ? p.rule : c, ui.theme.m.radius_card, 2.0f, tone == Tone::Plain ? 1.0f : 0.8f);
}

// Wrapped text's height before it is drawn (a card is drawn first, over the text's size).
inline float text_h(const kit::Ui &ui, kit::Weight w, float em, const std::string &text, float width, float line_h) {
    return static_cast<float>(ui.Lines(w, em, text, width).size()) * line_h;
}

// A paragraph in the caption style; its height.
inline float para(kit::Ui &ui, const std::string &text, float x0, float y, float x1, uint32_t colour = 0, float em = 0, float line_h = 0) {
    const kit::TypeScale &t = ui.theme.type;
    if (!colour) colour = ui.theme.pal.text_muted;
    if (em <= 0) em = t.caption, line_h = t.caption_line;
    return ui.TextWrap(kit::Weight::Regular, em, x0, y, colour, text, x1 - x0, line_h);
}

// A progress bar: frac in 0..1, or below 0 for a band that goes along it (a step with no count yet).
inline void progress(kit::Ui &ui, float x0, float cy, float x1, float frac, uint32_t colour) {
    const kit::Palette &p = ui.theme.pal;
    const float h = 14;
    ui.RectFill(x0, cy - h / 2, x1, cy + h / 2, p.track, h / 2);
    if (frac >= 0) {
        const float f = std::min(1.0f, std::max(0.0f, frac));
        ui.RectFill(x0, cy - h / 2, x0 + std::max(h, (x1 - x0) * f), cy + h / 2, colour, h / 2);
        return;
    }
    const float span = x1 - x0, band = span * 0.28f;
    const float t = std::fmod(static_cast<float>(ui.Now() % 1400) / 1400.0f, 1.0f);
    const float a = x0 + (span + band) * t - band;
    ui.RectFill(std::max(x0, a), cy - h / 2, std::min(x1, a + band), cy + h / 2, colour, h / 2);
}

// A line of state: a dot in the tone's colour and the words after it. Its height.
inline float state_line(kit::Ui &ui, Tone tone, const std::string &text, float x0, float y, float x1) {
    const kit::TypeScale &t = ui.theme.type;
    const uint32_t c = tone_colour(ui, tone == Tone::Plain ? Tone::Good : tone);
    ui.Disc(x0 + 10, y + t.body_line / 2, 10, c);
    return ui.TextWrap(kit::Weight::SemiBold, t.body, x0 + 38, y, c, text, x1 - x0 - 38, t.body_line);
}

}  // namespace lay
}  // namespace pages

#endif
