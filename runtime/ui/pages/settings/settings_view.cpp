// The Settings page's drawing (settings_view.h): the launcher's Settings frame, [sidebar | rows]. The sidebar lists the
// source's tabs (moving the focus onto one shows it, LB / RB step through them); the pane draws the shown tab's rows
// with the kit's row widgets: a group heading, a paragraph, a toggle, a choice (A: the list in a modal), a range, an
// action, a value that is only shown, a binding's three cells. A row says what it is for while it has the focus, shows
// the dot of a value that is not the default, and is greyed with its reason when it is locked.
//
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/page.cpp DrawSettings and
// launcher/src/Mkwmp.App/Views/Settings/SettingsPage.xaml, commit 77bbef6), released under MIT in this repo by its
// author. Changed here: the rows come from a source instead of the plugin API, the kit's widgets answer instead of
// callbacks, and the tabs are the launcher's category list instead of the overlay's.
#include "settings_view.h"

#include <algorithm>
#include <set>

using namespace kit;

namespace pages {
namespace {

const char *const kSide = "settings.side";
const char *const kPane = "settings.pane";
const char *const kResetModal = "settings.reset";
constexpr float kIndent = 44, kBindCell = 230, kBindGap = 14;

// Under a row: what it is for while it has the focus (the menu's right pane), its note (the accent, or the warning
// colour), why it is locked, "after restart" in the game for a setting read at start.
std::vector<Caption> Captions(Ui &ui, SettingsSource &src, const SettingsText &text, const SetRow &r, bool focused) {
    const Palette &p = ui.theme.pal;
    std::vector<Caption> out;
    if (focused && !r.desc.empty()) out.push_back({r.desc, 0});
    if (!r.note.empty()) out.push_back({r.note, r.Has(MKW_SETF_WARNING) || r.Off() ? p.warn : p.accent});
    else if (r.Has(MKW_SETF_RESTART) && src.InGame() && !r.Off() && !text.after_restart.empty()) out.push_back({text.after_restart, 0});
    return out;
}

// The binding rows' column titles, each centred over its column.
float BindHeader(Ui &ui, const SetRow &r, float y, float x1) {
    const float em = ui.theme.type.caption, x = x1 - ui.theme.m.row_pad - 3 * kBindCell - 2 * kBindGap;
    for (int i = 0; i < 3; ++i) {
        const float cx0 = x + static_cast<float>(i) * (kBindCell + kBindGap);
        const float tw = std::min(kBindCell, ui.TextWidth(Weight::SemiBold, em, r.cells[i]));
        ui.TextFit(Weight::SemiBold, em, cx0 + (kBindCell - tw) / 2, y + 20, ui.theme.pal.text_muted, r.cells[i], kBindCell);
    }
    return 20 + em * kLine + 6;
}

struct Pane {
    Ui &ui;
    SettingsSource &src;
    const SettingsText &text;
    SettingsState &st;
    const SettingsTab &tab;
    bool frozen; // a binding is being captured: the presses are the runtime's, not the rows'

    void Set(const SetRow &r, const std::string &value) {
        if (!frozen) src.Set(tab, r.id, value);
    }

    // One row at y from x0 to x1; its height.
    float Row(const SetRow &r, const std::string &sid, float x0, float y, float x1) {
        const Palette &p = ui.theme.pal;
        const bool off = r.Off();
        switch (r.kind) {
        case MKW_SET_GROUP: {
            const float em = ui.theme.type.caption;
            ui.TextFit(Weight::SemiBold, em, x0 + ui.theme.m.row_pad, y + 34, p.text_muted, r.label, x1 - x0 - 2 * ui.theme.m.row_pad);
            return 34 + em * kLine + 6;
        }
        case MKW_SET_TEXT: {
            float h = 16 + ui.Note(r.label, x0, y + 16, x1, r.Has(MKW_SETF_WARNING) ? p.warn : 0);
            if (!r.note.empty()) h += ui.Note(r.note, x0, y + h, x1, p.accent);
            return h + 8;
        }
        case MKW_SET_TOGGLE: {
            RowSpec spec;
            spec.id = sid, spec.label = r.label, spec.kind = RowKind::Toggle, spec.on = r.value == "1";
            spec.enabled = !off, spec.dot = SetRowChanged(r);
            spec.captions = Captions(ui, src, text, r, ui.Focused(sid));
            const Reply reply = ui.Row(spec, x0, y, x1);
            if (reply.activated && !off) Set(r, ToggleFlip(r));
            return reply.h;
        }
        case MKW_SET_CHOICE: {
            RowSpec spec;
            spec.id = sid, spec.label = r.label;
            spec.value = !r.value_text.empty() ? r.value_text : r.value; // a value that is not in the list, as it is
            spec.enabled = !off, spec.dot = SetRowChanged(r);
            spec.captions = Captions(ui, src, text, r, ui.Focused(sid));
            int index = r.current;
            const Reply reply = ui.ChoiceRow(spec, r.names, &index, x0, y, x1);
            if (reply.changed && !off && index >= 0 && index < static_cast<int>(r.values.size())) Set(r, r.values[static_cast<size_t>(index)]);
            return reply.h;
        }
        case MKW_SET_SLIDER: {
            const bool has_auto = r.Has(MKW_SETF_AUTO);
            RangeSpec spec;
            spec.id = sid, spec.label = r.label;
            spec.min = static_cast<float>(has_auto ? r.lo - r.step : r.lo), spec.max = static_cast<float>(r.hi), spec.step = static_cast<float>(r.step);
            spec.value_text = r.value_text.empty() ? SetNumber(r.num, r.step) : r.value_text;
            spec.enabled = !off, spec.dot = SetRowChanged(r);
            spec.captions = Captions(ui, src, text, r, ui.Focused(sid));
            float v = static_cast<float>(SliderAuto(r) ? r.lo - r.step : r.num);
            const Reply reply = ui.RangeRow(spec, &v, x0, y, x1);
            std::string out;
            if (off) return reply.h;
            if (reply.step ? SliderStep(r, reply.step, reply.held, out) : reply.changed && SliderAt(r, v, out)) Set(r, out);
            return reply.h;
        }
        case MKW_SET_BUTTON: {
            const bool reset = r.id == kSetResetId;
            RowSpec spec;
            spec.id = sid, spec.label = r.label, spec.value = r.value_text, spec.enabled = !off;
            spec.kind = r.value_text.empty() ? RowKind::Plain : RowKind::Value;
            if (reset) spec.icon = "refresh";
            spec.captions = Captions(ui, src, text, r, ui.Focused(sid));
            const Reply reply = ui.ActionRow(spec, x0, y, x1);
            if (!reply.activated || off || frozen) return reply.h;
            if (!reset) {
                Set(r, "press");
                return reply.h;
            }
            // the recorder refuses the reset's press: asked here, then the source resets
            ModalSpec m;
            m.id = kResetModal;
            m.title = r.label;
            m.body = text.reset_ask.empty() ? r.desc : text.reset_ask;
            m.actions.push_back({text.reset, ButtonKind::Danger, true, ""});
            m.bottom = text.cancel;
            ui.OpenModal(m);
            st.reset_tab = tab.key;
            return reply.h;
        }
        case MKW_SET_INFO: {
            if (r.id == kSetBindHeaderId) return BindHeader(ui, r, y, x1);
            RowSpec spec;
            spec.id = sid, spec.label = r.label, spec.value = r.value_text, spec.kind = RowKind::Value, spec.stop = false;
            spec.enabled = !off;
            spec.captions = Captions(ui, src, text, r, false);
            return ui.Row(spec, x0, y, x1).h;
        }
        case MKW_SET_BIND: {
            BindSpec spec;
            spec.id = sid, spec.label = r.label, spec.enabled = !off;
            bool focused = false;
            for (int i = 0; i < 3; ++i) {
                spec.cells[i] = r.cells[i];
                spec.cell_enabled[i] = r.cell_enabled[i];
                focused = focused || ui.Focused(sid + "#" + std::to_string(i));
            }
            spec.capturing = r.Has(MKW_SETF_CAPTURE) ? r.capture_cell : -1;
            spec.captions = Captions(ui, src, text, r, focused);
            const Reply reply = ui.BindRow(spec, x0, y, x1);
            if (reply.cell >= 0 && !off) Set(r, reply.cleared ? BindClear(reply.cell) : BindCapture(reply.cell));
            return reply.h;
        }
        default: return 0; // a kind of a later recorder: not drawn
        }
    }
};

} // namespace

void settings_view(Ui &ui, const ShellCtx &ctx, PageRect r, SettingsSource &src, const SettingsText &text, SettingsState &st) {
    const Palette &p = ui.theme.pal;
    const Metrics &m = ui.theme.m;
    const std::vector<SettingsTab> tabs = src.Tabs();
    const float top = r.y, bottom = r.y + r.h;
    if (tabs.empty()) {
        if (!text.none.empty()) ui.Note(text.none, r.x + m.margin, top + 30, r.x + r.w - m.margin);
        return;
    }
    const int n = static_cast<int>(tabs.size());
    auto find = [&](const std::string &key) {
        for (int i = 0; i < n; ++i)
            if (tabs[static_cast<size_t>(i)].key == key) return i;
        return -1;
    };
    const bool frozen = src.Capturing();
    const std::string before = st.selected;
    bool jump = false; // the focus goes to the shown tab's entry
    if (ctx.entered && ctx.arg && *ctx.arg && find(ctx.arg) >= 0) st.selected = ctx.arg, jump = true;
    int at = std::max(0, find(st.selected));
    if (src.TabKeys() && !frozen && !ui.AnyModal() && !ui.KeyboardOpen()) { // LB / RB: the tab before, the tab after, around the ends
        const int step = (ui.Pressed(Pad::RB) ? 1 : 0) - (ui.Pressed(Pad::LB) ? 1 : 0);
        if (step) at = (at + step + n) % n, jump = true;
    }

    std::vector<SidebarItem> items;
    bool ruled = false;
    for (const SettingsTab &t : tabs) {
        SidebarItem item;
        item.key = t.key, item.title = t.title, item.icon = t.icon;
        if (t.quiet && !ruled && !items.empty()) item.separator = ruled = true;
        items.push_back(std::move(item));
    }
    // Back from a row goes to the list of tabs first (from there it is the shell's: the page before); while a binding
    // is captured the press was the runtime's (Esc cancels the capture)
    if (ui.Pressed(Pad::Back)) {
        if (frozen) src.BackUsed();
        else if (ui.Focus().rfind("set:", 0) == 0) jump = true, src.BackUsed();
    }
    // before the list is drawn: the focus selects there, and it is still on the entry of the tab before
    if (jump) ui.SetFocus(std::string(kSide) + ":" + tabs[static_cast<size_t>(at)].key);
    const Rect side{r.x + m.margin, top, r.x + m.margin + m.sidebar, bottom};
    const int picked = ui.Sidebar(kSide, items, at, side);
    if (picked >= 0 && !frozen && !jump) at = picked;
    const SettingsTab &tab = tabs[static_cast<size_t>(at)];
    st.selected = tab.key;

    // the reset's answer (asked by the row below, in a frame before)
    const ModalResult asked = ui.PollModal(kResetModal);
    if (asked.state == ModalResult::Action && asked.index == 0 && !st.reset_tab.empty()) src.ResetAll();
    if (asked.state != ModalResult::Open && asked.state != ModalResult::None) st.reset_tab.clear();

    const float x0 = side.x1 + m.rule + 62, x1 = r.x + r.w - m.margin - 60;
    if (tab.kind == SettingsTab::Embedded) {
        src.Embedded(tab, ui, Rect{x0, top + 14, x1, bottom}, ctx.entered || before != tab.key);
        return;
    }
    const std::vector<SetRow> rows = src.Rows(tab);
    const std::vector<int> order = SetLayout(rows);
    ui.BeginGroup(kPane);
    const float off = ui.BeginScroll(std::string(kPane) + ":" + tab.key, Rect{x0 - 40, top, x1 + 40, bottom});
    float y = top + 14 - off;
    const std::string status = src.Status();
    if (!status.empty()) y += 16 + ui.Note(status, x0, y + 16, x1, p.warn) + 8;
    if (!src.InGame() && !text.start_note.empty()) y += 16 + ui.Note(text.start_note, x0, y + 16, x1) + 8;
    if (order.empty() && !text.none.empty()) y += 16 + ui.Note(text.none, x0, y + 16, x1);
    Pane pane{ui, src, text, st, tab, frozen};
    std::set<std::string> seen;
    std::string first; // the first row that takes the focus
    for (const int i : order) {
        const SetRow &row = rows[static_cast<size_t>(i)];
        std::string sid = "set:" + tab.key + ":" + row.id;
        for (int k = 2; !row.id.empty() && seen.count(sid); ++k) sid = "set:" + tab.key + ":" + row.id + "~" + std::to_string(k);
        seen.insert(sid);
        const bool stop = row.kind == MKW_SET_TOGGLE || row.kind == MKW_SET_CHOICE || row.kind == MKW_SET_SLIDER || row.kind == MKW_SET_BUTTON;
        if (first.empty() && (stop || row.kind == MKW_SET_BIND)) first = stop ? sid : sid + "#0";
        y += pane.Row(row, sid, x0 + (row.Has(MKW_SETF_INDENT) ? kIndent : 0.0f), y, x1);
    }
    // Into the rows of a tab that was not visited yet: its first row, not the one beside the tab's entry.
    if (!first.empty()) {
        FocusMemo memo = ui.Remember();
        if (before != tab.key || !memo.groups.count(kPane)) {
            memo.groups[kPane] = first;
            memo.scroll.clear(); // the scroll viewers stay where they are
            ui.Restore(memo);
        }
    }
    ui.EndScroll(y + off - top + 60);
    ui.EndGroup();
}

} // namespace pages
