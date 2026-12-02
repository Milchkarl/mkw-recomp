// A mod's page on screen (shell_modpage.h): registry descriptors drawn with the kit.
#include "shell_modpage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "kit_icons.h"
#include "ui/launcher/launcher_players.h"

extern "C" {
#include "ui_text.h"
}

namespace shell {

namespace {

const char *const kStop = "mp:";         // before a descriptor's id: the kit's stop
const char *const kSide = "mp.side";     // the sidebar list
const char *const kActions = "mp.actions"; // the modal of a list item's actions
const char *const kAsk = "mp.ask";         // the modal of a build's question

uint32_t ToneColour(const kit::Palette &p, uint32_t tone) {
    switch (tone) {
    case MKW_UI_TONE_DIM: return p.text_muted;
    case MKW_UI_TONE_INFO: return p.accent;
    case MKW_UI_TONE_OK: return p.good;
    case MKW_UI_TONE_WARN: return p.warn;
    case MKW_UI_TONE_ERROR: return p.bad;
    default: return p.text;
    }
}

std::vector<kit::Caption> Captions(const char *desc) {
    std::vector<kit::Caption> c;
    if (desc && *desc) c.push_back({desc, 0});
    return c;
}

// A range's value as its row shows it. The format is the registry's to check (registry.c fmt_ok: one double
// conversion and nothing else that reads an argument), so it is safe to hand to snprintf.
std::string RangeText(const char *fmt, double v) {
    char out[96];
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#endif
    snprintf(out, sizeof out, fmt && *fmt ? fmt : "%g", v);
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
    return out;
}

} // namespace

std::string OwnerName(uint32_t owner) {
    char name[UI_ID_MAX];
    return ui_reg_owner_name(owner, name, sizeof name) ? std::string(name) : std::string();
}

bool FindModPage(const std::string &mod, const std::string &page, UiReg *out) {
    if (mod.empty() || page.empty()) return false;
    // a mod may have several plugin files, each an owner of its own under the mod's name
    for (uint32_t owner = 1; owner < UI_OWNERS; ++owner) {
        if (ui_reg_owner_state(owner) != UI_OWNER_OPEN || OwnerName(owner) != mod) continue;
        if (ui_reg_find(owner, MKW_UI_PAGE, page.c_str(), out)) return true;
    }
    return false;
}

std::string NamedIcon(uint32_t icon_kind, const char *icon) {
    return icon_kind == MKW_UI_ICON_NAMED && icon && *icon && kit::HasIcon(icon) ? std::string(icon) : std::string();
}

kit::Art IconArt(uint32_t icon_kind, const char *name, uint32_t texture_handle, TextureFn texture) {
    kit::Art art;
    if (icon_kind != MKW_UI_ICON_TEXTURE && icon_kind != MKW_UI_ICON_AVATAR) return art;
    art.image = texture && texture_handle ? texture(texture_handle) : 0;
    if (icon_kind == MKW_UI_ICON_AVATAR) art.avatar = art.round = true, art.name = name ? name : "";
    return art;
}

bool DrawModDrawer(kit::Ui &ui, ModPage &page, const UiReg &reg, const std::string &layer, const std::string &fallback, bool entered,
                   TextureFn texture) {
    const kit::Metrics &m = ui.theme.m;
    kit::DrawerSpec spec;
    spec.id = layer;
    spec.icon = NamedIcon(reg.icon_kind, reg.icon);
    if (spec.icon.empty()) spec.icon = "package";
    spec.art = IconArt(reg.icon_kind, reg.icon, reg.icon_texture, texture);
    spec.title = reg.title[0] ? reg.title : fallback;
    spec.subtitle = reg.text;
    spec.width = kModDrawerWidth;
    const kit::Rect body = ui.BeginDrawer(spec);
    page.InDrawer(true);
    const bool keep = page.Draw(ui, reg, PageRect{body.x0, m.header, body.W(), body.y1 - m.header - m.hint_bar}, entered, texture);
    ui.HintRow({{kit::Pad::Back, ui.strings.back}, {kit::Pad::Accept, ui.strings.ok}}, body.x1 - m.margin - 16, body.y1 - m.hint_bar / 2);
    ui.EndDrawer();
    return keep;
}

ModPage::ModPage() : page_pass_(ui_pass_new()), entry_pass_(ui_pass_new()) {}

ModPage::~ModPage() {
    Leave();
    ui_pass_free(page_pass_);
    ui_pass_free(entry_pass_);
}

void ModPage::Leave() {
    if (page_serial_) ui_reg_events_drop(page_serial_);
    if (entry_serial_) ui_reg_events_drop(entry_serial_);
    page_serial_ = entry_serial_ = 0;
    held_.clear();
    action_serial_ = 0;
    ask_key_.clear(), ask_done_.clear(); // (the modal itself goes at the next frame of a page: Draw)
    ask_item_ = nullptr;
}

void ModPage::Send(uint32_t serial, const UiItem &it, uint32_t type, int32_t ivalue, double num, const char *text) {
    ui_reg_event(serial, it.id, type, ivalue, num, text);
    if (type != UI_EV_VALUE) return;
    Held &h = held_[std::to_string(serial) + "/" + it.id];
    h.num = it.kind == UI_ITEM_RANGE ? num : ivalue;
    h.text = text ? text : "";
    h.frames = 3; // this frame's event reaches the next build; its answer is drawn the frame after
}

const ModPage::Held *ModPage::HeldFor(uint32_t serial, const char *id) const {
    const auto it = held_.find(std::to_string(serial) + "/" + id);
    return it == held_.end() ? nullptr : &it->second;
}

bool ModPage::Back(kit::Ui &ui) {
    if (!sidebar_ || selected_.empty()) return false;
    const std::string side = std::string(kSide) + ":";
    if (ui.Focus().compare(0, side.size(), side) == 0) return false; // on the sidebar already: the page goes
    ui.SetFocus(side + selected_);
    return true;
}

bool ModPage::Draw(kit::Ui &ui, const UiReg &reg, PageRect r, bool entered, TextureFn texture) {
    if (!page_pass_ || !entry_pass_) return false;
    for (auto it = held_.begin(); it != held_.end();) it = --it->second.frames <= 0 ? held_.erase(it) : std::next(it);
    const kit::Metrics &m = ui.theme.m;
    UiBuildInfo info;
    info.host = host_;
    info.scale = ui.Scale();
    info.language = menu_lang();
    info.profile_name = host_ == MKW_UI_HOST_GAME ? profile_.c_str() : launcher_player_name();
    sidebar_ = reg.variant == MKW_UI_LAYOUT_SIDEBAR_CONTENT && !drawer_;
    const bool entries_shown = reg.variant == MKW_UI_LAYOUT_SIDEBAR_CONTENT; // in a drawer: the first, without a sidebar

    // the sidebar's entries, and the one shown
    UiReg navs[UI_OWNER_NAVS];
    int n_navs = 0, shown = -1;
    std::vector<kit::SidebarItem> entries;
    if (entries_shown) {
        const int all = ui_reg_list(MKW_UI_NAV_ITEM, reg.owner, reg.id, navs, UI_OWNER_NAVS);
        for (int i = 0; i < all; ++i) {
            if (navs[i].flags & MKW_UI_HIDDEN) continue;
            navs[n_navs] = navs[i];
            kit::SidebarItem e;
            e.key = navs[i].id;
            e.title = navs[i].title;
            e.icon = NamedIcon(navs[i].icon_kind, navs[i].icon);
            e.art = IconArt(navs[i].icon_kind, navs[i].icon, navs[i].icon_texture, texture);
            e.locked = (navs[i].flags & MKW_UI_DISABLED) != 0;
            entries.push_back(e);
            if (selected_ == navs[i].id) shown = n_navs;
            ++n_navs;
        }
        if (shown < 0 && n_navs > 0) shown = 0;
    }
    const std::string now_selected = shown >= 0 ? navs[shown].id : "";
    // an entry the player picked last frame (selected_ already names it) is opened in its first build too
    const bool entry_opened = entered || now_selected != built_;
    selected_ = built_ = now_selected;

    // the builds: the page's own, then the shown entry's
    const auto build = [&](UiPass *pass, uint32_t *last, const UiReg *what, bool opened) -> int {
        const uint32_t serial = what && what->build ? what->serial : 0;
        if (*last && *last != serial) ui_reg_events_drop(*last);
        *last = serial;
        if (!serial) return UI_BUILD_GONE;
        info.opened = opened;
        return ui_reg_build(pass, serial, &info);
    };
    const int page_built = build(page_pass_, &page_serial_, &reg, entered);
    if (page_built == UI_BUILD_FAULT) return false;
    const int entry_built = build(entry_pass_, &entry_serial_, shown >= 0 ? &navs[shown] : nullptr, entry_opened);
    if (entry_built == UI_BUILD_FAULT) return false;
    if (!entries_shown && page_built != UI_BUILD_OK) return false; // a [content] page without content

    const float pad = drawer_ ? 52 : 160;
    float x0 = r.x + pad, x1 = r.x + r.w - (drawer_ ? 56 : pad);
    const float top = r.y, bottom = r.y + r.h;
    if (sidebar_) {
        const kit::Rect area{m.margin, top, m.margin + m.sidebar, bottom};
        const int picked = ui.Sidebar(kSide, entries, shown, area);
        if (picked >= 0 && picked < n_navs) selected_ = navs[picked].id; // shown from the next frame on
        x0 = area.x1 + m.rule + 62;
        x1 = ui.W() - m.margin - 60;
    }
    ui.BeginGroup("mp.content");
    const float off = ui.BeginScroll("mp.scroll:" + std::string(reg.id) + "/" + now_selected, kit::Rect{x0 - 40, top, x1 + 40, bottom});
    float y = top + 8 - off;
    bool alive = true;
    view_y0_ = top, view_y1_ = bottom;
    ask_item_ = nullptr;
    if (page_built == UI_BUILD_OK) alive = Items(ui, page_pass_, page_serial_, x0, x1, &y, texture);
    if (alive && entry_built == UI_BUILD_OK) alive = Items(ui, entry_pass_, entry_serial_, x0, x1, &y, texture);
    ui.EndScroll(y + off - top + 40);
    ui.EndGroup();

    // the actions of a list item, asked in a modal: the answer is the item's event
    const kit::ModalResult res = ui.PollModal(kActions);
    if (res.state == kit::ModalResult::Choice && action_serial_ && res.index >= 0)
        ui_reg_event(action_serial_, action_item_.c_str(), UI_EV_ACTIVATE, 1 + res.index, 0, nullptr);
    if (res.state != kit::ModalResult::None && res.state != kit::ModalResult::Open) action_serial_ = 0;
    if (alive) Ask(ui);
    return alive;
}

bool ModPage::Items(kit::Ui &ui, UiPass *pass, uint32_t serial, float x0, float x1, float *py, TextureFn texture) {
    const kit::Palette &p = ui.theme.pal;
    const kit::TypeScale &type = ui.theme.type;
    int n = 0;
    const UiItem *items = ui_pass_items(pass, &n);
    float y = *py;
    for (int i = 0; i < n; ++i) {
        const UiItem &it = items[i];
        const bool enabled = !(it.flags & UI_ITEMF_DISABLED);
        const std::string id = std::string(kStop) + it.id;
        const Held *held = *it.id ? HeldFor(serial, it.id) : nullptr;
        switch (it.kind) {
        case UI_ITEM_SECTION: y += ui.Section(it.label, x0, y, x1) + 8; break;
        case UI_ITEM_TEXT:
            y += 12 + ui.TextWrap(kit::Weight::Regular, type.body, x0 + ui.theme.m.row_pad, y + 12, ToneColour(p, it.style), it.label,
                                  x1 - x0 - 2 * ui.theme.m.row_pad, type.body_line) + 12;
            break;
        case UI_ITEM_BUSY:
            ui.Spinner(x0 + ui.theme.m.row_pad + 22, y + 44);
            ui.TextFit(kit::Weight::Regular, type.body, x0 + ui.theme.m.row_pad + 62, y + 44 - type.body * kit::kLine / 2, p.text_muted, it.label,
                       x1 - x0 - 100);
            y += 88;
            break;
        case UI_ITEM_SPACER: y += std::clamp(it.h, 0.0f, 2000.0f); break;
        case UI_ITEM_IMAGE: {
            const float w = std::clamp(it.w, 0.0f, x1 - x0), h = std::clamp(it.h, 0.0f, 4000.0f);
            const ImTextureID tex = texture ? texture(it.texture) : 0;
            if (tex && w > 0 && h > 0) ui.DrawList()->AddImage(tex, ui.P(x0, y), ui.P(x0 + w, y + h), ImVec2(0, 0), ImVec2(1, 1), ui.C(0xFFFFFFFF));
            y += h;
            break;
        }
        case UI_ITEM_TOGGLE: {
            kit::RowSpec row;
            row.id = id, row.label = it.label, row.enabled = enabled, row.captions = Captions(it.desc);
            bool on = held ? held->num != 0 : it.ivalue != 0;
            const kit::Reply reply = ui.ToggleRow(row, &on, x0, y, x1);
            if (reply.changed && enabled) Send(serial, it, UI_EV_VALUE, on ? 1 : 0, 0, nullptr);
            y += reply.h;
            break;
        }
        case UI_ITEM_CHOICE: {
            kit::RowSpec row;
            row.id = id, row.label = it.label, row.enabled = enabled, row.captions = Captions(it.desc);
            std::vector<std::string> names;
            for (int k = 0; k < it.n_names; ++k) names.push_back(it.names[k]);
            int at = held ? static_cast<int>(held->num) : it.ivalue;
            const kit::Reply reply = enabled ? ui.ChoiceRow(row, names, &at, x0, y, x1) : ui.Row([&] {
                row.kind = kit::RowKind::Value;
                if (at >= 0 && at < it.n_names) row.value = names[static_cast<size_t>(at)];
                return row;
            }(), x0, y, x1);
            if (reply.changed) Send(serial, it, UI_EV_VALUE, at, 0, nullptr);
            y += reply.h;
            break;
        }
        case UI_ITEM_RANGE: {
            kit::RangeSpec range;
            range.id = id, range.label = it.label, range.enabled = enabled, range.captions = Captions(it.desc);
            range.min = static_cast<float>(it.lo), range.max = static_cast<float>(it.hi);
            range.step = static_cast<float>(it.step > 0 ? it.step : 1);
            const double now = held ? held->num : it.num;
            range.value_text = RangeText(it.fmt, now);
            float v = static_cast<float>(now);
            const kit::Reply reply = ui.RangeRow(range, &v, x0, y, x1);
            if (reply.changed) { // back on the mod's own grid: the kit steps in float
                const double step = it.step > 0 ? it.step : 1;
                const double snapped = std::clamp(it.lo + std::round((static_cast<double>(v) - it.lo) / step) * step, std::min(it.lo, it.hi), std::max(it.lo, it.hi));
                Send(serial, it, UI_EV_VALUE, 0, snapped, nullptr);
            }
            y += reply.h;
            break;
        }
        case UI_ITEM_TEXT_FIELD: {
            kit::TextSpec field;
            field.id = id, field.label = it.label, field.placeholder = it.desc, field.enabled = enabled;
            // as many characters as the buffer has bytes for at most (registry.c cuts what does not fit), fewer by its rule
            field.max_length = std::clamp(it.hi > 0 ? static_cast<int>(it.hi) : it.ivalue, 1, UI_TEXT_MAX - 1);
            field.min_length = std::clamp(static_cast<int>(it.lo), 0, field.max_length);
            field.rule = it.fmt;
            if (it.style & MKW_INPUT_DIGITS) field.charset = kit::Charset::Digits;
            else if (it.style & MKW_INPUT_CODE) field.charset = kit::Charset::Code;
            else if (it.style & MKW_INPUT_NAME) field.charset = kit::Charset::Gamertag;
            std::string text = held ? held->text : it.value;
            if (!(it.style & MKW_INPUT_PASSWORD)) {
                const kit::Reply reply = ui.TextRow(field, &text, x0, y, x1);
                if (reply.changed) Send(serial, it, UI_EV_VALUE, 0, 0, text.c_str());
                y += reply.h;
                break;
            }
            // a password: dots in the row (the kit's text row would show it), the text itself only in the keyboard
            kit::RowSpec row;
            row.id = id, row.label = it.label, row.enabled = enabled, row.kind = kit::RowKind::Chevron;
            for (size_t k = 0; k < text.size(); ++k)
                if ((static_cast<unsigned char>(text[k]) & 0xC0) != 0x80) row.value += "\xE2\x80\xA2";
            const kit::Reply reply = ui.Row(row, x0, y, x1);
            if (reply.activated && enabled) {
                kit::KeyboardSpec k;
                k.owner = id, k.title = it.label, k.text = text, k.charset = field.charset, k.max_length = field.max_length;
                k.min_length = field.min_length, k.rule = field.rule;
                ui.OpenKeyboard(k);
            }
            const kit::KeyboardResult res = ui.PollKeyboard(id);
            if (res.state == kit::KeyboardResult::Accepted && res.text != text) Send(serial, it, UI_EV_VALUE, 0, 0, res.text.c_str());
            y += reply.h;
            break;
        }
        case UI_ITEM_ACTION: {
            kit::RowSpec row;
            row.id = id, row.label = it.label, row.value = it.value, row.enabled = enabled, row.captions = Captions(it.desc);
            row.kind = kit::RowKind::Chevron;
            const kit::Reply reply = ui.ActionRow(row, x0, y, x1);
            if (reply.activated && enabled) Send(serial, it, UI_EV_ACTIVATE, 0, 0, nullptr);
            y += reply.h;
            break;
        }
        case UI_ITEM_BUTTON: {
            kit::ButtonSpec b;
            b.id = id, b.label = it.label, b.enabled = enabled;
            b.kind = it.style == MKW_UI_BUTTON_PRIMARY ? kit::ButtonKind::Primary : it.style == MKW_UI_BUTTON_DANGER ? kit::ButtonKind::Danger : kit::ButtonKind::Outline;
            const kit::Reply reply = ui.Button(b, x0 + ui.theme.m.row_pad, y + 14);
            if (reply.activated && enabled) Send(serial, it, UI_EV_ACTIVATE, 0, 0, nullptr);
            y += 14 + ui.theme.m.button_height + 14;
            break;
        }
        case UI_ITEM_CARD: {
            // a card: the icon, the title, the text under it, the whole a stop
            const std::string icon = NamedIcon(it.icon_kind, it.icon);
            const kit::Art art = IconArt(it.icon_kind, it.icon, it.texture, texture);
            const float pad = 32, ix = x0 + pad, tx = icon.empty() && !art.Set() ? ix : ix + 56 + 24, tw = x1 - pad - tx;
            const auto lines = ui.Lines(kit::Weight::Regular, type.caption, it.value, tw);
            const float text_h = *it.value ? static_cast<float>(lines.size()) * type.caption_line : 0;
            const float h = 26 + type.body_line + text_h + 26, top = y + 10;
            ui.RectFill(x0, top, x1, top + h, p.surface, ui.theme.m.radius_card);
            if (enabled && ui.Focused(id)) ui.FocusRing(x0 - 4, top - 4, x1 + 4, top + h + 4, ui.theme.m.radius_card + 4, p.focus_fill, ui.theme.m.ring);
            const float keep = ui.SetAlpha(ui.Alpha() * (enabled ? 1.0f : 0.45f));
            const uint32_t tone = it.style == MKW_UI_TONE_NORMAL ? p.accent : ToneColour(p, it.style);
            if (art.Set()) ui.DrawArt(art, ix, top + (h - 56) / 2, 56);
            else if (!icon.empty()) ui.Icon(icon, ix, top + (h - 56) / 2, 56, tone, 1.8f);
            ui.TextFit(kit::Weight::SemiBold, type.body, tx, top + 26 + (type.body_line - type.body * kit::kLine) / 2, p.text, it.label, tw);
            if (text_h > 0) ui.TextWrap(kit::Weight::Regular, type.caption, tx, top + 26 + type.body_line, p.text_muted, it.value, tw, type.caption_line);
            ui.SetAlpha(keep);
            const kit::Reply reply = ui.Stop(id, kit::Rect{x0, top, x1, top + h}, enabled ? 0u : kit::kStopInert);
            if (reply.activated && enabled) Send(serial, it, UI_EV_ACTIVATE, 0, 0, nullptr);
            y = top + h + 10;
            break;
        }
        case UI_ITEM_LIST_BEGIN:
            if (it.ivalue <= 0 && *it.value) y += 24 + ui.Note(it.value, x0, y + 24, x1) + 24;
            break;
        case UI_ITEM_LIST_ITEM: {
            kit::RowSpec row;
            row.id = id, row.label = it.label, row.enabled = enabled;
            row.icon = NamedIcon(it.icon_kind, it.icon);
            row.art = IconArt(it.icon_kind, it.icon, it.texture, texture);
            row.busy = (it.flags & UI_ITEMF_BUSY) != 0;
            row.subtitle = it.desc;
            if (it.style == MKW_UI_TONE_DIM) row.value_colour = p.text_muted;
            else if (it.style != MKW_UI_TONE_NORMAL) row.state = row.value_colour = ToneColour(p, it.style);
            row.value = it.value;
            if (it.ivalue > 0) row.value += (row.value.empty() ? "" : "  \xC2\xB7  ") + std::to_string(it.ivalue);
            row.kind = it.n_names > 0 ? kit::RowKind::Chevron : row.value.empty() ? kit::RowKind::Plain : kit::RowKind::Value;
            row.dot = it.ivalue == MKW_UI_BADGE_DOT;
            const kit::Reply reply = ui.Row(row, x0, y, x1);
            if (reply.activated && enabled) {
                if (it.n_names <= 0) {
                    Send(serial, it, UI_EV_ACTIVATE, 0, 0, nullptr);
                } else { // its actions in a list: one press each with a controller, as a row of buttons is not
                    kit::ModalSpec modal;
                    modal.id = kActions;
                    modal.title = it.label;
                    modal.body = it.value;
                    for (int k = 0; k < it.n_names; ++k) modal.choices.push_back({it.names[k], "", false});
                    modal.bottom = ui.strings.cancel;
                    ui.OpenModal(modal);
                    action_serial_ = serial;
                    action_item_ = it.id;
                }
            }
            y += reply.h;
            break;
        }
        case UI_ITEM_LIST_END: y += 8; break;
        case UI_ITEM_PROGRESS: {
            // a bar: the label, the track (420, as a range's) filled to its fraction, the text at the right
            const kit::Metrics &m = ui.theme.m;
            const float h = 84, cy = y + h / 2, body = type.body;
            const float tw = std::min(300.0f, ui.TextWidth(kit::Weight::Regular, body, it.value));
            const float vx1 = x1 - m.row_pad, bx1 = vx1 - (tw > 0 ? tw + 24 : 0), bx0 = bx1 - 420;
            const uint32_t colour = it.style == MKW_UI_TONE_NORMAL ? p.accent : ToneColour(p, it.style);
            if (it.num < 0) {
                ui.Spinner(bx1 - 22, cy, 44);
            } else {
                const float fill = (bx1 - bx0) * static_cast<float>(std::clamp(it.num, 0.0, 1.0));
                ui.RectFill(bx0, cy - 6, bx1, cy + 6, p.track, 6);
                if (fill >= 12) ui.RectFill(bx0, cy - 6, bx0 + fill, cy + 6, colour, 6);
            }
            if (tw > 0) ui.TextFit(kit::Weight::Regular, body, vx1 - tw, cy - body * kit::kLine / 2, p.text_muted, it.value, tw);
            ui.TextFit(kit::Weight::Regular, type.row, x0 + m.row_pad, cy - type.row * kit::kLine / 2, p.text, it.label,
                       std::max(10.0f, (it.num < 0 ? bx1 - 44 : bx0) - 32 - x0 - m.row_pad));
            ui.RectFill(x0, y + h - m.rule, x1, y + h, p.rule);
            y += h;
            break;
        }
        case UI_ITEM_ASK:
            if (!ask_item_) ask_item_ = &it, ask_item_serial_ = serial; // asked once the page is drawn (Ask)
            break;
        case UI_ITEM_DOCUMENT: Document(ui, ui_pass_owner(pass), it, x0, x1, &y); break;
        case UI_ITEM_CANVAS:
            if (!Canvas(ui, pass, i, it, x0, x1, &y, texture)) {
                *py = y;
                return false; // its draw faulted: the pass is empty now, `items` with it
            }
            break;
        default: break;
        }
    }
    *py = y;
    return true;
}

// A build's question (MkwUiBuilder.ask) as the kit's modal: opened when a build first lists it, closed when a build
// no longer does, and its answer sent back as the item's event, which the next build reports and then leaves the
// question out.
void ModPage::Ask(kit::Ui &ui) {
    const std::string key = ask_item_ && asking_ ? std::to_string(ask_item_serial_) + "/" + ask_item_->id : std::string();
    const kit::ModalResult res = ui.PollModal(kAsk);
    if (ask_key_.empty()) {
        if (res.state == kit::ModalResult::Open) ui.CloseModal(kAsk); // another page's, left open when that page went
    } else if (res.state == kit::ModalResult::Action || res.state == kit::ModalResult::Dismissed) {
        ui_reg_event(ask_serial_, ask_id_.c_str(), UI_EV_ACTIVATE, res.state == kit::ModalResult::Action ? res.index : -1, 0, nullptr);
        ask_done_ = ask_key_;
        ask_key_.clear();
    } else if (res.state == kit::ModalResult::None) { // closed by its host (the overlay went): asked again when shown
        ask_key_.clear();
    } else if (key != ask_key_) { // the build dropped it, or asks another
        ui.CloseModal(kAsk);
        ask_key_.clear();
    }
    if (key.empty()) {
        ask_done_.clear();
        return;
    }
    if (key == ask_key_ || key == ask_done_) return;
    kit::ModalSpec modal;
    modal.id = kAsk;
    modal.title = ask_item_->label;
    modal.body = ask_item_->value;
    for (int k = 0; k < ask_item_->n_names; ++k) {
        const kit::ButtonKind kind = k > 0 || ask_item_->style == MKW_UI_BUTTON_NORMAL ? kit::ButtonKind::Outline
                                     : ask_item_->style == MKW_UI_BUTTON_DANGER ? kit::ButtonKind::Danger : kit::ButtonKind::Primary;
        modal.actions.push_back({ask_item_->names[k], kind, true, ""});
    }
    modal.bottom = ui.strings.cancel;
    ui.OpenModal(modal);
    ask_key_ = key, ask_serial_ = ask_item_serial_, ask_id_ = ask_item_->id;
}

// A document (MkwUiApi.document_set) in the page's column: headings, paragraphs and list items one under another
// (kit_doc.h), wrapped once for the column's width. Each block is a stop that does nothing, so a controller's
// directions move down the text and the page scrolls with them; the block with the focus has the accent's bar at its
// left.
void ModPage::Document(kit::Ui &ui, uint32_t owner, const UiItem &it, float x0, float x1, float *py) {
    const kit::Palette &p = ui.theme.pal;
    const uint32_t rev = ui_reg_doc_rev(owner, it.id);
    const std::string key = std::to_string(owner) + ":" + it.id;
    if (!rev) {
        docs_.erase(key);
        return;
    }
    Doc &doc = docs_[key];
    const float pad = ui.theme.m.row_pad, width = x1 - x0 - 2 * pad;
    if (doc.rev != rev) { // its text changed: the blocks again
        char *text = ui_reg_doc_copy(owner, it.id, &doc.rev);
        doc.doc.Set(text ? text : "");
        free(text);
    }
    const float y = *py + 8, h = doc.doc.Layout(ui, width);
    const std::vector<kit::DocBlock> &blocks = doc.doc.Blocks();
    for (size_t i = 0; i < blocks.size(); ++i) {
        const kit::DocBlock &b = blocks[i];
        const float top = y + b.top;
        const std::string stop = std::string(kStop) + "doc:" + it.id + ":" + std::to_string(i);
        if (top + b.h >= view_y0_ - 60 && top <= view_y1_ + 60) { // what is on screen, or about to be
            doc.doc.DrawBlock(ui, i, x0 + pad, y, p.text, p.text_muted);
            if (ui.Focused(stop)) ui.RectFill(x0, top + 4, x0 + 5, top + b.h - 4, p.accent, 2.5f);
        }
        ui.Stop(stop, kit::Rect{x0, top, x1, top + b.h}, kit::kStopInert);
    }
    *py = y + h + 8;
}

// A canvas: the mod's triangles into the page's draw list at the box's place, cut to the box (the registry checked
// every index and command and cut each clip to the box already; here the box is cut to what the scroll viewer shows).
bool ModPage::Canvas(kit::Ui &ui, UiPass *pass, int index, const UiItem &it, float x0, float x1, float *py, TextureFn texture) {
    const float s = ui.Scale();
    const float w = it.w > 0 ? std::min(it.w, x1 - x0) : x1 - x0, h = std::clamp(it.h, 0.0f, 4000.0f);
    const float y = *py;
    *py = y + h;
    if (w <= 0 || h <= 0) return true;
    UiCanvasDraw out;
    const int drawn = ui_reg_canvas(pass, index, w * s, h * s, s, ui.Dt(), &out);
    if (drawn < 0) return false;
    if (drawn == 0 || !out.n_cmd) return true;
    ImDrawList *dl = ui.DrawList();
    const ImVec2 at = ui.P(x0, y);
    const float alpha = ui.Alpha();
    for (uint32_t c = 0; c < out.n_cmd; ++c) {
        const MkwDrawCmd &cmd = out.cmd[c];
        const ImTextureID tex = texture ? texture(cmd.texture) : 0;
        if (!tex || !cmd.idx_count) continue;
        // the vertices this command reaches, to copy only those
        uint32_t lo = UINT32_MAX, hi = 0;
        for (uint32_t k = 0; k < cmd.idx_count; ++k) {
            const uint32_t v = out.idx[cmd.idx_offset + k];
            lo = std::min(lo, v), hi = std::max(hi, v);
        }
        const uint32_t n_vtx = hi - lo + 1;
        if (n_vtx > 65535) continue; // more than one draw list command can index
        dl->PushClipRect(ImVec2(at.x + cmd.clip[0], at.y + cmd.clip[1]), ImVec2(at.x + cmd.clip[2], at.y + cmd.clip[3]), true);
        dl->PushTextureID(tex);
        dl->PrimReserve(static_cast<int>(cmd.idx_count), static_cast<int>(n_vtx));
        const unsigned base = dl->_VtxCurrentIdx;
        for (uint32_t k = 0; k < n_vtx; ++k) {
            const MkwDrawVert &v = out.vtx[cmd.vtx_offset + lo + k];
            ImU32 col = v.col;
            if (alpha < 1) {
                const ImU32 a = static_cast<ImU32>(static_cast<float>(col >> IM_COL32_A_SHIFT) * alpha + 0.5f);
                col = (col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
            }
            dl->PrimWriteVtx(ImVec2(at.x + v.x, at.y + v.y), ImVec2(v.u, v.v), col);
        }
        for (uint32_t k = 0; k < cmd.idx_count; ++k) dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + (out.idx[cmd.idx_offset + k] - lo)));
        dl->PopTextureID();
        dl->PopClipRect();
    }
    return true;
}

} // namespace shell
