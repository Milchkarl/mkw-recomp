// The "whats_new" page: the releases' notes as MKWMP's What's New page shows its changelog (github.com/anarqz/mkwmp,
// launcher/src/Mkwmp.App/Views/WhatsNewPage.xaml, released under MIT in this repo by its author): the program and its
// version at the right of the header; while an update is offered, a card in the accent with its button and the new
// release's highlights; then one card a release, newest first: its version, its date ("Not released" for a build that
// is none), "This version" on the one in use, and its notes (kit_doc.h). Each block of the notes is a stop that does
// nothing, so a controller's directions read down the page and it scrolls with them.
#include "whats_new_view.h"

#include "pages_layout.h"

extern "C" {
#include "ui_text.h"
}

using namespace kit;

namespace pages {

namespace {

std::string T(UiTextId id) { return menu_text(id); }

const float kPad = 32;   // inside a card

// A pill of text with its left at x, centred on cy: its width.
float pill(Ui &ui, float x, float cy, const std::string &text, uint32_t fill, float fill_a, uint32_t colour) {
    const float em = ui.theme.type.caption, h = 42, w = ui.TextWidth(Weight::SemiBold, em, text) + 2 * 18;
    ui.RectFill(x, cy - h / 2, x + w, cy + h / 2, fill, h / 2, fill_a);
    ui.Text(Weight::SemiBold, em, x + 18, cy - em * kLine / 2, colour, text);
    return w;
}

// The accent bar at the left of a card beside the block that has the focus.
void focus_bar(Ui &ui, const std::string &stop, float x, float y0, float y1) {
    if (ui.Focused(stop)) ui.RectFill(x, y0 + 4, x + 5, y1 - 4, ui.theme.pal.accent, 2.5f);
}

bool on_screen(const PageRect &r, float y0, float y1) { return y1 >= r.y - 60 && y0 <= r.y + r.h + 60; }

// The update on offer, or on its way: its card, with the highlights of its notes when they are known. Its height.
float update_card(Ui &ui, WhatsNewView &v, const lay::Column &c, const PageRect &r, float y, WhatsNewOut *out) {
    const Palette &p = ui.theme.pal;
    const TypeScale &t = ui.theme.type;
    const UpdateState &u = v.u;
    const bool offer = u.phase == UPDATE_OFFER, failed = u.phase == UPDATE_FAILED;
    const bool busy = u.phase == UPDATE_FETCHING || u.phase == UPDATE_READY || u.phase == UPDATE_PREPARING;
    std::string title;
    if (offer) title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_TITLE), u.tag);
    else if (u.phase == UPDATE_FETCHING) title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_FETCHING), u.tag);
    else if (busy) title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_PREPARING), u.tag);
    else if (u.phase == UPDATE_PREPARED) title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_PREPARED), u.tag);
    else title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_FAILED), u.error);

    ButtonSpec go;
    go.id = "whats_new.update";
    go.kind = ButtonKind::Primary;
    go.is_default = true;
    if (offer) go.icon = "download", go.label = T(UI_LAUNCH_UPDATE_NOW), go.enabled = !v.setup_running;
    else go.label = T(UI_TOOLS_UPDATES);
    const float bw = ui.ButtonWidth(go), lh = t.heading * kLine;
    const float tx = c.x0 + kPad + 70, tw = c.x1 - kPad - bw - 32 - tx;
    const float th = lay::text_h(ui, Weight::SemiBold, t.heading, title, tw, lh), head = std::max(88.0f, th);

    v.highlights_doc.Set(failed ? std::string() : v.highlights);
    const float in_x0 = c.x0 + kPad, in_x1 = c.x1 - kPad, in_pad = 28;
    const float hl = v.highlights_doc.Empty() ? 0 : v.highlights_doc.Layout(ui, in_x1 - in_x0 - 2 * in_pad);
    const float inner = hl > 0 ? 2 * in_pad + hl - 14 : 0;   // the doc's own room above its first and below its last
    const float h = kPad + head + (inner > 0 ? 28 + inner : 0) + kPad;

    lay::card(ui, c.x0, y, c.x1, y + h, lay::Tone::Accent);
    const uint32_t col = failed ? p.bad : p.accent;
    if (busy) ui.Spinner(c.x0 + kPad + 22, y + kPad + head / 2, 44);
    else ui.Icon(failed ? "warning" : u.phase == UPDATE_PREPARED ? "refresh" : "download", c.x0 + kPad, y + kPad + (head - 44) / 2, 44, col);
    ui.TextWrap(Weight::SemiBold, t.heading, tx, y + kPad + (head - th) / 2, p.text, title, tw, lh);
    if (ui.Button(go, c.x1 - kPad - bw, y + kPad + (head - 88) / 2).activated) (offer ? out->update_now : out->update) = true;
    if (inner > 0) {
        const float iy = y + kPad + head + 28;
        ui.RectFill(in_x0, iy, in_x1, iy + inner, p.surface, ui.theme.m.radius_card);
        v.highlights_doc.Draw(ui, in_x0 + in_pad, iy + in_pad - 8, r.y, r.y + r.h, p.text, p.accent);
    }
    return h;
}

// Release i's card: its heading line and its notes, each block a stop. Its height.
float release_card(Ui &ui, WhatsNewView &v, size_t i, const lay::Column &c, const PageRect &r, float y, bool first_default) {
    const Palette &p = ui.theme.pal;
    const TypeScale &t = ui.theme.type;
    const ReleaseNote &rel = v.releases[i];
    Doc &doc = v.docs[i];
    doc.Set(rel.notes);
    const float vh = t.title * kLine, dh = doc.Empty() ? 0 : doc.Layout(ui, c.w() - 2 * kPad);
    const float top = y + kPad + vh - 4;   // the notes' first block keeps its own room above
    const float h = top - y + (dh > 0 ? dh - 10 : 4) + kPad;
    const std::string id = "whats_new.r" + std::to_string(i);
    const bool shown = on_screen(r, y, y + h);
    if (shown) {
        lay::card(ui, c.x0, y, c.x1, y + h, lay::Tone::Plain);
        float x = c.x0 + kPad;
        const float cy = y + kPad + vh / 2;
        ui.Text(Weight::Bold, t.title, x, y + kPad, p.text, rel.version);
        x += ui.TextWidth(Weight::Bold, t.title, rel.version) + 22;
        const std::string when = rel.unreleased ? T(UI_WHATS_NEW_UNRELEASED) : rel.date;
        if (!when.empty()) {
            ui.Text(Weight::Regular, t.body, x, cy - t.body * kLine / 2 + 3, p.text_muted, when);
            x += ui.TextWidth(Weight::Regular, t.body, when) + 22;
        }
        if (static_cast<int>(i) == v.running) x += pill(ui, x, cy + 2, T(UI_WHATS_NEW_THIS), p.accent_soft, 1, p.accent) + 14;
        if (rel.prerelease) pill(ui, x, cy + 2, T(UI_WHATS_NEW_PRERELEASE), p.warn, 0.16f, p.warn);
        focus_bar(ui, id, c.x0 + 10, y + kPad, y + kPad + vh);
    }
    ui.Stop(id, Rect{c.x0, y + kPad, c.x1, y + kPad + vh}, kStopInert | (first_default ? kStopDefault : 0u));
    const std::vector<DocBlock> &blocks = doc.Blocks();
    for (size_t k = 0; k < blocks.size(); ++k) {
        const DocBlock &b = blocks[k];
        const float b0 = top + b.top, b1 = b0 + b.h;
        const std::string stop = id + "." + std::to_string(k);
        if (shown && on_screen(r, b0, b1)) {
            doc.DrawBlock(ui, k, c.x0 + kPad, top, p.text, p.accent);
            focus_bar(ui, stop, c.x0 + 10, b0, b1);
        }
        ui.Stop(stop, Rect{c.x0, b0, c.x1, b1}, kStopInert);
    }
    return h;
}

}  // namespace

WhatsNewOut whats_new_view(Ui &ui, WhatsNewView &v, const PageRect &r) {
    WhatsNewOut out;
    const Palette &p = ui.theme.pal;
    const TypeScale &t = ui.theme.type;
    const Metrics &m = ui.theme.m;

    // the header's right: the program and its version, as MKWMP's page names its launcher
    const std::string app = "MKW Recomp " + v.version;
    ui.Text(Weight::Regular, t.section, ui.W() - m.margin - 44 - ui.TextWidth(Weight::Regular, t.section, app), m.header / 2 - t.section * kLine / 2 + 5,
            p.text_muted, app);

    const lay::Column c = lay::column(ui, r, 1260);
    const UpdateState &u = v.u;
    const bool offered = u.tag[0] && (u.phase == UPDATE_OFFER || u.phase == UPDATE_FETCHING || u.phase == UPDATE_READY ||
                                      u.phase == UPDATE_PREPARING || u.phase == UPDATE_PREPARED || (u.phase == UPDATE_FAILED && u.bytes > 0));
    const float off = lay::begin_scroll(ui, "whats_new", r);
    float y = r.y + 26 - off;

    if (offered) y += update_card(ui, v, c, r, y, &out) + 44;

    v.docs.resize(v.releases.size());
    for (size_t i = 0; i < v.releases.size(); ++i) y += release_card(ui, v, i, c, r, y, i == 0 && !offered) + 28;

    if (v.releases.empty()) {
        if (v.loading) {
            ui.Spinner(c.x0 + 22, y + t.body_line / 2, 44);
            y += lay::para(ui, T(UI_WHATS_NEW_LOADING), c.x0 + 70, y, c.x1, p.text_muted, t.body, t.body_line) + 28;
        } else {
            y += lay::para(ui, T(UI_WHATS_NEW_EMPTY), c.x0, y, c.x1, p.text_muted, t.body, t.body_line) + 28;
        }
    }

    RowSpec all;
    all.id = "whats_new.all";
    all.icon = "globe";
    all.label = T(UI_WHATS_NEW_ALL);
    all.kind = RowKind::Chevron;
    all.is_default = !offered && v.releases.empty();
    const Reply a = ui.ActionRow(all, c.x0, y, c.x1);
    if (a.activated) out.all = true;
    y += a.h;

    lay::end_scroll(ui, y, off, r);
    return out;
}

}  // namespace pages
