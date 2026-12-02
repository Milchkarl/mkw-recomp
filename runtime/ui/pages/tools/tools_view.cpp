// The "tools" page: the start screen's Tools (ui/launcher/launcher.cpp page_tools) and the last run's notice
// (lastrun_row) as rows: Saves (back up, open the folders), Shortcuts, Updates (to the update page), Problems (the last
// run's end, report a problem, open the log folder). Add to Steam is not here: it needs the library images the start
// screen's window draws (see README.md).
#include "tools_view.h"

#include <string.h>

#include "pages_layout.h"

extern "C" {
#include "ui_text.h"
}

using namespace kit;

namespace pages {

namespace {

std::string T(UiTextId id) { return menu_text(id); }

// A row that does something, with a caption under it; true when pressed.
bool action(Ui &ui, const char *id, const char *icon, const std::string &label, const std::string &note, uint32_t note_colour,
            bool enabled, float x0, float *y, float x1, RowKind kind = RowKind::Plain) {
    RowSpec s;
    s.id = id;
    s.icon = icon;
    s.label = label;
    s.kind = kind;
    s.enabled = enabled;
    if (!note.empty()) s.captions.push_back({note, note_colour});
    const Reply a = ui.ActionRow(s, x0, *y, x1);
    *y += a.h;
    return a.activated;
}

}  // namespace

ToolsOut tools_view(Ui &ui, ToolsView &v, const PageRect &r) {
    ToolsOut out;
    const Palette &p = ui.theme.pal;
    const TypeScale &t = ui.theme.type;
    const lay::Column c = lay::column(ui, r, 1100);
    const ToolState &job = v.job;
    const bool busy = job.phase == TOOL_RUNNING;
    const float off = lay::begin_scroll(ui, "tools", r);
    float y = r.y + 16 - off;

    // how the last game ended, when it did not end well
    const LastRun &lr = v.last;
    if (lr.kind != LASTRUN_NONE) {
        std::string text, button;
        if (lr.kind == LASTRUN_KNOWN) {
            text = lay::fmt(menu_text(UI_LAUNCH_LASTRUN_KNOWN), lr.issue);
            button = lay::fmt(menu_text(UI_LAUNCH_LASTRUN_OPEN), lr.issue);
        } else if (lr.kind == LASTRUN_FIXED) {
            text = lay::fmt(menu_text(UI_LAUNCH_LASTRUN_FIXED), lr.tag);
        } else {
            text = T(UI_LAUNCH_LASTRUN_CRASH);
            button = T(UI_LAUNCH_LASTRUN_REPORT);
        }
        const lay::Tone tone = lr.kind == LASTRUN_FIXED ? lay::Tone::Warn : lay::Tone::Bad;
        const float pad = 28, tw = c.w() - 2 * pad, th = lay::text_h(ui, Weight::Regular, t.body, text, tw, t.body_line);
        const float h = pad + th + 20 + 88 + pad;
        lay::card(ui, c.x0, y, c.x1, y + h, tone);
        ui.TextWrap(Weight::Regular, t.body, c.x0 + pad, y + pad, lay::tone_colour(ui, tone), text, tw, t.body_line);
        float x = c.x0 + pad;
        if (!button.empty()) {
            ButtonSpec b;
            b.id = "tools.lastrun";
            b.label = button;
            b.kind = ButtonKind::Primary;
            b.is_default = true;
            const Reply a = ui.Button(b, x, y + pad + th + 20);
            if (a.activated) out.lastrun_open = true;
            x += a.w + 24;
        }
        ButtonSpec close;
        close.id = "tools.lastrun.close";
        close.label = T(UI_LAUNCH_LASTRUN_DISMISS);
        if (ui.Button(close, x, y + pad + th + 20).activated) out.lastrun_dismiss = true;
        y += h + 16;
    }

    y += ui.Section(T(UI_TOOLS_SAVES), c.x0, y, c.x1, lr.kind != LASTRUN_NONE ? 28 : 8);
    {
        const bool done = job.job == v.backup_job && job.phase == TOOL_DONE, failed = job.job == v.backup_job && job.phase == TOOL_FAILED;
        std::string note;
        if (done) {   // the zip's name: Open backups shows where
            const char *z = job.line + strlen(job.line);
            while (z > job.line && z[-1] != '/' && z[-1] != '\\') z--;
            note = lay::fmt(menu_text(UI_TOOLS_BACKUP_DONE), z);
        } else if (failed) {
            note = lay::fmt(menu_text(UI_TOOLS_FAILED), job.line);
        } else {
            note = lay::fmt(menu_text(UI_TOOLS_BACKUP_NOTE), v.player_name.c_str());
        }
        if (action(ui, "tools.backup", "download", T(UI_TOOLS_BACKUP), note, failed ? p.warn : done ? p.good : 0,
                   !busy && v.player_dir && v.setup_tools, c.x0, &y, c.x1))
            out.backup = true;
    }
    if (action(ui, "tools.saves", "folder", T(UI_TOOLS_OPEN_SAVES), "", 0, v.player_dir, c.x0, &y, c.x1)) out.open_saves = true;
    if (action(ui, "tools.backups", "folder", T(UI_TOOLS_OPEN_BACKUPS), "", 0, true, c.x0, &y, c.x1)) out.open_backups = true;

    y += ui.Section(T(UI_TOOLS_SHORTCUTS), c.x0, y, c.x1);
    if (action(ui, "tools.shortcut", "monitor", T(UI_LAUNCH_SHORTCUT_MAKE), v.shortcut_note, 0, true, c.x0, &y, c.x1)) out.shortcut = true;

    y += ui.Section(T(UI_TOOLS_UPDATES), c.x0, y, c.x1);
    if (action(ui, "tools.updates", "refresh", lay::fmt(menu_text(UI_TOOLS_VERSION), v.version.c_str()), "", 0, true, c.x0, &y, c.x1,
               RowKind::Chevron))
        out.updates = true;

    y += ui.Section(T(UI_TOOLS_PROBLEMS), c.x0, y, c.x1);
    if (action(ui, "tools.report", "flag", T(UI_TOOLS_REPORT), v.report_note.empty() ? T(UI_TOOLS_REPORT_NOTE) : v.report_note, 0, true,
               c.x0, &y, c.x1))
        out.report = true;
    if (action(ui, "tools.logs", "file", T(UI_MENU_OPEN_LOG), "", 0, true, c.x0, &y, c.x1)) out.open_log = true;
    lay::end_scroll(ui, y, off, r);
    return out;
}

}  // namespace pages
