// The "update" page: the update offered, its download, its setup beside the version played, and Restart with it; Check
// now and Undo update. The same states as the start screen's update card (ui/launcher/launcher.cpp update_card) and
// Tools page's Updates group, on one page; update.cpp calls update_check_start, update_fetch_start, update_apply and
// update_revert from what this answers.
#include "update_view.h"

#include <vector>

#include "pages_layout.h"
#include "setup_view.h"

extern "C" {
#include "ui_text.h"
}

using namespace kit;

namespace pages {

namespace {

std::string T(UiTextId id) { return menu_text(id); }

// One card for a state of the update: a title, a detail, a bar, buttons. The index of the button pressed, or -1.
struct Body {
    lay::Tone tone = lay::Tone::Accent;
    std::string title, detail, bar_text;
    float frac = -1;
    bool bar = false, busy = false;
    std::vector<ButtonSpec> buttons;
};

int card(Ui &ui, const lay::Column &c, float *y, const Body &b) {
    const Palette &p = ui.theme.pal;
    const TypeScale &t = ui.theme.type;
    const float pad = 30, tw = c.w() - 2 * pad - (b.busy ? 70 : 0);
    const float lh = t.heading * kLine;
    const float th = lay::text_h(ui, Weight::SemiBold, t.heading, b.title, tw, lh);
    const float dh = b.detail.empty() ? 0 : 8 + lay::text_h(ui, Weight::Regular, t.caption, b.detail, c.w() - 2 * pad, t.caption_line);
    const float bh = b.bar ? 24 + 14 + 10 + t.caption_line : 0;
    const float kh = b.buttons.empty() ? 0 : 24 + 88;
    const float h = pad + th + dh + bh + kh + pad;
    const float y0 = *y;
    lay::card(ui, c.x0, y0, c.x1, y0 + h, b.tone);
    const uint32_t col = b.tone == lay::Tone::Plain ? p.text : lay::tone_colour(ui, b.tone);
    float x = c.x0 + pad, yy = y0 + pad;
    if (b.busy) {
        ui.Spinner(x + 22, yy + lh / 2, 44);
        x += 70;
    }
    ui.TextWrap(Weight::SemiBold, t.heading, x, yy, col, b.title, tw, lh);
    yy += th;
    if (dh > 0) {
        yy += 8;
        yy += ui.TextWrap(Weight::Regular, t.caption, c.x0 + pad, yy, p.text_muted, b.detail, c.w() - 2 * pad, t.caption_line);
    }
    if (b.bar) {
        yy += 24;
        lay::progress(ui, c.x0 + pad, yy + 7, c.x1 - pad, b.frac, p.accent);
        yy += 14 + 10;
        ui.Text(Weight::Regular, t.caption, c.x0 + pad, yy, p.text_muted, b.bar_text);
        yy += t.caption_line;
    }
    int pressed = -1;
    if (kh > 0) {
        yy += 24;
        float bx = c.x0 + pad;
        for (size_t i = 0; i < b.buttons.size(); ++i) {
            const Reply r = ui.Button(b.buttons[i], bx, yy);
            if (r.activated) pressed = static_cast<int>(i);
            bx += r.w + 24;
        }
    }
    *y = y0 + h + 24;
    return pressed;
}

ButtonSpec button(const char *id, const std::string &label, ButtonKind kind, bool def, bool enabled = true, const char *icon = "") {
    ButtonSpec b;
    b.id = id;
    b.label = label;
    b.kind = kind;
    b.is_default = def;
    b.enabled = enabled;
    b.icon = icon;
    return b;
}

}  // namespace

UpdateOut update_view(Ui &ui, UpdateView &v, const PageRect &r) {
    UpdateOut out;
    const Palette &p = ui.theme.pal;
    const lay::Column c = lay::column(ui, r, 1100);
    UpdateState u = v.u;
    const bool failed = u.phase == UPDATE_FAILED && u.tag[0];
    if (u.phase == UPDATE_READY) u.phase = UPDATE_PREPARING;   // READY: starting it
    const bool busy = u.phase == UPDATE_FETCHING || u.phase == UPDATE_PREPARING;

    const float off = lay::begin_scroll(ui, "update", r);
    float y = r.y + 16 - off;

    if (!v.just_updated.empty())
        y += lay::state_line(ui, lay::Tone::Good, lay::fmt(menu_text(UI_LAUNCH_UPDATED), v.just_updated.c_str()), c.x0, y, c.x1) + 16;

    Body b;
    int hit = -1;
    if (failed) {
        b.tone = lay::Tone::Bad;
        b.title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_FAILED), u.error);
        b.buttons.push_back(button("update.retry", T(UI_LAUNCH_RETRY), ButtonKind::Primary, true, true, "refresh"));
        if (card(ui, c, &y, b) == 0) out.fetch = true;
    } else if (u.phase == UPDATE_OFFER) {
        b.title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_TITLE), u.tag);
        b.detail = lay::fmt(menu_text(UI_LAUNCH_UPDATE_DETAIL), v.version.c_str(), static_cast<int>((u.bytes + (1 << 19)) >> 20));
        b.buttons.push_back(button("update.now", T(UI_LAUNCH_UPDATE_NOW), ButtonKind::Primary, true, !v.setup_running, "download"));
        b.buttons.push_back(button("update.notes", T(UI_LAUNCH_WHATS_NEW), ButtonKind::Outline, false));
        hit = card(ui, c, &y, b);
        if (hit == 0) out.fetch = true;
        if (hit == 1) out.notes = true;
    } else if (u.phase == UPDATE_FETCHING) {
        b.title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_FETCHING), u.tag);
        b.busy = b.bar = true;
        b.frac = u.total > 0 ? static_cast<float>(u.done) / static_cast<float>(u.total) : -1;
        b.bar_text = lay::fmt("%lld / %lld MB", u.done >> 20, u.total >> 20);
        card(ui, c, &y, b);
    } else if (u.phase == UPDATE_PREPARING) {
        b.title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_PREPARING), u.tag);
        b.busy = b.bar = true;
        b.frac = u.total > 0 ? static_cast<float>(u.done) / static_cast<float>(u.total) : -1;
        b.bar_text = u.step >= 0 && u.step < SETUP_STEPS ? setup_step_name(u.step) : "";
        card(ui, c, &y, b);
    } else if (u.phase == UPDATE_PREPARED) {
        b.title = lay::fmt(menu_text(UI_LAUNCH_UPDATE_PREPARED), u.tag);
        if (u.error[0]) b.detail = lay::fmt(menu_text(UI_LAUNCH_UPDATE_PREPARE_FAILED), u.error);
        b.buttons.push_back(button("update.restart", T(UI_LAUNCH_UPDATE_RESTART), ButtonKind::Primary, true, true, "refresh"));
        if (card(ui, c, &y, b) == 0) out.restart = true;
    } else if (u.phase == UPDATE_CHECKING) {
        b.tone = lay::Tone::Plain;
        b.title = T(UI_TOOLS_CHECKING);
        b.busy = true;
        card(ui, c, &y, b);
    } else if (u.phase == UPDATE_CURRENT) {
        y += lay::state_line(ui, lay::Tone::Good, T(UI_TOOLS_UPDATE_CURRENT), c.x0, y, c.x1) + 20;
    } else if (u.phase == UPDATE_FAILED) {   // a failed check: no release to offer
        y += lay::para(ui, lay::fmt(menu_text(UI_TOOLS_FAILED), u.error), c.x0, y, c.x1, p.warn, ui.theme.type.body, ui.theme.type.body_line) + 20;
    }

    y += ui.Section(T(UI_TOOLS_UPDATES), c.x0, y, c.x1, 16);
    RowSpec ver;
    ver.id = "update.version";
    ver.label = lay::fmt(menu_text(UI_TOOLS_VERSION), v.version.c_str());
    ver.stop = false;
    y += ui.Row(ver, c.x0, y, c.x1).h;
    if (!v.managed) {
        RowSpec check;
        check.id = "update.check";
        check.icon = "refresh";
        check.label = T(UI_TOOLS_CHECK);
        check.enabled = u.phase != UPDATE_CHECKING && u.phase != UPDATE_PREPARED && !busy;
        const Reply a = ui.ActionRow(check, c.x0, y, c.x1);
        if (a.activated) out.check = true;
        y += a.h;
    }
    RowSpec news;
    news.id = "update.news";
    news.icon = "star";
    news.label = T(UI_LAUNCH_WHATS_NEW);
    news.kind = RowKind::Chevron;
    const Reply n = ui.ActionRow(news, c.x0, y, c.x1);
    if (n.activated) out.whats_new = true;
    y += n.h;
    if (!v.previous.empty()) {
        RowSpec undo;
        undo.id = "update.undo";
        undo.icon = "arrowUp";
        undo.label = lay::fmt(menu_text(UI_TOOLS_UNDO_ROW), v.previous.c_str());
        undo.enabled = !busy && !v.setup_running;
        if (v.undo_error.empty()) undo.captions.push_back({T(UI_TOOLS_UNDO_NOTE), 0});
        else undo.captions.push_back({lay::fmt(menu_text(UI_TOOLS_FAILED), v.undo_error.c_str()), p.warn});
        const Reply a = ui.ActionRow(undo, c.x0, y, c.x1);
        y += a.h;
        if (a.activated) {
            ModalSpec m;
            m.id = "update.undo.ask";
            m.title = T(UI_TOOLS_UNDO);
            m.body = lay::fmt(menu_text(UI_TOOLS_UNDO_ASK), v.previous.c_str());
            ModalAction go;
            go.label = T(UI_TOOLS_UNDO);
            go.kind = ButtonKind::Danger;
            m.actions.push_back(go);
            m.bottom = T(UI_LAUNCH_CANCEL);
            ui.OpenModal(m);
        }
    }
    const ModalResult asked = ui.PollModal("update.undo.ask");
    if (asked.state == ModalResult::Action && asked.index == 0) out.undo = true;

    lay::end_scroll(ui, y, off, r);
    return out;
}

}  // namespace pages
