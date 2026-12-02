// The "setup" page: the player's copy of the game (a folder, a .nup or .nx, or one of the copies found in the usual
// places), how the RomFS is kept, then Set up with the progress of prepare.py's steps, its failure and its end. The
// same things as the start screen's game files page (ui/launcher/launcher.cpp page_files), in the native UI's look;
// the logic it stands for (setup_start, setup_cancel, the dialogs) is called by setup.cpp from what this answers.
#include "setup_view.h"

#include <string.h>

#include "pages_layout.h"

extern "C" {
#include "ui_text.h"
}

using namespace kit;

namespace pages {

namespace {

std::string T(UiTextId id) { return menu_text(id); }

const UiTextId kStepText[SETUP_STEPS] = {UI_LAUNCH_STEP_CHECK, UI_LAUNCH_STEP_EXEFS, UI_LAUNCH_STEP_ROMFS, UI_LAUNCH_STEP_GENERATE,
                                         UI_LAUNCH_STEP_COMPILE, UI_LAUNCH_STEP_SHADERS, UI_LAUNCH_STEP_WARM, UI_LAUNCH_STEP_CLEANUP};

// One step of the setup: its mark (a green disc with a tick done, a spinner under way, an empty ring to come), its
// name, "kept" when an earlier setup already did it and, for the one under way, a bar with its count.
float step_row(Ui &ui, const SetupState &st, int i, float x0, float y, float x1) {
    const Palette &p = ui.theme.pal;
    const TypeScale &t = ui.theme.type;
    const float h = 64, cy = y + h / 2, r = 20;
    const bool now = st.running && st.step == i, done = st.done[i] != 0;
    if (done) {
        ui.Disc(x0 + r, cy, r, p.good);
        ui.Icon("check", x0 + r - 12, cy - 12, 24, p.on_accent, 3.0f);
    } else if (now) {
        ui.Spinner(x0 + r, cy, 40);
    } else {
        ui.Disc(x0 + r, cy, r, p.track);
        ui.Disc(x0 + r, cy, r - 3, p.background);
    }
    const std::string name = T(kStepText[i]);
    float x = x0 + r * 2 + 22;
    const uint32_t col = done || now ? p.text : p.text_muted;
    ui.Text(Weight::Regular, t.body, x, cy - t.body * kLine / 2, col, name);
    x += ui.TextWidth(Weight::Regular, t.body, name) + 24;
    if (st.done[i] == 2) ui.Text(Weight::Regular, t.caption, x, cy - t.caption * kLine / 2, p.text_muted, T(UI_LAUNCH_STEP_KEPT));
    if (!now) return h;
    std::string count;
    if (st.total > 0) count = lay::fmt("%ld / %ld", st.progress, st.total);
    const float cw = count.empty() ? 0 : ui.TextWidth(Weight::Regular, t.caption, count) + 20, right = x1;
    if (right - cw - x < 120) return h;   // a narrow window: the name alone
    lay::progress(ui, x, cy, right - cw, st.total > 0 ? static_cast<float>(st.progress) / static_cast<float>(st.total) : -1, p.accent);
    if (!count.empty()) ui.Text(Weight::Regular, t.caption, right - cw + 20, cy - t.caption * kLine / 2, p.text_muted, count);
    return h;
}

// What the setup keeps of the last run, as rows of information.
float summary(Ui &ui, const SetupView &v, float x0, float y, float x1, SetupOut &out) {
    const float y0 = y;
    const struct {
        UiTextId label;
        std::string value;
    } rows[] = {
        {UI_LAUNCH_INFO_VERSION, v.game_version},
        {UI_LAUNCH_INFO_PORT, v.port.empty() ? "" : "MKW Recomp " + v.port},
        {UI_LAUNCH_INFO_ROMFS, v.setup_mode.empty() ? "" : T(v.setup_mode == "link" ? UI_LAUNCH_ROMFS_LINKED : UI_LAUNCH_ROMFS_COPIED)},
        {UI_LAUNCH_SOURCE, v.setup_source},
        {UI_LAUNCH_FILES_FOLDER, v.game_dir},
    };
    for (const auto &row : rows) {   // a record from an older setup lacks some
        if (row.value.empty()) continue;
        RowSpec s;
        s.id = "setup.info." + std::to_string(static_cast<int>(row.label));
        s.label = T(row.label);
        s.kind = RowKind::Value;
        s.value = row.value;
        s.stop = false;
        y += ui.Row(s, x0, y, x1).h;
    }
    RowSpec open;
    open.id = "setup.open";
    open.icon = "folder";
    open.label = T(UI_LAUNCH_OPEN_FOLDER);
    const Reply a = ui.ActionRow(open, x0, y, x1);
    y += a.h;
    if (a.activated) out.open_folder = true;
    return y - y0;
}

// The three steps of a setup: the copy, how its RomFS is kept, then Set up.
float setup_steps(Ui &ui, SetupView &v, float x0, float y, float x1, SetupOut &out) {
    const Palette &p = ui.theme.pal;
    const float y0 = y;
    const SetupState &st = v.st;
    const bool busy = st.running || v.picking;
    y += ui.Section(T(UI_LAUNCH_SOURCE), x0, y, x1, 24);
    y += 4;
    y += lay::para(ui, v.source.empty() ? T(UI_LAUNCH_NO_SOURCE) : v.source, x0 + 20, y, x1, v.source.empty() ? p.text_muted : p.text,
                   ui.theme.type.body, ui.theme.type.body_line) + 16;
    ButtonSpec folder;
    folder.id = "setup.pick_folder";
    folder.icon = "folder";
    folder.label = T(UI_LAUNCH_PICK);
    folder.enabled = !busy;
    folder.is_default = v.source.empty();
    folder.min_width = 0;
    const Reply f = ui.Button(folder, x0 + 20, y);
    ButtonSpec file;
    file.id = "setup.pick_file";
    file.icon = "file";
    file.label = T(UI_LAUNCH_PICK_NUP);
    file.enabled = !busy;
    file.min_width = 0;
    const Reply n = ui.Button(file, x0 + 20 + f.w + 24, y);
    if (f.activated) out.pick_folder = true;
    if (n.activated) out.pick_file = true;
    y += 88 + 12;

    // the copies found in the usual places: one row each, for a player with only a controller
    if (v.found.empty() && v.searching) {
        y += lay::para(ui, T(UI_LAUNCH_FOUND_SEARCHING), x0 + 20, y, x1) + 8;
    } else if (!v.found.empty()) {
        y += ui.Section(T(UI_LAUNCH_FOUND), x0, y, x1, 20);
        for (size_t i = 0; i < v.found.size(); ++i) {
            const FoundDump &d = v.found[i];
            RowSpec s;
            s.id = "setup.found." + std::to_string(i);
            const std::string kind = !strcmp(d.kind, "folder") ? T(UI_LAUNCH_FOUND_FOLDER) : !strcmp(d.kind, "nx") ? ".nx" : ".nup";
            s.label = lay::fmt("Mario Kart World %s  \xC2\xB7  %s", d.version, kind.c_str());
            s.check = v.source == d.path;
            s.enabled = !busy;
            s.captions.push_back({d.path, 0});
            const Reply a = ui.ActionRow(s, x0, y, x1);
            if (a.activated) v.source = d.path;
            y += a.h;
        }
    }

    y += ui.Section(T(UI_LAUNCH_ROMFS_MODE), x0, y, x1, 24);
    const struct {
        const char *id;
        bool link;
        UiTextId title, note;
    } modes[] = {{"setup.copy", false, UI_LAUNCH_ROMFS_COPY, UI_LAUNCH_ROMFS_COPY_NOTE},
                 {"setup.link", true, UI_LAUNCH_ROMFS_LINK, UI_LAUNCH_ROMFS_LINK_NOTE}};
    for (const auto &m : modes) {
        RowSpec s;
        s.id = m.id;
        s.label = T(m.title);
        s.check = v.link_romfs == m.link;
        s.enabled = !busy;
        s.captions.push_back({T(m.note), 0});
        const Reply a = ui.ActionRow(s, x0, y, x1);
        if (a.activated) v.link_romfs = m.link;
        y += a.h;
    }

    y += ui.Section(T(UI_LAUNCH_SETUP), x0, y, x1, 24);
    ButtonSpec go;
    go.id = "setup.go";
    go.icon = "play";
    go.label = T(v.ready ? UI_LAUNCH_SETUP_AGAIN : UI_LAUNCH_SETUP);
    go.kind = ButtonKind::Primary;
    go.enabled = !busy && !v.source.empty();
    go.is_default = !v.source.empty();
    if (ui.Button(go, x0 + 20, y).activated) out.start = true;
    y += 88 + 16;
    y += lay::para(ui, lay::fmt(T(UI_LAUNCH_INSTALLS_TO).c_str(), v.game_dir.c_str()), x0 + 20, y, x1) + 8;
    if (v.game_dir_env) y += lay::para(ui, T(UI_MENU_SET_BY_ENV) + " MKW_GAME_DIR", x0 + 20, y, x1) + 4;
    if (v.game_dir_invalid) {
#ifdef _WIN32
        y += lay::para(ui, lay::fmt(T(UI_LAUNCH_GAME_DIR_INVALID_WIN32).c_str(), 160), x0 + 20, y, x1, p.bad) + 4;
#else
        y += lay::para(ui, lay::fmt(T(UI_LAUNCH_GAME_DIR_INVALID).c_str(), 4000), x0 + 20, y, x1, p.bad) + 4;
#endif
    }
    return y - y0;
}

}  // namespace

std::string setup_error_text(const SetupState &st) {
    static const struct {
        const char *code;
        UiTextId text;
    } kWhy[] = {{"source", UI_SETUP_ERR_SOURCE},       {"nogame", UI_SETUP_ERR_NOGAME},
                {"encrypted", UI_SETUP_ERR_ENCRYPTED}, {"version", UI_SETUP_ERR_VERSION},
                {"romfs", UI_SETUP_ERR_ROMFS},         {"failed", UI_SETUP_ERR_FAILED},
                {"io", UI_SETUP_ERR_IO},               {"stopped", UI_SETUP_ERR_STOPPED},
                {"cancelled", UI_SETUP_ERR_CANCELLED}, {"no_setup", UI_SETUP_ERR_NO_SETUP},
                {"moved", UI_SETUP_ERR_MOVED},         {"mismatch", UI_SETUP_ERR_MISMATCH},
                {"space", UI_SETUP_ERR_SPACE}};
    std::string why = st.error;
    for (const auto &w : kWhy)
        if (!strcmp(st.code, w.code)) why = lay::fmt(menu_text(w.text), st.error);
    return lay::fmt(menu_text(UI_LAUNCH_SETUP_FAILED), why.c_str());
}

std::string setup_step_name(int step) { return step >= 0 && step < SETUP_STEPS ? T(kStepText[step]) : std::string(); }

std::string setup_state_text(const SetupView &v) {
    if (!v.gone.empty()) return T(UI_LAUNCH_FILES_GONE);
    if (v.ready && !v.game_version.empty()) return lay::fmt(menu_text(UI_LAUNCH_FILES_READY_AS), v.game_version.c_str());
    return T(v.ready ? UI_LAUNCH_FILES_READY : UI_LAUNCH_FILES_MISSING);
}

SetupOut setup_view(Ui &ui, SetupView &v, const PageRect &r) {
    SetupOut out;
    const Palette &p = ui.theme.pal;
    const TypeScale &t = ui.theme.type;
    const SetupState &st = v.st;
    const lay::Column c = lay::column(ui, r);
    if (v.source.empty() && !v.found.empty()) {   // with no copy chosen yet the first of a known version is (a .nup of a
        size_t pick = 0;                          // version the setup does not take would only fail it), else the first
        while (pick < v.found.size() && !strcmp(v.found[pick].version, "?")) pick++;
        v.source = v.found[pick < v.found.size() ? pick : 0].path;
    }
    const float off = lay::begin_scroll(ui, "setup", r);
    float y = r.y + 16 - off;

    if (!v.ready && !st.running && !st.finished) {   // the first start: what this is for
        ui.Text(Weight::ExtraBold, t.display, c.x0, y, p.text, T(UI_SETUP_WELCOME));
        y += t.display * kLine + 12;
        y += lay::para(ui, T(UI_LAUNCH_FILES_HELP), c.x0, y, c.x1, p.text, t.body, t.body_line) + 28;
    }
    y += lay::state_line(ui, v.ready && v.gone.empty() ? lay::Tone::Good : lay::Tone::Warn, setup_state_text(v), c.x0, y, c.x1) + 8;
    if (!v.gone.empty()) y += lay::para(ui, lay::fmt(menu_text(UI_LAUNCH_FILES_GONE_HELP), v.gone.c_str()), c.x0 + 38, y, c.x1) + 8;
    if (v.save_failed) y += lay::para(ui, T(UI_MENU_SAVE_FAILED), c.x0 + 38, y, c.x1, p.bad) + 8;
    y += 12;

    if (st.finished < 0) {   // why it failed, Try again (prepare.py keeps the steps already done) and the log
        const std::string msg = setup_error_text(st);
        const float pad = 28, tw = c.w() - 2 * pad, th = lay::text_h(ui, Weight::Regular, t.body, msg, tw, t.body_line);
        const float h = pad + th + 20 + 88 + pad;
        lay::card(ui, c.x0, y, c.x1, y + h, lay::Tone::Bad);
        ui.TextWrap(Weight::Regular, t.body, c.x0 + pad, y + pad, p.bad, msg, tw, t.body_line);
        ButtonSpec retry;
        retry.id = "setup.retry";
        retry.icon = "refresh";
        retry.label = T(UI_LAUNCH_RETRY);
        retry.kind = ButtonKind::Primary;
        retry.is_default = true;
        retry.enabled = v.tools && !v.source.empty();
        const Reply a = ui.Button(retry, c.x0 + pad, y + pad + th + 20);
        ButtonSpec log;
        log.id = "setup.log";
        log.label = T(UI_MENU_OPEN_LOG);
        if (ui.Button(log, c.x0 + pad + a.w + 24, y + pad + th + 20).activated) out.open_log = true;
        if (a.activated) out.start = true;
        y += h + 24;
    }
    if (st.finished > 0) {
        y += lay::state_line(ui, lay::Tone::Good, T(UI_LAUNCH_SETUP_DONE), c.x0, y, c.x1) + 16;
        ButtonSpec done;
        done.id = "setup.done";
        done.icon = "check";
        done.label = T(UI_PAGE_DONE);
        done.kind = ButtonKind::Primary;
        done.is_default = true;
        if (ui.Button(done, c.x0 + 38, y).activated) out.finish = true;
        y += 88 + 24;
    }
    if (st.running || st.finished) {   // the steps, one per line
        for (int i = 0; i < SETUP_STEPS; ++i) y += step_row(ui, st, i, c.x0 + 8, y, c.x1);
        if (st.running) {
            y += 16;
            ButtonSpec cancel;
            cancel.id = "setup.cancel";
            cancel.label = T(UI_LAUNCH_CANCEL);
            cancel.is_default = true;
            if (ui.Button(cancel, c.x0 + 8, y).activated) out.cancel = true;
            y += 88;
        }
        y += 24;
    }

    if (v.ready) y += summary(ui, v, c.x0, y, c.x1, out) + 12;
    if (!v.tools) {
        y += lay::para(ui, T(UI_LAUNCH_NO_TOOLS), c.x0, y, c.x1, p.warn, t.body, t.body_line);
    } else if (v.ready) {
        RowSpec again;
        again.id = "setup.again";
        again.icon = "refresh";
        again.label = T(UI_LAUNCH_SETUP_AGAIN);
        again.kind = RowKind::Chevron;
        again.enabled = !st.running;
        again.captions.push_back({T(UI_LAUNCH_SETUP_AGAIN_HINT), 0});
        const Reply a = ui.ActionRow(again, c.x0, y, c.x1);
        if (a.activated) v.expanded = !v.expanded;
        y += a.h;
        if (v.expanded || st.running || st.finished) y += setup_steps(ui, v, c.x0, y, c.x1, out);
    } else {
        y += setup_steps(ui, v, c.x0, y, c.x1, out);
    }
    lay::end_scroll(ui, y, off, r);
    return out;
}

}  // namespace pages
