// The Mods page's drawing (mods_view.h): the launcher's Mods page. A line of ways to get a mod (import a zip or a
// folder; the import's steps take the line's place while one runs), "Installed" with its filter chips (All, On, Off,
// Updates), then one line a mod: A opens its details in a drawer at the right, its Update and Options buttons and its
// switch are stops of their own, X turns the focused mod on or off and Y all of them off and back on. The drawer has
// the mod's switch, what to know about it, Options, Contents (its files in the file explorer, explorer.h) and Delete;
// a mod installed from GameBanana also its picture, author, version and category, the file installed and when, its
// counts there, a link to its page and its description (mods_meta.h). The import's zip or folder is picked in the
// same file explorer.
//
// After MKWMP's launcher (github.com/anarqz/mkwmp, launcher/src/Mkwmp.App/Views/Mods/ModsPage.xaml and
// ModDetailPage.xaml, ViewModels/ModsViewModel.cs, commit 77bbef6), released under MIT in this repo by its author.
#include "mods_view.h"

#include <algorithm>

using namespace kit;

namespace pages {
namespace {

const char *const kDrawer = "mods.drawer";
const char *const kRemoveModal = "mods.remove";
const char *const kConflictModal = "mods.conflict";
constexpr float kPageWidth = 1300, kDrawerWidth = 1020;

// fmt with its first "%s" replaced by arg (a translation without one keeps its text and gets ": arg").
std::string Format(const std::string &fmt, const std::string &arg, const char *token = "%s") {
    const size_t at = fmt.find(token);
    if (at == std::string::npos) return fmt.empty() ? arg : fmt + ": " + arg;
    return fmt.substr(0, at) + arg + fmt.substr(at + 2);
}

const ModItem *Find(const std::vector<ModItem> &mods, const std::string &name) {
    for (const ModItem &m : mods)
        if (m.name == name) return &m;
    return nullptr;
}

ButtonSpec SmallButton(const std::string &id, const std::string &label, ButtonKind kind, float height, float pad, float em) {
    ButtonSpec b;
    b.id = id, b.label = label, b.kind = kind;
    b.height = height, b.pad = pad, b.em = em, b.min_width = 0;
    return b;
}

// A quiet pill on a mod's line ("Code"); its width.
float Chip(Ui &ui, const std::string &label, float x1, float cy, bool draw) {
    const float em = 20, w = ui.TextWidth(Weight::SemiBold, em, label) + 28;
    if (draw) {
        ui.RectLine(x1 - w, cy - 17, x1, cy + 17, ui.theme.pal.outline, 17, 1.5f);
        ui.Text(Weight::SemiBold, em, x1 - w + 14, cy - em * kLine / 2, ui.theme.pal.text_muted, label);
    }
    return w;
}

// A button's label as a title: without its "..." ("Import zip..." -> "Import zip").
std::string NoDots(std::string s) {
    while (!s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
    if (s.size() >= 3 && s.compare(s.size() - 3, 3, "\xE2\x80\xA6") == 0) s.resize(s.size() - 3);
    return s;
}

std::string Title(const ModItem &m) {
    if (m.gb.present && !m.gb.name.empty()) return m.gb.name;
    return m.title.empty() ? m.name : m.title;
}

// A picture cropped to fill a box, or a plain card with the mod's icon until it is on the screen's side.
void Picture(Ui &ui, const Rect &box, ImTextureID tex, float pw, float ph, float radius) {
    const Palette &p = ui.theme.pal;
    if (!tex || pw <= 0 || ph <= 0) {
        ui.RectFill(box.x0, box.y0, box.x1, box.y1, p.track, radius);
        ui.Icon("package", (box.x0 + box.x1) / 2 - 32, (box.y0 + box.y1) / 2 - 32, 64, p.text_muted, 1.8f);
        return;
    }
    const float want = box.W() / box.H(), have = pw / ph;
    ImVec2 uv0(0, 0), uv1(1, 1);
    if (have > want) uv0.x = (1 - want / have) / 2, uv1.x = 1 - uv0.x;
    else if (have < want) uv0.y = (1 - have / want) / 2, uv1.y = 1 - uv0.y;
    ui.DrawList()->AddImageRounded(tex, ui.P(box.x0, box.y0), ui.P(box.x1, box.y1), uv0, uv1, ui.C(0xFFFFFFFF), radius * ui.Scale());
}

// A description in a card, as paragraphs: a line is a paragraph, a "• " line an item of a list (its lines under its
// text, not under the dot). Its height; drawn only with draw.
float Description(Ui &ui, const std::string &text, float x0, float y, float x1, bool draw) {
    const Palette &p = ui.theme.pal;
    const float em = ui.theme.type.caption, line = ui.theme.type.caption_line, pad = 26, gap = 12;
    const std::string dot = "\xE2\x80\xA2 ";
    float h = pad;
    size_t at = 0;
    bool first = true;
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string para = text.substr(at, end - at);
        at = end + 1;
        while (!para.empty() && para.back() == ' ') para.pop_back();
        if (para.empty()) continue;
        const bool item = para.compare(0, dot.size(), dot) == 0;
        if (!first) h += item ? 4 : gap;
        first = false;
        const float tx = x0 + pad + (item ? 30 : 0), tw = x1 - pad - tx;
        const std::string body = item ? para.substr(dot.size()) : para;
        if (draw) {
            if (item) ui.Disc(x0 + pad + 9, y + h + line / 2, 4.5f, p.text_muted);
            ui.TextWrap(Weight::Regular, em, tx, y + h, p.text, body, tw, line);
        }
        h += static_cast<float>(ui.Lines(Weight::Regular, em, body, tw).size()) * line;
    }
    return h + pad;
}

// A card with an icon and a paragraph (what to know about a mod); its height.
float Card(Ui &ui, const std::string &icon, uint32_t tint, const std::string &body, float x0, float y, float x1) {
    const Palette &p = ui.theme.pal;
    const float em = ui.theme.type.caption, line = ui.theme.type.caption_line, pad = 26, tx = x0 + pad + 40 + 20;
    const float h = std::max(40.0f, static_cast<float>(ui.Lines(Weight::Regular, em, body, x1 - pad - tx).size()) * line) + 2 * pad;
    ui.RectFill(x0, y, x1, y + h, p.surface, ui.theme.m.radius_card);
    ui.Icon(icon, x0 + pad, y + pad + 2, 40, tint, 2.2f);
    ui.TextWrap(Weight::Regular, em, tx, y + pad, p.text, body, x1 - pad - tx, line);
    return h;
}

struct View {
    Ui &ui;
    const ShellCtx &ctx;
    PageRect r;
    ModsSource &src;
    const ModsText &text;
    ModsPageState &st;
    std::vector<ModItem> mods;

    void Toggle(const ModItem &m) {
        if (m.can_toggle) src.Toggle(m.name, !m.enabled);
    }

    void Options(const ModItem &m) {
        if (!m.options_page.empty()) {
            if (ctx.open) ctx.open(ctx.self, m.options_page.c_str());
        } else {
            st.legacy = m.name;
            st.legacy_opened = true;
        }
    }

    // ---- the file explorer: a zip or a folder to import, a mod's own files
    void PickImport(bool zip) {
        if (!src.Files()) return src.Pick(zip); // no explorer here: the system's dialog
        ExplorerRequest q;
        q.mode = zip ? ExplorerMode::PickFile : ExplorerMode::PickFolder;
        q.purpose = zip ? "mod_zip" : "mod_folder";
        q.title = NoDots(zip ? text.import_zip : text.import_folder);
        q.icon = zip ? "package" : "folder";
        q.caption = zip ? text.note_zip : text.note_folder;
        if (zip) q.exts = {"zip", "rar", "7z"};
        ExplorerOpen(st.explorer, q);
        st.explorer_for = zip ? 1 : 2;
    }

    void ShowFiles(const ModItem &m) {
        if (!src.Files() || m.folder.empty()) return;
        ExplorerRequest q;
        q.mode = ExplorerMode::Browse;
        q.title = Title(m);
        q.icon = m.code ? "program" : "package";
        q.caption = text.note_content;
        q.root = m.folder;
        ExplorerOpen(st.explorer, q);
        st.explorer_for = 3;
    }

    void Explorer() {
        FileSource *files = src.Files();
        if (!files) {
            st.explorer.open = false;
            return;
        }
        const ExplorerOut out = explorer_view(ui, st.explorer, *files, text.explorer, r.y + r.h);
        if (out.back_used) src.BackUsed();
        if (st.explorer.open) src.Hints(out.hints);
        if (out.picked && (st.explorer_for == 1 || st.explorer_for == 2)) src.Picked(out.path, st.explorer_for == 1);
    }

    void AskRemove(const ModItem &m) {
        ModalSpec q;
        q.id = kRemoveModal;
        q.title = Format(text.remove_ask, m.title);
        q.actions.push_back({text.remove, ButtonKind::Danger, true, ""});
        q.bottom = text.cancel;
        ui.OpenModal(q);
        st.removing = m.name;
    }

    // ---- the line of ways to get a mod, or the import's step; its height
    float ImportBlock(float x0, float y, float x1) {
        const Palette &p = ui.theme.pal;
        const ModsImport imp = src.Import();
        const float y0 = y;
        if (!imp.blocked.empty()) return ui.Note(imp.blocked, x0, y, x1, p.warn) + 10;
        ui.BeginGroup("mods.get");
        auto button = [&](const char *id, const std::string &label, ButtonKind kind, const char *icon, float x, bool enabled = true) {
            ButtonSpec b = SmallButton(id, label, kind, 76, 30, 26);
            b.icon = icon;
            b.enabled = enabled;
            const Reply reply = ui.Button(b, x, y);
            return std::make_pair(reply.activated && enabled, reply.w);
        };
        switch (imp.state) {
        case ModsImport::Idle: {
            const auto zip = button("mods.get.zip", text.import_zip, ButtonKind::Primary, "file", x0);
            if (zip.first) PickImport(true);
            if (button("mods.get.folder", text.import_folder, ButtonKind::Secondary, "folder", x0 + zip.second + 16).first) PickImport(false);
            ButtonSpec online = SmallButton("mods.get.online", text.get_mods, ButtonKind::Secondary, 76, 30, 26); // GameBanana's page
            online.icon = "globe";
            if (ui.Button(online, x1 - ui.ButtonWidth(online), y).activated && ctx.open) ctx.open(ctx.self, "get_mods");
            y += 76;
            break;
        }
        case ModsImport::Picked: {
            y += ui.Note(imp.path, x0, y, x1, p.text) + 6;
            TextSpec name;
            name.id = "mods.get.name", name.label = text.name, name.max_length = 63;
            if (ui.TextRow(name, &st.import_name, x0, y, x1).changed) src.SetImportName(st.import_name);
            y += ui.theme.m.row + 16;
            if (!text.risk.empty()) y += ui.Note(text.risk, x0, y, x1, p.warn) + 10;
            if (!imp.risk_acked) {
                RowSpec ack;
                ack.id = "mods.get.ack", ack.label = text.risk_ack;
                bool on = false;
                if (ui.ToggleRow(ack, &on, x0, y, x1).changed) src.AckRisk();
                y += ui.theme.m.row + 16;
            }
            const auto go = button("mods.get.go", text.import_go, ButtonKind::Primary, "download", x0, imp.risk_acked);
            if (go.first) src.StartImport();
            if (button("mods.get.back", text.back, ButtonKind::Secondary, "", x0 + go.second + 16).first) {
                st.import_name.clear();
                src.ClearImport();
            }
            y += 76;
            break;
        }
        case ModsImport::Running:
            ui.Spinner(x0 + 38, y + 38);
            if (button("mods.get.cancel", text.cancel, ButtonKind::Secondary, "", x0 + 92).first) src.CancelImport();
            y += 76;
            break;
        case ModsImport::Variants:
            y += ui.Note(text.variants, x0, y, x1, p.text) + 6;
            for (size_t i = 0; i < imp.variants.size(); ++i) {
                RowSpec v;
                v.id = "mods.get.variant:" + std::to_string(i), v.label = imp.variants[i], v.kind = RowKind::Chevron, v.icon = "package";
                const Reply reply = ui.ActionRow(v, x0, y, x1);
                if (reply.activated) src.ImportVariant(imp.variants[i]);
                y += reply.h;
            }
            y += 16;
            if (button("mods.get.back", text.back, ButtonKind::Secondary, "", x0).first) src.ClearImport();
            y += 76;
            break;
        case ModsImport::Done:
        case ModsImport::Failed:
            y += ui.Note(imp.message, x0, y, x1, imp.state == ModsImport::Done ? p.good : p.bad) + 14;
            if (button("mods.get.back", imp.state == ModsImport::Done ? text.ok : text.back, ButtonKind::Secondary, "", x0).first) {
                st.import_name.clear();
                src.ClearImport();
            }
            y += 76;
            break;
        }
        ui.EndGroup();
        return y - y0;
    }

    // ---- "Installed" and its chips; its height
    float InstalledHeader(float x0, float y, float x1) {
        const float h = ui.Section(text.installed, x0, y, x1, 32);
        const std::vector<ModsFilter> filters = ModsFilters(mods, &st.filter);
        if (filters.empty()) return h;
        ui.BeginGroup("mods.filters");
        float x = x1;
        const float cy = y + h - ui.theme.m.rule - 8 - 54;
        for (size_t i = filters.size(); i-- > 0;) {
            const ModsFilter f = filters[i];
            const std::string &label = f == ModsFilter::All ? text.all : f == ModsFilter::On ? text.on : f == ModsFilter::Off ? text.off : text.updates;
            ButtonSpec b = SmallButton("mods.filter:" + std::to_string(static_cast<int>(f)), label, f == st.filter ? ButtonKind::Primary : ButtonKind::Secondary, 54, 24, 22);
            const float w = ui.ButtonWidth(b);
            x -= w;
            if (ui.Button(b, x, cy).activated) st.filter = f;
            x -= 10;
        }
        ui.EndGroup();
        return h;
    }

    // ---- a mod's line; its height
    float Line(const ModItem &m, float x0, float y, float x1) {
        const Palette &p = ui.theme.pal;
        const float h = ui.theme.m.row, cy = y + h / 2;
        const std::string line_id = "mods.line:" + m.name, sw_id = "mods.sw:" + m.name;
        // from the right: the switch, Options, Update
        const float sx = x1 - 14 - 76;
        float right = sx - 24;
        ButtonSpec opt = SmallButton("mods.opt:" + m.name, text.options, ButtonKind::Secondary, 56, 22, 22);
        ButtonSpec upd = SmallButton("mods.upd:" + m.name, text.update, ButtonKind::Outline, 56, 22, 22);
        upd.icon = "download";
        // a mod's Options only while it is on: an off mod is not loaded, and its page is not there to open
        const bool has_options = m.enabled && (!m.options_page.empty() || m.legacy_options);
        float opt_x = 0, upd_x = 0;
        if (has_options) opt_x = right - ui.ButtonWidth(opt), right = opt_x - 14;
        if (m.has_update) upd_x = right - ui.ButtonWidth(upd), right = upd_x - 14;

        RowSpec row;
        row.id = line_id, row.label = Title(m), row.icon = m.code ? "program" : "package";
        if (m.theme) std::copy(m.swatch, m.swatch + 3, row.swatch);
        const Reply line = ui.Row(row, x0, y, right);
        ui.RectFill(right, y + h - ui.theme.m.rule, x1, y + h, p.rule);
        if (line.activated) st.drawer = m.name;
        // after the name, while they fit: what it ships, small; then its marks
        const float em = ui.theme.type.row, label_x = x0 + ui.theme.m.row_pad + 44 + 24;
        float text_x1 = right - ui.theme.m.row_pad;
        if (m.code) text_x1 -= Chip(ui, text.code, text_x1, cy, true) + 14;
        if (m.theme) text_x1 -= Chip(ui, text.theme, text_x1, cy, true) + 14;
        const float detail_x = label_x + ui.TextWidth(Weight::Regular, em, row.label) + 22;
        if (!m.detail.empty() && text_x1 - detail_x > 120)
            ui.TextFit(Weight::Regular, ui.theme.type.small, detail_x, cy - ui.theme.type.small * kLine / 2 + 4, p.text_muted, m.detail, text_x1 - detail_x);

        if (m.has_update && ui.Button(upd, upd_x, cy - 28).activated) src.Update(m.name);
        if (has_options && ui.Button(opt, opt_x, cy - 28).activated) Options(m);
        const Rect box{sx - 12, cy - 33, sx + 76 + 12, cy + 33};
        if (ui.Focused(sw_id)) ui.FocusRing(box.x0, box.y0, box.x1, box.y1, 33, p.focus_fill, ui.theme.m.ring);
        ui.Switch(sw_id, sx, cy, m.enabled, m.can_toggle ? 1.0f : 0.4f);
        if (ui.Stop(sw_id, box, m.can_toggle ? 0u : kStopInert).activated) Toggle(m);
        return line.h;
    }

    // The mod the focus is on (its line, its buttons or its switch), or NULL.
    const ModItem *Focused() const {
        const std::string &f = ui.Focus();
        if (f.rfind("mods.", 0) != 0) return nullptr;
        const size_t colon = f.find(':');
        if (colon == std::string::npos) return nullptr;
        const std::string kind = f.substr(0, colon);
        if (kind != "mods.line" && kind != "mods.sw" && kind != "mods.opt" && kind != "mods.upd") return nullptr;
        return Find(mods, f.substr(colon + 1));
    }

    void AllOffOrBack() {
        std::vector<std::string> on;
        for (const ModItem &m : mods)
            if (m.enabled && m.can_toggle) on.push_back(m.name);
        if (!on.empty()) {
            for (const std::string &name : on) src.Toggle(name, false);
            st.turned_off = std::move(on);
            return;
        }
        for (const std::string &name : st.turned_off) { // in the order they had: it decides which mod wins a file
            const ModItem *m = Find(mods, name);
            if (m && m->can_toggle) src.Toggle(name, true);
        }
        st.turned_off.clear();
    }

    void List() {
        const Palette &p = ui.theme.pal;
        const float top = r.y, bottom = r.y + r.h;
        const float w = std::min(kPageWidth, r.w - 2 * ui.theme.m.margin);
        const float x0 = r.x + (r.w - w) / 2 + 16, x1 = r.x + (r.w + w) / 2 - 24;
        ScrollSpec scroll;
        scroll.edge = 110;
        const float off = ui.BeginScroll("mods.list", Rect{x0 - 40, top, x1 + 40, bottom}, scroll);
        float y = top + 30 - off;
        y += ImportBlock(x0, y, x1);
        y += InstalledHeader(x0, y, x1) + 8;
        ui.BeginGroup("mods.rows");
        const std::vector<int> shown = ModsFiltered(mods, st.filter);
        for (const int i : shown) y += Line(mods[static_cast<size_t>(i)], x0, y, x1);
        const std::vector<ModsConflict> conflicts = src.Conflicts();
        int open = 0;
        for (const ModsConflict &c : conflicts) open += c.resolved ? 0 : 1;
        if (open > 0) {
            RowSpec row;
            row.id = "mods.conflicts", row.label = text.resolve, row.icon = "warning", row.kind = RowKind::Chevron, row.value = std::to_string(open);
            const Reply reply = ui.ActionRow(row, x0, y, x1);
            if (reply.activated) AskConflict(conflicts);
            y += reply.h;
        }
        ui.EndGroup();
        if (mods.empty()) y += 18 + ui.Note(text.empty, x0, y + 18, x1);
        else if (shown.empty()) y += 24 + ui.Note(text.filter_none, x0, y + 24, x1);
        // what waits for the game: only a mod of the game's (a theme is in use at once)
        if (std::any_of(mods.begin(), mods.end(), [](const ModItem &m) { return !m.theme; }))
            y += 18 + ui.Note(text.restart, x0, y + 18, x1);
        if (src.Merging()) {
            ui.Spinner(x0 + ui.theme.m.row_pad + 16, y + 40, 32);
            ui.Text(Weight::Regular, ui.theme.type.caption, x0 + ui.theme.m.row_pad + 44, y + 40 - ui.theme.type.caption * kLine / 2, p.text_muted, text.merging);
            y += 64;
        }
        ui.EndScroll(y + off - top + 60);
        ConflictAnswer(conflicts);
    }

    // ---- the conflicts: one question a file, the first that still waits
    void AskConflict(const std::vector<ModsConflict> &conflicts) {
        for (const ModsConflict &c : conflicts) {
            if (c.resolved) continue;
            ModalSpec q;
            q.id = kConflictModal;
            q.title = c.inner;
            q.body = text.conflicts.empty() ? c.archive : text.conflicts + "\n" + c.archive;
            for (size_t i = 0; i < c.choices.size(); ++i) q.choices.push_back({c.choices[i], "", static_cast<int>(i) == c.winner});
            q.actions.push_back({text.ok, ButtonKind::Outline, true, ""}); // keeps what every file shows
            q.bottom = text.cancel;
            ui.OpenModal(q);
            st.conflict_archive = c.archive, st.conflict_inner = c.inner;
            return;
        }
    }

    void ConflictAnswer(const std::vector<ModsConflict> &conflicts) {
        const ModalResult res = ui.PollModal(kConflictModal);
        if (res.state == ModalResult::None || res.state == ModalResult::Open) return;
        if (res.state == ModalResult::Action) src.KeepWinners();
        if (res.state == ModalResult::Choice)
            for (const ModsConflict &c : conflicts)
                if (c.archive == st.conflict_archive && c.inner == st.conflict_inner && res.index >= 0 && res.index < static_cast<int>(c.choices.size()))
                    src.SetWinner(c, res.index);
        st.conflict_archive.clear(), st.conflict_inner.clear();
    }

    // ---- what GameBanana said of a mod installed from there: its picture, who made it, its version and category;
    // the hero's height
    float Hero(const ModItem &m, float x0, float y, float x1) {
        const Palette &p = ui.theme.pal;
        const float pw = 384, ph = 216;
        float tw = 0, th = 0;
        const ImTextureID tex = src.Picture(m, &tw, &th);
        Picture(ui, Rect{x0 + 10, y, x0 + 10 + pw, y + ph}, tex, tw, th, 14);
        const float tx = x0 + 10 + pw + 28, w = x1 - 10 - tx;
        float ty = y + 4;
        if (!m.gb.author.empty()) ty += ui.TextWrap(Weight::SemiBold, 30, tx, ty, p.text, Format(text.by, m.gb.author), w, 42) + 6;
        const float em = ui.theme.type.caption, line = ui.theme.type.caption_line;
        if (!m.gb.version.empty()) ty += ui.TextWrap(Weight::Regular, em, tx, ty, p.text_muted, text.version + ": " + m.gb.version, w, line);
        if (!m.gb.category.empty()) ty += ui.TextWrap(Weight::Regular, em, tx, ty, p.text_muted, text.category + ": " + m.gb.category, w, line);
        if (!m.gb.license.empty() && m.gb.license != "-") ty += ui.TextWrap(Weight::Regular, em, tx, ty, p.text_muted, Format(text.license, m.gb.license), w, line);
        return std::max(ph, ty - y);
    }

    // The rest of it under "About This Mod": the file installed and when, its counts on GameBanana, its page there,
    // its description. Its height.
    float About(const ModItem &m, float x0, float y, float x1) {
        const float y0 = y;
        y += ui.Section(text.about, x0, y, x1, 40) + 8;
        auto info = [&](const char *id, const std::string &label, const std::string &value) {
            if (value.empty()) return;
            RowSpec row;
            row.id = std::string("mods.d.") + id, row.label = label, row.value = value, row.kind = RowKind::Value, row.stop = false;
            row.value_colour = ui.theme.pal.text_muted;
            y += ui.Row(row, x0, y, x1).h;
        };
        const ModMeta &g = m.gb;
        info("file", text.installed_file, g.file_name + (g.file_size > 0 ? "  \xC2\xB7  " + FsSizeText(g.file_size) : ""));
        info("date", text.installed_on, FsDateText(g.installed));
        info("likes", text.likes, g.likes >= 0 ? std::to_string(g.likes) : "");
        info("downloads", text.downloads, g.downloads >= 0 ? std::to_string(g.downloads) : "");
        info("views", text.views, g.views >= 0 ? std::to_string(g.views) : "");
        if (!g.url.empty()) {
            RowSpec open;
            open.id = "mods.d.page", open.label = text.open_page, open.icon = "globe", open.kind = RowKind::Chevron;
            const Reply reply = ui.ActionRow(open, x0, y, x1);
            if (reply.activated) src.OpenUrl(g.url);
            y += reply.h;
        }
        if (!g.text.empty()) {
            y += ui.Section(text.description, x0, y, x1, 40) + 16;
            const float h = Description(ui, g.text, x0, y, x1, false);
            ui.RectFill(x0, y, x1, y + h, ui.theme.pal.surface, ui.theme.m.radius_card);
            Description(ui, g.text, x0, y, x1, true);
            y += h + 24;
        }
        return y - y0;
    }

    // ---- the drawer: one mod's details over the list
    void Drawer(const ModItem &m) {
        const Palette &p = ui.theme.pal;
        const float bottom = r.y + r.h, header = ui.theme.m.header;
        DrawerSpec spec;
        spec.id = kDrawer, spec.icon = m.theme ? (m.theme_dark ? "moon" : "sun") : m.code ? "program" : "package";
        spec.title = Title(m);
        spec.width = kDrawerWidth, spec.bottom = bottom;
        const Rect body = ui.BeginDrawer(spec);

        const float x0 = body.x0 + 40, x1 = body.x1 - 48;
        ScrollSpec scroll;
        scroll.edge = 110;
        const float off = ui.BeginScroll("mods.drawer.body:" + m.name, Rect{x0 - 30, header, x1 + 30, bottom}, scroll);
        float y = header + 26 - off;
        if (m.gb.present) y += Hero(m, x0, y, x1) + 18;
        RowSpec on;
        on.id = "mods.d.on", on.label = text.enabled, on.enabled = m.can_toggle, on.is_default = true;
        on.captions.push_back({m.theme ? text.theme_now : text.restart, 0});
        bool enabled = m.enabled;
        const Reply toggle = ui.ToggleRow(on, &enabled, x0, y, x1);
        if (toggle.changed) Toggle(m);
        y += toggle.h;
        for (const std::string &w : m.warnings) y += 22 + Card(ui, "warning", p.warn, w, x0, y + 22, x1);
        if (!m.warnings.empty()) y += 22;
        if (m.has_update) {
            RowSpec row;
            row.id = "mods.d.update", row.label = text.update, row.icon = "download", row.kind = RowKind::Chevron;
            const Reply reply = ui.ActionRow(row, x0, y, x1);
            if (reply.activated) src.Update(m.name);
            y += reply.h;
        }
        if (m.enabled && (!m.options_page.empty() || m.legacy_options)) { // only while it is on (the line's rule)
            RowSpec row;
            row.id = "mods.d.options", row.label = text.options, row.icon = "settings", row.kind = RowKind::Chevron;
            const Reply reply = ui.ActionRow(row, x0, y, x1);
            if (reply.activated) Options(m);
            y += reply.h;
        }
        // its files, in the file explorer
        RowSpec files;
        files.id = "mods.d.contents", files.label = text.contents, files.icon = "folder", files.kind = RowKind::Chevron;
        if (m.files >= 0) files.value = m.files == 1 ? text.files_1 : Format(text.files, std::to_string(m.files), "%d");
        files.enabled = src.Files() != nullptr && !m.folder.empty();
        const Reply content = ui.ActionRow(files, x0, y, x1);
        if (content.activated) ShowFiles(m);
        y += content.h;
        if (m.gb.present) y += About(m, x0, y, x1);
        RowSpec del;
        del.id = "mods.d.remove", del.label = text.remove, del.icon = "trash", del.destructive = true;
        const Reply remove = ui.ActionRow(del, x0, y, x1);
        if (remove.activated) AskRemove(m);
        y += remove.h;
        ui.EndScroll(y + off - header + 40);
        ui.EndLayer();
    }

    // ---- an options page of the older kind, in the page's place
    void Legacy(const ModItem &m) {
        const float w = std::min(kPageWidth, r.w - 2 * ui.theme.m.margin);
        const float x0 = r.x + (r.w - w) / 2 + 16, x1 = r.x + (r.w + w) / 2 - 24;
        float y = r.y;
        y += ui.Section(m.title.empty() ? m.name : m.title, x0, y, x1, 30) + 16;
        if (m.legacy_options) src.LegacyOptions(m, ui, Rect{x0, y, x1, r.y + r.h}, st.legacy_opened);
        else ui.Note(text.no_options, x0, y, x1);
        st.legacy_opened = false;
    }
};

} // namespace

std::vector<int> ModsFiltered(const std::vector<ModItem> &mods, ModsFilter filter) {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(mods.size()); ++i) {
        const ModItem &m = mods[static_cast<size_t>(i)];
        const bool show = filter == ModsFilter::All || (filter == ModsFilter::On && m.enabled) || (filter == ModsFilter::Off && !m.enabled) ||
                          (filter == ModsFilter::Updates && m.has_update);
        if (show) out.push_back(i);
    }
    return out;
}

std::vector<ModsFilter> ModsFilters(const std::vector<ModItem> &mods, ModsFilter *filter) {
    std::vector<ModsFilter> out;
    bool updates = false;
    for (const ModItem &m : mods) updates = updates || m.has_update;
    if (!mods.empty()) {
        out = {ModsFilter::All, ModsFilter::On, ModsFilter::Off};
        if (updates) out.push_back(ModsFilter::Updates);
    }
    if (filter && std::find(out.begin(), out.end(), *filter) == out.end()) *filter = ModsFilter::All;
    return out;
}

void mods_view(Ui &ui, const ShellCtx &ctx, PageRect r, ModsSource &src, const ModsText &text, ModsPageState &st) {
    if (ctx.entered) src.Enter();
    src.Poll();
    View v{ui, ctx, r, src, text, st, src.Mods()};
    if (ctx.entered && ctx.arg && *ctx.arg) { // "mods/<mod>": its details; "mods/<mod>/options": its options
        std::string name = ctx.arg;
        const size_t slash = name.find('/');
        const bool options = slash != std::string::npos && name.substr(slash + 1) == "options";
        if (slash != std::string::npos) name.resize(slash);
        if (const ModItem *m = Find(v.mods, name)) {
            st.drawer = m->name;
            st.legacy.clear();
            if (options) v.Options(*m);
        }
    }

    // the delete's answer (asked in a frame before)
    const ModalResult asked = ui.PollModal(kRemoveModal);
    if (asked.state == ModalResult::Action && asked.index == 0 && !st.removing.empty()) {
        src.Remove(st.removing);
        if (st.drawer == st.removing) st.drawer.clear();
        v.mods = src.Mods();
    }
    if (asked.state != ModalResult::Open && asked.state != ModalResult::None) st.removing.clear();

    // the file explorer over the page (and the drawer it was opened from) has every button while it is up
    if (st.explorer.open) {
        v.List();
        if (const ModItem *d = Find(v.mods, st.drawer)) v.Drawer(*d);
        v.Explorer();
        return;
    }

    const bool back = ui.Pressed(Pad::Back);
    if (!st.legacy.empty()) {
        const ModItem *m = Find(v.mods, st.legacy);
        if (m && !back) {
            v.Legacy(*m);
            return;
        }
        st.legacy.clear(); // back to the list (and the drawer it was opened from)
        if (back) src.BackUsed();
        v.List();
        if (const ModItem *d = Find(v.mods, st.drawer)) v.Drawer(*d);
        return;
    }
    const ModItem *shown = Find(v.mods, st.drawer);
    if (!shown) st.drawer.clear();
    if (shown && (back || ui.LayerDismissed(kDrawer))) {
        st.drawer.clear();
        shown = nullptr;
        if (back) src.BackUsed();
    }
    if (!shown) { // the list's own buttons
        const ModItem *focused = v.Focused();
        std::vector<Hint> hints;
        if (focused && focused->can_toggle) hints.push_back({Pad::X, text.hint_toggle});
        bool any_on = false;
        for (const ModItem &m : v.mods) any_on = any_on || (m.enabled && m.can_toggle);
        if (any_on) hints.push_back({Pad::Y, text.all_off});
        else if (!st.turned_off.empty()) hints.push_back({Pad::Y, text.all_on});
        src.Hints(hints);
        if (focused && ui.Pressed(Pad::X)) v.Toggle(*focused);
        if (ui.Pressed(Pad::Y)) v.AllOffOrBack();
    }
    const std::string drawer_before = st.drawer;
    v.List();
    // a line opened the drawer this frame: it is drawn from the next one, when the list's stops are behind it
    if (shown && drawer_before == st.drawer) v.Drawer(*shown);
}

} // namespace pages
