// The UI kit's widgets (kit.h): button, the settings rows (plain, value, toggle, choice, range, text, binding),
// section header, page header, tile, dock, sidebar list and hint bar.
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/page.cpp: Button, Row, SliderRow, BindRow,
// Section, DrawHeader, DrawList, Glyph, DrawHintBar; launcher/src/Mkwmp.App/Themes/Controls.xaml: the Tile, Dock,
// DockButton and CategoryItem templates; commit 77bbef6), released under MIT in this repo by its author.
#include "kit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kit {

namespace {

uint32_t CaptionColour(const Caption &c, const Palette &p) { return c.colour ? c.colour : p.text_muted; }

// A number as a range row shows it: as many decimals as its step has.
std::string Number(float v, float step) {
    const int decimals = step >= 1 ? 0 : step >= 0.1f ? 1 : 2;
    char buf[48];
    snprintf(buf, sizeof buf, "%.*f", decimals, static_cast<double>(v));
    return buf;
}

// The part of a convex polygon inside another convex one (Sutherland-Hodgman): a tile's soft discs cut to its card.
std::vector<ImVec2> ClipConvex(std::vector<ImVec2> subject, const std::vector<ImVec2> &clip) {
    if (clip.size() < 3) return subject;
    ImVec2 centre(0, 0);
    for (const ImVec2 &p : clip) centre.x += p.x, centre.y += p.y;
    centre.x /= static_cast<float>(clip.size()), centre.y /= static_cast<float>(clip.size());
    std::vector<ImVec2> out;
    for (size_t i = 0; i < clip.size() && !subject.empty(); ++i) {
        const ImVec2 a = clip[i], b = clip[(i + 1) % clip.size()];
        const auto side = [&](const ImVec2 &p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); };
        const float in_sign = side(centre) >= 0 ? 1.0f : -1.0f;
        out.clear();
        for (size_t j = 0; j < subject.size(); ++j) {
            const ImVec2 p = subject[j], q = subject[(j + 1) % subject.size()];
            const float sp = side(p) * in_sign, sq = side(q) * in_sign;
            if (sp >= 0) out.push_back(p);
            if ((sp >= 0) != (sq >= 0)) {
                const float t = sp / (sp - sq);
                out.emplace_back(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t);
            }
        }
        subject.swap(out);
    }
    return subject;
}

} // namespace

// ================================================================ button
float Ui::ButtonWidth(const ButtonSpec &b) const {
    if (b.width > 0) return b.width;
    const float content = TextWidth(b.weight, b.em, b.label) + (b.icon.empty() ? 0 : 38 + 16);
    return std::max(b.min_width, content + 2 * b.pad);
}

Reply Ui::Button(const ButtonSpec &b, float x, float y) {
    const Palette &p = theme.pal;
    const float w = ButtonWidth(b), h = b.height;
    const bool focused = b.enabled && Focused(b.id);
    const float a = b.enabled ? 1 : 0.38f;
    uint32_t fg = p.accent, border = p.accent, bg = 0;
    switch (b.kind) {
    case ButtonKind::Primary: fg = p.on_accent; bg = p.accent; break;
    case ButtonKind::Secondary: fg = p.text; border = p.outline; break;
    case ButtonKind::Ghost: border = 0; break;
    case ButtonKind::Danger: fg = p.bad; border = p.bad; break;
    case ButtonKind::Bottom: fg = p.text; border = 0; bg = p.surface; break;
    default: break;
    }
    if (b.kind == ButtonKind::Bottom) { // the foot of a card: its bottom corners only
        RectFill(x, y, x + w, y + h, bg, theme.m.radius_card, a, ImDrawFlags_RoundCornersBottom);
        if (b.enabled) HoverFill(b.id, x, y, x + w, y + h, theme.m.radius_card, ImDrawFlags_RoundCornersBottom);
        if (focused) FocusRing(x - 3, y - 3, x + w + 3, y + h + 3, theme.m.radius_card, p.focus_fill, theme.m.ring);
    } else {
        if (bg) RectFill(x, y, x + w, y + h, bg, b.radius, a);
        if (b.enabled) HoverFill(b.id, x, y, x + w, y + h, b.radius);
        if (border) RectLine(x, y, x + w, y + h, border, b.radius, theme.m.outline, a);
        if (focused) FocusRing(x, y, x + w, y + h, b.radius, b.kind == ButtonKind::Primary ? p.accent : p.focus_fill, theme.m.ring);
    }
    const float tw = TextWidth(b.weight, b.em, b.label), iw = b.icon.empty() ? 0.0f : 38.0f + (b.label.empty() ? 0 : 16);
    float cx = x + (w - tw - iw) / 2;
    if (!b.icon.empty()) {
        Icon(b.icon, cx, y + (h - 38) / 2, 38, fg, 2, a);
        cx += iw;
    }
    Text(b.weight, b.em, cx, y + (h - b.em * kLine) / 2, fg, b.label, a);
    Reply reply;
    if (b.enabled) reply = Stop(b.id, Rect{x, y, x + w, y + h}, b.is_default ? kStopDefault : 0u);
    reply.w = w, reply.h = h;
    return reply;
}

// ================================================================ rows
float Ui::Captions(const std::vector<Caption> &captions, float x0, float y, float x1) {
    const float h0 = theme.m.row;
    if (captions.empty()) return h0;
    float cy = y + h0 + 14;
    for (const Caption &c : captions)
        cy += TextWrap(Weight::Regular, theme.type.caption, x0 + theme.m.row_pad, cy, CaptionColour(c, theme.pal), c.text, x1 - x0 - 2 * theme.m.row_pad,
                       theme.type.caption_line);
    return cy - y + 20;
}

// A settings row from x0 to x1 at y: the row (104) and its captions under it.
Reply Ui::Row(const RowSpec &r, float x0, float y, float x1) {
    const Palette &p = theme.pal;
    const float h0 = theme.m.row, pad = theme.m.row_pad, grow = theme.m.row_focus_grow, em = theme.type.row;
    const bool focused = r.stop && Focused(r.id);
    const uint32_t fg = !r.enabled ? p.text_faint : r.destructive ? p.bad : p.text;
    // the rule under the row (just under the ring while focused, so the separator stays)
    RectFill(x0, y + h0 - theme.m.rule + (focused ? 11 : 0), x1, y + h0 + (focused ? 11 : 0), p.rule);
    if (r.stop) HoverFill(r.id, x0 - grow, y + 2, x1 + grow, y + h0 - 2, theme.m.radius_control);
    if (focused) FocusRing(x0 - grow, y - 3, x1 + grow, y + h0 + 3, theme.m.radius_control, p.focus_fill, theme.m.ring);
    if (r.dot) Disc(x0 + 2 + 5, y + 47 + 5, 5, p.accent);
    float x = x0 + pad;
    if (r.busy) {
        Spinner(x + 22, y + h0 / 2, 44);
        x += 44 + 24;
    } else if (r.art.Set()) { // a person or a picture, with its state's dot at the corner
        const float size = 60, top = y + (h0 - size) / 2;
        DrawArt(r.art, x, top, size, r.enabled ? 1.0f : 0.5f);
        if (r.state) {
            Disc(x + size - 8, top + size - 8, 11, p.background);
            Disc(x + size - 8, top + size - 8, 8, r.state);
        }
        x += size + 24;
    } else if (r.swatch[0]) { // a theme's colours: its background, the surface on the right, the accent between
        const float s = 44, top = y + (h0 - s) / 2, rad = 10;
        RectFill(x, top, x + s, top + s, r.swatch[0], rad);
        RectFill(x + s / 2, top, x + s, top + s, r.swatch[1], rad, 1, ImDrawFlags_RoundCornersRight);
        Disc(x + s / 2, top + s / 2, 10, r.swatch[2]);
        RectLine(x, top, x + s, top + s, p.outline, rad, 1.5f);
        x += s + 24;
    } else if (!r.icon.empty()) {
        Icon(r.icon, x, y + (h0 - 44) / 2, 44, fg);
        if (r.state) {
            Disc(x + 44 - 4, y + (h0 - 44) / 2 + 44 - 4, 10, p.background);
            Disc(x + 44 - 4, y + (h0 - 44) / 2 + 44 - 4, 7, r.state);
        }
        x += 44 + 24;
    }
    // the right part: the tick, the value, the switch, the chevron
    float right = x1 - pad;
    const float cy = y + h0 / 2;
    if (r.kind == RowKind::Chevron) {
        Icon("chevronRight", right - 34 + 6, cy - 17, 34, p.text_muted);
        right -= 34 - 6 + 14;
    }
    if (r.kind == RowKind::Toggle) {
        Switch(r.id, right - 76, cy, r.on, r.enabled ? r.alpha : 0.4f);
        right -= 76;
    }
    if ((r.kind == RowKind::Chevron || r.kind == RowKind::Value) && !r.value.empty()) {
        const float vw = std::min(560.0f, TextWidth(Weight::Regular, em, r.value));
        TextFit(Weight::Regular, em, right - vw, cy - em * kLine / 2, !r.enabled ? p.text_faint : r.value_colour ? r.value_colour : p.accent, r.value, 560, r.alpha);
        right -= vw;
    }
    if (r.check) {
        Icon("check", right - 40, cy - 20, 40, p.accent, 2.6f);
        right -= 40;
    }
    if (right < x1 - pad) right -= 32;
    if (r.subtitle.empty()) {
        TextFit(Weight::Regular, em, x, cy - em * kLine / 2, fg, r.label, std::max(10.0f, right - x));
    } else { // two lines in the row's height
        const float sub = theme.type.small + 2;
        TextFit(Weight::Regular, em, x, y + 13, fg, r.label, std::max(10.0f, right - x));
        TextFit(Weight::Regular, sub, x, y + 13 + em * kLine - 2, r.enabled ? p.text_muted : p.text_faint, r.subtitle, std::max(10.0f, right - x));
    }
    const float h = Captions(r.captions, x0, y, x1);
    Reply reply;
    if (r.stop) reply = Stop(r.id, Rect{x0, y, x1, y + h0}, (r.enabled ? 0u : kStopInert) | (r.is_default ? kStopDefault : 0u));
    reply.w = x1 - x0, reply.h = h;
    return reply;
}

Reply Ui::ToggleRow(RowSpec r, bool *on, float x0, float y, float x1) {
    r.kind = RowKind::Toggle;
    r.on = on && *on;
    Reply reply = Row(r, x0, y, x1);
    if (reply.activated && on) {
        *on = !*on;
        reply.changed = true;
    }
    return reply;
}

Reply Ui::ActionRow(RowSpec r, float x0, float y, float x1) {
    if (r.kind == RowKind::Toggle) r.kind = RowKind::Plain;
    return Row(r, x0, y, x1);
}

Reply Ui::ChoiceRow(RowSpec r, const std::vector<std::string> &options, int *index, float x0, float y, float x1) {
    const int n = static_cast<int>(options.size());
    const int at = index && *index >= 0 && *index < n ? *index : -1;
    r.kind = RowKind::Chevron;
    if (at >= 0) r.value = options[static_cast<size_t>(at)];
    Reply reply = Row(r, x0, y, x1);
    const std::string modal = "choice:" + r.id;
    if (reply.activated && n > 0) {
        ModalSpec m;
        m.id = modal;
        m.title = r.label;
        for (int i = 0; i < n; ++i) m.choices.push_back({options[static_cast<size_t>(i)], "", i == at});
        m.bottom = strings.cancel;
        OpenModal(m);
    }
    const ModalResult res = PollModal(modal);
    if (res.state == ModalResult::Choice && index && res.index >= 0 && res.index < n && res.index != at) {
        *index = res.index;
        reply.changed = true;
    }
    return reply;
}

// A range's row: the label, the track (420) with its thumb, the value at the right. Left / right step it (ten steps at
// a time once held a second); a tap or a drag on the track sets the value under the pointer.
Reply Ui::RangeRow(const RangeSpec &r, float *value, float x0, float y, float x1) {
    const Palette &p = theme.pal;
    const float h0 = theme.m.row, pad = theme.m.row_pad, grow = theme.m.row_focus_grow, em = theme.type.row, cy = y + h0 / 2;
    const bool focused = Focused(r.id);
    const float a = r.enabled ? 1.0f : 0.4f;
    const float lo = std::min(r.min, r.max), hi = std::max(r.min, r.max), step = r.step > 0 ? r.step : 1;
    float v = std::clamp(value ? *value : lo, lo, hi);
    RectFill(x0, y + h0 - theme.m.rule + (focused ? 11 : 0), x1, y + h0 + (focused ? 11 : 0), p.rule);
    HoverFill(r.id, x0 - grow, y + 2, x1 + grow, y + h0 - 2, theme.m.radius_control);
    if (focused) FocusRing(x0 - grow, y - 3, x1 + grow, y + h0 + 3, theme.m.radius_control, p.focus_fill, theme.m.ring);
    if (r.dot) Disc(x0 + 2 + 5, y + 47 + 5, 5, p.accent);
    // the value's column is 110 wide; a longer value widens it, the track stays 420
    const float track = 420;
    const std::string shown = r.value_text.empty() ? Number(v, step) + r.unit : r.value_text;
    const float text_w = TextWidth(Weight::Regular, em, shown), vw = std::min(300.0f, std::max(110.0f, text_w));
    const float vx1 = x1 - pad, tx1 = vx1 - vw, tx0 = tx1 - track;

    Reply reply = Stop(r.id, Rect{x0, y, x1, y + h0}, r.enabled ? kStopStep | kStopTap | kStopInert : kStopInert);
    if (r.enabled && value) {
        float next = v;
        if (reply.step) next = v + static_cast<float>(reply.step) * step * (reply.held ? 10 : 1);
        if (reply.tapped && reply.tap_x >= tx0 - 18 && reply.tap_x <= tx1 + 18) {
            const float f = Clamp01((reply.tap_x - tx0 - 18) / (track - 36));
            next = lo + std::round(f * (hi - lo) / step) * step;
        }
        next = std::clamp(next, lo, hi);
        if (next != *value) {
            *value = v = next;
            reply.changed = true;
        }
    }
    const std::string now_shown = r.value_text.empty() ? Number(v, step) + r.unit : r.value_text;
    TextFit(Weight::Regular, em, vx1 - std::min(vw, TextWidth(Weight::Regular, em, now_shown)), cy - em * kLine / 2, p.accent, now_shown, vw, a);
    const float f = hi > lo ? (v - lo) / (hi - lo) : 0, thumb = tx0 + 18 + (track - 36) * f;
    RectFill(thumb + 18 - 8, cy - 5, tx1, cy + 5, p.track, 5, a);
    RectFill(tx0, cy - 5, thumb - 18 + 8, cy + 5, p.accent, 5, a);
    Disc(thumb, cy, 18, p.accent, a);
    Disc(thumb, cy, 13, p.knob, a);
    TextFit(Weight::Regular, em, x0 + pad, cy - em * kLine / 2, r.enabled ? p.text : p.text_faint, r.label, tx0 - 32 - x0 - pad);
    reply.w = x1 - x0, reply.h = Captions(r.captions, x0, y, x1);
    return reply;
}

// A text's row: the label, then the field as a box (the surface, the outline, radius 12) with the text or, faint, its
// placeholder where the text starts. A opens the on-screen keyboard; its OK puts the text in `value`.
Reply Ui::TextRow(const TextSpec &t, std::string *value, float x0, float y, float x1) {
    const Palette &p = theme.pal;
    const float h0 = theme.m.row, pad = theme.m.row_pad, grow = theme.m.row_focus_grow, em = theme.type.row, cy = y + h0 / 2;
    const bool focused = Focused(t.id);
    const float a = t.enabled ? 1.0f : 0.45f;
    RectFill(x0, y + h0 - theme.m.rule + (focused ? 11 : 0), x1, y + h0 + (focused ? 11 : 0), p.rule);
    HoverFill(t.id, x0 - grow, y + 2, x1 + grow, y + h0 - 2, theme.m.radius_control);
    if (focused) FocusRing(x0 - grow, y - 3, x1 + grow, y + h0 + 3, theme.m.radius_control, p.focus_fill, theme.m.ring);
    if (t.dot) Disc(x0 + 2 + 5, y + 47 + 5, 5, p.accent);
    const float fw = std::min(t.field_width, std::max(120.0f, (x1 - x0) * 0.6f)), fx1 = x1 - pad, fx0 = fx1 - fw, fh = 72;
    const KeyboardResult res = PollKeyboard(t.id);
    Reply reply = Stop(t.id, Rect{x0, y, x1, y + h0}, t.enabled ? 0u : kStopInert);
    if (res.state == KeyboardResult::Accepted && value && *value != res.text) {
        *value = res.text;
        reply.changed = true;
    }
    RectFill(fx0, cy - fh / 2, fx1, cy + fh / 2, p.surface, theme.m.radius_control, a);
    RectLine(fx0, cy - fh / 2, fx1, cy + fh / 2, res.state == KeyboardResult::Open ? p.accent : p.outline, theme.m.radius_control, theme.m.outline, a);
    const std::string &text = value ? *value : std::string();
    const float body = theme.type.body;
    if (!text.empty()) TextFit(Weight::Regular, body, fx0 + 22, cy - body * kLine / 2, p.text, text, fw - 44, a);
    else TextFit(Weight::Regular, body, fx0 + 22, cy - body * kLine / 2, p.text_faint, t.placeholder, fw - 44, a);
    TextFit(Weight::Regular, em, x0 + pad, cy - em * kLine / 2, t.enabled ? p.text : p.text_faint, t.label, fx0 - 32 - x0 - pad);
    if (reply.activated && t.enabled) {
        KeyboardSpec k;
        k.owner = t.id;
        k.title = t.title.empty() ? t.label : t.title;
        k.rule = t.rule;
        k.text = text;
        k.charset = t.charset;
        k.max_length = t.max_length;
        k.min_length = t.min_length;
        OpenKeyboard(k);
    }
    reply.w = x1 - x0, reply.h = Captions(t.captions, x0, y, x1);
    return reply;
}

// A binding's row: the label, then its three cells (key 1, key 2, the controller), each a stop of its own drawn as a
// text box (its text, or its button's glyph); A on a cell answers activated, X cleared, with `cell`. The cell being
// captured is outlined in the accent.
Reply Ui::BindRow(const BindSpec &b, float x0, float y, float x1) {
    const Palette &p = theme.pal;
    const float h0 = theme.m.row, pad = theme.m.row_pad, em = theme.type.row, cy = y + h0 / 2;
    const float cw = 230, gap = 14, ch = 72;
    RectFill(x0, y + h0 - theme.m.rule, x1, y + h0, p.rule);
    const float cells_x0 = x1 - pad - 3 * cw - 2 * gap;
    Reply reply;
    for (int i = 0; i < 3; ++i) {
        const std::string cid = b.id + "#" + std::to_string(i);
        const float cx0 = cells_x0 + static_cast<float>(i) * (cw + gap), cx1 = cx0 + cw;
        const bool on = b.cell_enabled[i] && b.enabled, capturing = b.capturing == i;
        const bool focused = Focused(cid);
        const float a = on ? 1.0f : 0.45f;
        RectFill(cx0, cy - ch / 2, cx1, cy + ch / 2, p.surface, theme.m.radius_control, a);
        RectLine(cx0, cy - ch / 2, cx1, cy + ch / 2, capturing ? p.accent : p.outline, theme.m.radius_control, theme.m.outline, a);
        if (on) HoverFill(cid, cx0, cy - ch / 2, cx1, cy + ch / 2, theme.m.radius_control);
        if (focused) FocusRing(cx0, cy - ch / 2, cx1, cy + ch / 2, theme.m.radius_control, p.focus_fill, theme.m.ring);
        const std::string &t = b.cells[i];
        const bool mouse = b.glyphs[i] >= kit::Glyph::MouseLeft && b.glyphs[i] <= kit::Glyph::Mouse;
        if (!capturing && b.glyphs[i] != kit::Glyph::None && (mouse || i == 2)) {
            // the controller's cell: the button as the family in use draws it; a key's cell: a mouse button
            const PadFamily family = pad_family_ == PadFamily::Keyboard ? PadFamily::Generic : pad_family_;
            const float gw = ButtonGlyphWidth(family, b.glyphs[i], 42);
            ButtonGlyph(family, b.glyphs[i], (cx0 + cx1) / 2 - gw / 2, cy, 42, a);
        } else {
            const float body = theme.type.body, tw = std::min(cw - 32, TextWidth(Weight::Regular, body, t));
            TextFit(Weight::Regular, body, (cx0 + cx1) / 2 - tw / 2, cy - body * kLine / 2, capturing ? p.accent : on ? p.text : p.text_faint, t, cw - 32, a);
        }
        const Reply cell = Stop(cid, Rect{cx0, cy - ch / 2, cx1, cy + ch / 2}, on ? kStopClear : kStopInert);
        reply.focused = reply.focused || cell.focused;
        reply.hovered = reply.hovered || cell.hovered;
        if (cell.activated || cell.cleared) {
            reply.activated = cell.activated;
            reply.cleared = cell.cleared;
            reply.cell = i;
        }
    }
    TextFit(Weight::Regular, em, x0 + pad, cy - em * kLine / 2, b.enabled ? p.text : p.text_faint, b.label, cells_x0 - 32 - x0 - pad);
    reply.w = x1 - x0, reply.h = Captions(b.captions, x0, y, x1);
    return reply;
}

// A section's header from x0 to x1 with its top margin: the 5 x 34 bar, the text (28), the rule under it.
float Ui::Section(const std::string &text, float x0, float y, float x1, float top) {
    y += top;
    const float em = theme.type.section, line = em * kLine;
    RectFill(x0, y + (line - 34) / 2, x0 + 5, y + (line + 34) / 2, theme.pal.bar, 1.5f);
    TextFit(Weight::Regular, em, x0 + 5 + 16, y, theme.pal.text, text, x1 - x0 - 21);
    RectFill(x0, y + line + 16, x1, y + line + 16 + theme.m.rule, theme.pal.rule);
    return top + line + 16 + theme.m.rule;
}

float Ui::Note(const std::string &text, float x0, float y, float x1, uint32_t colour) {
    return TextWrap(Weight::Regular, theme.type.caption, x0 + theme.m.row_pad, y, colour ? colour : theme.pal.text_muted, text, x1 - x0 - 2 * theme.m.row_pad,
                    theme.type.caption_line);
}

// The header of every page but the home: the icon, the title (42 Regular), the rule at 126.
void Ui::PageHeader(const std::string &icon, const std::string &title) {
    const Palette &p = theme.pal;
    const float m = theme.m.margin, em = theme.type.title;
    float x = m + 48;
    if (!icon.empty()) {
        Icon(icon, x, 68 - 25, 50, p.text, 1.8f);
        x += 50 + 18;
    }
    TextFit(Weight::Regular, em, x, 68 - em * kLine / 2, p.text, title, W() - x - m - 44);
    RectFill(m, theme.m.header - theme.m.rule, W() - m, theme.m.header, p.rule);
}

// ================================================================ tile
// A home tile: the generated art (a gradient by its seed, three soft discs, the icon) or a picture, the title and
// subtitle at the bottom, a badge, a footer pill or a progress strip. It pops 4.5 % while it has the focus.
Reply Ui::Tile(const TileSpec &t, float x, float y) {
    const Palette &p = theme.pal;
    const float w = t.width, h = t.height, s = stage_.scale, r = theme.m.radius_tile;
    const bool focused = t.enabled && Focused(t.id);
    const float pop = TweenTo(t.id + "#pop", focused ? 1.045f : 1.0f, theme.motion.tile_pop);
    const float keep = SetAlpha(Alpha() * (t.enabled ? 1.0f : 0.5f));
    const int mark = Mark();
    if (focused) FocusRing(x - 11, y - 11, x + w + 11, y + h + 11, theme.m.radius_ring_tile, p.focus_fill, theme.m.ring_tile);
    const bool photo = t.image != 0 && t.image_w > 0 && t.image_h > 0;
    if (photo) {
        const float box = w / h, pic = t.image_w / t.image_h;
        ImVec2 uv0(0, 0), uv1(1, 1);
        if (pic > box) uv0.x = (1 - box / pic) / 2, uv1.x = 1 - uv0.x;
        else if (pic < box) uv0.y = (1 - pic / box) / 2, uv1.y = 1 - uv0.y;
        dl_->AddImageRounded(t.image, P(x, y), P(x + w, y + h), uv0, uv1, C(0xFFFFFFFF), r * s);
        // a picture can be any colour: something dark under the white title, a little at the top
        const auto shade = [&](float y0, float y1, float a0, float a1, ImDrawFlags corners) { // black, a0 at y0 to a1 at y1
            const int from = dl_->VtxBuffer.Size;
            dl_->AddRectFilled(P(x, y0), P(x + w, y1), IM_COL32_WHITE, r * s, corners);
            for (int i = from; i < dl_->VtxBuffer.Size; ++i) {
                ImDrawVert &v = dl_->VtxBuffer[i];
                const float va = static_cast<float>((v.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
                const float k = Clamp01((v.pos.y / s - y0) / (y1 - y0));
                v.col = IM_COL32(0, 0, 0, static_cast<int>(Lerp(a0, a1, k) * va * alpha_ + 0.5f));
            }
        };
        shade(y, y + h * 0.28f, 64, 0, ImDrawFlags_RoundCornersTop);
        shade(y + h * 0.5f, y + h, 0, 200, ImDrawFlags_RoundCornersBottom);
    } else {
        const Gradient g = TileGradient(t.seed.empty() ? t.title.c_str() : t.seed.c_str());
        RectGradient(x, y, x + w, y + h, g.from, g.to, r);
        // the soft discs, cut to the card (ImGui clips to rectangles only: the card's outline clips them here)
        dl_->PathRect(P(x, y), P(x + w, y + h), r * s);
        const std::vector<ImVec2> card(dl_->_Path.Data, dl_->_Path.Data + dl_->_Path.Size);
        dl_->PathClear();
        struct Soft {
            float size, left, top;
            uint32_t colour;
        };
        static const Soft discs[] = {{360, 150, -170, 0x24FFFFFF}, {300, -140, 210, 0x1AFFFFFF}, {120, 250, 170, 0x14FFFFFF}};
        const float kx = w / 372, ky = h / 372;
        for (const Soft &d : discs) {
            const float rad = d.size / 2 * std::min(kx, ky), cx = x + (d.left + d.size / 2) * kx, cy = y + (d.top + d.size / 2) * ky;
            std::vector<ImVec2> circle;
            for (int i = 0; i < 64; ++i) {
                const float ang = static_cast<float>(i) / 64 * 6.2831853f;
                circle.push_back(P(cx + rad * std::cos(ang), cy + rad * std::sin(ang)));
            }
            const std::vector<ImVec2> cut = ClipConvex(std::move(circle), card);
            if (cut.size() >= 3) dl_->AddConvexPolyFilled(cut.data(), static_cast<int>(cut.size()), C(d.colour));
        }
        if (t.icon_art.Set()) DrawArt(t.icon_art, x + 30, y + 34, 150);
        else if (!t.icon.empty()) Icon(t.icon, x + 30, y + 34, 150, 0xFFFFFFFF, 1.6f);
    }
    // the texts: the subtitle has room for two lines whether it takes them or not, so every title sits at the same height
    const float tx = x + 32, tw = w - 32 - 28, sub_top = y + h - 26 - 68;
    const float title_em = theme.type.tile_title, sub_em = theme.type.tile_subtitle;
    auto title = Lines(Weight::ExtraBold, title_em, t.title, tw);
    if (title.size() > 2) {
        title.resize(2);
        title[1] += "\xE2\x80\xA6";
    }
    for (size_t i = 0; i < title.size(); ++i) {
        const float ly = sub_top - static_cast<float>(title.size() - i) * 42;
        TextFit(Weight::ExtraBold, title_em, tx, ly + (42 - title_em * kLine) / 2, 0xFFFFFFFF, title[i], tw);
    }
    auto sub = Lines(Weight::SemiBold, sub_em, t.subtitle, tw);
    if (sub.size() > 2) sub.resize(2);
    for (size_t i = 0; i < sub.size(); ++i)
        TextFit(Weight::SemiBold, sub_em, tx, sub_top + 6 + static_cast<float>(i) * 29 + (29 - sub_em * kLine) / 2, 0xE6FFFFFF, sub[i], tw);
    if (!t.badge.empty()) { // a pill at the top right; an update waiting: in pink with a white ring
        const float bw = TextWidth(Weight::Bold, 22, t.badge) + 36, bx1 = x + w - 22, by = y + 22;
        RectFill(bx1 - bw, by, bx1, by + 44, t.alert ? 0xFFE2498A : 0xF2FFFFFF, 22);
        if (t.alert) RectLine(bx1 - bw, by, bx1, by + 44, 0xFFFFFFFF, 22, 3);
        Text(Weight::Bold, 22, bx1 - bw + 18, by + (44 - 22 * kLine) / 2, t.alert ? 0xFFFFFFFF : 0xFF2B2B2B, t.badge);
    }
    if (!t.footer.empty()) {
        const float fw = std::min(w - 48, TextWidth(Weight::Bold, 19, t.footer) + 32), fx = x + (w - fw) / 2, fy = y + h - 14 - 36;
        RectFill(fx, fy, fx + fw, fy + 36, 0xF2FFFFFF, 18);
        TextFit(Weight::Bold, 19, fx + 16, fy + (36 - 19 * kLine) / 2, 0xFF2B2B2B, t.footer, fw - 32);
    }
    if (t.progress >= 0) {
        const float sx0 = x + 32, sx1 = x + w - 32, sy = y + h - 16 - 8;
        RectFill(sx0, sy, sx1, sy + 8, 0x59FFFFFF, 4);
        const float fill = (sx1 - sx0) * Clamp01(t.progress);
        if (fill >= 8) RectFill(sx0, sy, sx0 + fill, sy + 8, 0xFFFFFFFF, 4);
    }
    if (t.enabled && pressed_ && !dragged_ && press_id_ == t.id) RectFill(x, y, x + w, y + h, 0x14000000, r);
    ScaleAbout(mark, x + w / 2, y + h / 2, pop);
    SetAlpha(keep);
    Reply reply;
    if (t.enabled) reply = Stop(t.id, Rect{x, y, x + w, y + h}, t.is_default ? kStopDefault : 0u);
    reply.w = w, reply.h = h;
    return reply;
}

// ================================================================ dock
// A round dock button (104): the focus card or the hover disc, its own disc (inset 9), the icon (58), the accent dot,
// and its label under it while it has the focus.
Reply Ui::DockButton(const DockSpec &d, float x, float y) {
    const Palette &p = theme.pal;
    const float size = theme.m.dock_button, cx = x + size / 2, cy = y + size / 2;
    const bool focused = d.enabled && Focused(d.id);
    const bool down = pressed_ && !dragged_ && press_id_ == d.id;
    const float keep = SetAlpha(Alpha() * (!d.enabled ? 0.35f : down ? 0.8f : 1.0f));
    if (focused) FocusRing(x, y, x + size, y + size, 60, p.focus_fill, theme.m.ring);
    else if (d.enabled && Hovered(d.id)) Disc(cx, cy, size / 2, p.hover);
    if (d.fill) Disc(cx, cy, size / 2 - 9, d.fill);
    const uint32_t tint = d.tint ? d.tint : p.text;
    if (d.art.Set()) DrawArt(d.art, cx - 33, cy - 33, 66);
    else if (d.solid) IconFill(d.icon, cx - 29, cy - 29, 58, tint, d.fill ? d.fill : p.surface_alt);
    else Icon(d.icon, cx - 29, cy - 29, 58, tint, 1.8f);
    const uint32_t mark = d.badge_colour ? d.badge_colour : p.accent;
    if (!d.badge.empty()) { // the count, in a pill that keeps the button's corner
        const float em = 20, bw = std::max(34.0f, TextWidth(Weight::Bold, em, d.badge) + 18), bx1 = x + size + 2, by = y - 2;
        RectFill(bx1 - bw - 3, by - 3, bx1 + 3, by + 34 + 3, p.surface_alt, 20);
        RectFill(bx1 - bw, by, bx1, by + 34, mark, 17);
        Text(Weight::Bold, em, bx1 - bw + (bw - TextWidth(Weight::Bold, em, d.badge)) / 2, by + (34 - em * kLine) / 2, p.on_accent, d.badge);
    } else if (d.dot) {
        const float dx = x + size - 2 - 10, dy = y + 2 + 10;
        Disc(dx, dy, 10, p.surface_alt);
        Disc(dx, dy, 7, mark);
    }
    if (focused && !d.label.empty()) {
        const float em = theme.type.dock_label, tw = TextWidth(Weight::SemiBold, em, d.label);
        Text(Weight::SemiBold, em, cx - tw / 2, y + size + 66 - em * kLine, p.accent, d.label);
    }
    SetAlpha(keep);
    Reply reply;
    if (d.enabled) reply = Stop(d.id, Rect{x, y, x + size, y + size}, d.is_default ? kStopDefault : 0u);
    reply.w = size, reply.h = size;
    return reply;
}

int Ui::Dock(const std::string &id, const std::vector<DockSpec> &buttons, float cx, float y) {
    const Metrics &m = theme.m;
    const float pitch = m.dock_button + m.dock_gap, w = static_cast<float>(buttons.size()) * pitch + 2 * m.dock_pad_x;
    const float h = m.dock_button + 2 * m.dock_pad_y, x0 = cx - w / 2;
    RectFill(x0, y, x0 + w, y + h, theme.pal.surface_alt, m.radius_dock);
    const std::string outer = group_;
    BeginGroup(id);
    int activated = -1;
    for (size_t i = 0; i < buttons.size(); ++i) {
        const float bx = x0 + m.dock_pad_x + m.dock_gap / 2 + static_cast<float>(i) * pitch;
        if (DockButton(buttons[i], bx, y + m.dock_pad_y).activated) activated = static_cast<int>(i);
    }
    group_ = outer;
    return activated;
}

// ================================================================ sidebar list
// The category list of a [sidebar | content] page: entries 110 high with 6 above and below, the selected one in the
// accent with its bar, group headings and separators; it scrolls (edge padding 130, fading edges) and has the rule at
// its right. The focus selects: moving onto an entry answers its index.
int Ui::Sidebar(const std::string &id, const std::vector<SidebarItem> &items, int selected, const Rect &area) {
    const Palette &p = theme.pal;
    const Metrics &m = theme.m;
    const float x0 = area.x0 + 40, x1 = area.x1 - 20;
    const std::string outer = group_;
    BeginGroup(id);
    ScrollSpec spec;
    spec.edge = m.sidebar_edge;
    spec.bar = false;
    spec.fade = m.sidebar_fade;
    spec.rail = true;
    const std::string key = id + ".scroll";
    const float off = BeginScroll(key, Rect{area.x0 + 20, area.y0, area.x1, area.y1}, spec);
    float y = area.y0 + 14 - off;
    int picked = -1;
    bool any_focus = false;
    for (size_t i = 0; i < items.size(); ++i) {
        const SidebarItem &e = items[i];
        if (e.separator) {
            RectFill(x0 + 38, y + 10, x1 - 38, y + 10 + m.rule, p.rule);
            y += 20 + m.rule;
        }
        if (!e.heading.empty()) {
            y += 22;
            TextFit(Weight::SemiBold, 23, x0 + 38, y, p.text_muted, e.heading, x1 - x0 - 38 - 24);
            y += 23 * kLine + 4;
        }
        const float top = y + 6, bottom = top + m.sidebar_item;
        const std::string sid = id + ":" + e.key;
        const bool is_selected = static_cast<int>(i) == selected, focused = Focused(sid);
        any_focus = any_focus || focused;
        HoverFill(sid, x0, top, x1, bottom, m.radius_control);
        if (focused) FocusRing(x0, top, x1, bottom, m.radius_control, p.focus_fill, m.ring);
        if (is_selected) RectFill(x0 + 32, top + 19, x0 + 38, top + 91, p.accent, 1.5f);
        const uint32_t fg = is_selected ? p.accent : p.text;
        float tx = x0 + 68;
        if (e.art.Set()) {
            DrawArt(e.art, tx, top + (m.sidebar_item - 48) / 2, 48);
            tx += 48 + 18;
        } else if (!e.icon.empty()) {
            Icon(e.icon, tx, top + 35, 40, fg, 1.8f);
            tx += 40 + 18;
        }
        float right = x1 - 24;
        if (e.locked) {
            Icon("lock", right - 30, top + 40, 30, fg, 2, 0.6f);
            right -= 30 + 14;
        }
        TextFit(Weight::Regular, theme.type.row, tx, top + (m.sidebar_item - theme.type.row * kLine) / 2, fg, e.title, right - tx);
        const Reply reply = Stop(sid, Rect{x0, top, x1, bottom}, is_selected ? kStopDefault : 0u);
        if ((focused || reply.activated) && !is_selected) picked = static_cast<int>(i);
        y = bottom + 6;
    }
    EndScroll(y + off - area.y0 + 14);
    // coming back into the list returns to the selected entry, not to where the focus last was in it
    if (!any_focus && selected >= 0 && selected < static_cast<int>(items.size()))
        mem_[CurrentLayer()].groups[id] = id + ":" + items[static_cast<size_t>(selected)].key;
    group_ = outer;
    RectFill(area.x1, area.y0 + 22, area.x1 + m.rule, area.y1, p.rule);
    return picked;
}

// ================================================================ controllers and glyphs
void Ui::PadPicture(PadFamily family, float x, float y, float size, PadPictureOptions options) {
    if (!options.fonts) options.fonts = fonts_;
    options.unit = stage_.scale;
    options.alpha *= alpha_;
    DrawPadPicture(dl_, family, P(x + size / 2, y + size / 2), size * stage_.scale, theme, options);
}

GlyphStyle Ui::GlyphLook(float a, const char *key) const {
    GlyphStyle st;
    st.fonts = fonts_;
    st.unit = stage_.scale;
    st.fill = C(theme.pal.glyph, a);
    st.ink = C(theme.pal.on_glyph, a);
    st.colour = glyph_colours;
    st.alpha = a * alpha_;
    st.label = key;
    return st;
}

float Ui::ButtonGlyphWidth(PadFamily family, kit::Glyph glyph, float size, const char *key) const {
    return kit::ButtonGlyphWidth(family, glyph, size * stage_.scale, GlyphLook(1, key)) / stage_.scale;
}

float Ui::ButtonGlyph(PadFamily family, kit::Glyph glyph, float x, float cy, float size, float a, const char *key) {
    const GlyphStyle st = GlyphLook(a, key);
    const float w = kit::ButtonGlyphWidth(family, glyph, size * stage_.scale, st) / stage_.scale;
    DrawButtonGlyph(dl_, family, glyph, P(x + w / 2, cy), size * stage_.scale, theme, st);
    return w;
}

// ================================================================ hint bar
// A hint's glyph (42 high): the button that gives the role on the controller in use (SetPadFamily: a disc with its
// letter or shape, a pill for LB / L1, three lines for Start, an arrow for a direction), or, after the keyboard or
// the mouse, a key cap with the key's name.
float Ui::HintGlyphWidth(Pad b, float k) const {
    const PadFamily family = GlyphFamily();
    const char *key = family == PadFamily::Keyboard ? strings.key_names[static_cast<int>(b) % static_cast<int>(Pad::Count)].c_str() : nullptr;
    return ButtonGlyphWidth(family, GlyphFor(b, face_layout_), 42 * k, key);
}

float Ui::HintGlyph(Pad b, float x, float cy, float k) {
    const PadFamily family = GlyphFamily();
    const char *key = family == PadFamily::Keyboard ? strings.key_names[static_cast<int>(b) % static_cast<int>(Pad::Count)].c_str() : nullptr;
    return ButtonGlyph(family, GlyphFor(b, face_layout_), x, cy, 42 * k, 1, key);
}

void Ui::HintBar(const std::vector<Hint> &hints, float top, bool picture, float k) {
    const Palette &p = theme.pal;
    const float m = theme.m.margin;
    if (top < 0) top = H() - theme.m.hint_bar;
    const float cy = top + theme.m.hint_bar / 2, x0 = m, x1 = W() - m, icon_x = m + 26;
    RectFill(x0, top, x1, top + theme.m.rule, p.rule);
    // what is in the player's hands: the controller (with the "connected" dot), else the keyboard
    if (!picture) {
    } else if (GlyphFamily() == PadFamily::Keyboard) {
        Icon("keyboard", icon_x, cy - 31, 62, p.glyph, 1.8f);
    } else if (pad_family_ != PadFamily::Generic) { // the controller in use, solid as the generic one below
        PadPictureOptions picture;
        picture.solid = true;
        picture.connected = pad_present_;
        PadPicture(pad_family_, icon_x, cy - 33, 66, picture);
    } else {
        IconFill("fill.gamepad", icon_x, cy - 33, 66, p.glyph, p.background);
        if (pad_present_) {
            Disc(icon_x + 66 + 6 - 11, cy + 33 - 4 - 11, 11, p.background);
            Disc(icon_x + 66 + 6 - 11, cy + 33 - 4 - 11, 7, p.good);
        }
    }
    HintRow(hints, x1 - 16, cy, k);
}

// right to left from x1: each hint is padding 14, the glyph, 14, the label (34), [10, the badge,] padding 14; 6
// between. A hint without a button has no glyph and no gap for it.
void Ui::HintRow(const std::vector<Hint> &hints, float x1, float cy, float k) {
    const Palette &p = theme.pal;
    const float em = theme.type.hint * k, bem = 21 * k;
    const uint32_t layer = CurrentLayer();
    const bool on_top = layer == stack_.back().uid;
    float x = x1;
    for (auto it = hints.rbegin(); it != hints.rend(); ++it) {
        const bool glyph = it->button != Pad::Count;
        const float lw = TextWidth(Weight::Regular, em, it->label), gw = glyph ? HintGlyphWidth(it->button, k) + 14 * k : 0;
        const float bw = !it->badge.empty() ? std::max(36 * k, TextWidth(Weight::Bold, bem, it->badge) + 20 * k) : it->dot ? 16 * k : 0;
        const float w = (14 + 14) * k + gw + lw + (bw > 0 ? 10 * k + bw : 0);
        x -= w;
        // a hint is a button for the pointer, never a focus stop
        const float hy0 = cy - (21 + 10) * k, hy1 = cy + (21 + 10) * k;
        HintBox box;
        box.r = Rect{x, hy0, x + w, hy1};
        box.button = glyph ? it->button : Pad::Count;
        box.layer = layer;
        box.id = glyph ? std::string() : it->id;
        if (on_top && !hover_hint_.empty() && hover_hint_ == HintKey(&box)) {
            const bool down = pressed_ && !dragged_ && press_hint_ == hover_hint_;
            RectFill(x, hy0, x + w, hy1, down ? p.pressed : p.hover, 12 * k);
        }
        hints_.push_back(box);
        if (glyph) HintGlyph(it->button, x + 14 * k, cy, k);
        const float lx = x + 14 * k + gw;
        Text(Weight::Regular, em, lx, cy - em * kLine / 2 - k, p.text, it->label);
        if (!it->badge.empty()) { // a count, in the accent
            const float bx = lx + lw + 10 * k;
            RectFill(bx, cy - 18 * k, bx + bw, cy + 18 * k, p.accent, 18 * k);
            Text(Weight::Bold, bem, bx + (bw - TextWidth(Weight::Bold, bem, it->badge)) / 2, cy - bem * kLine / 2, p.on_accent, it->badge);
        } else if (it->dot) {
            Disc(lx + lw + 10 * k + 8 * k, cy, 8 * k, p.accent);
        }
        x -= 6 * k;
    }
}

Rect Ui::BeginDrawer(const DrawerSpec &d) {
    const Palette &p = theme.pal;
    const float bottom = d.bottom < 0 ? H() : d.bottom, header = theme.m.header, w = std::min(d.width, W());
    const Rect body{W() - w, 0, W(), bottom};
    RectFill(0, 0, W(), bottom, p.dim);
    BeginLayer(d.id, body, true);
    RectFill(body.x0, body.y0, body.x1, body.y1, p.background, theme.m.radius_sheet, 1, ImDrawFlags_RoundCornersLeft);
    const float icon_x = body.x0 + 52, title_x = icon_x + 48 + 18;
    if (d.art.Set()) DrawArt(d.art, icon_x, (header - 48) / 2 + 5, 48);
    else Icon(d.icon, icon_x, (header - 48) / 2 + 5, 48, p.text, 1.8f);
    float title_w = w - 52 - 48 - 18 - 60;
    if (!d.subtitle.empty()) { // muted, at the right; the title gives way to it, down to half the room
        const float em = theme.type.body, sw = std::min(TextWidth(Weight::Regular, em, d.subtitle), title_w / 2);
        TextFit(Weight::Regular, em, body.x1 - 60 - sw, (header - em * kLine) / 2 + 5, p.text_muted, d.subtitle, sw);
        title_w -= sw + 24;
    }
    TextFit(Weight::Regular, theme.type.title, title_x, (header - theme.type.title * kLine) / 2 + 5, p.text, d.title, title_w);
    RectFill(body.x0 + 44, header - theme.m.rule, body.x1 - 44, header, p.rule);
    return body;
}

} // namespace kit
