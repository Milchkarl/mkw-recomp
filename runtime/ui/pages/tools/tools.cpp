// pages::tools: the start screen's Tools page (ui/launcher/launcher.cpp page_tools) and the last run's notice, with
// the same calls: tool_start (saves.py in a child process), plat_open_folder, plat_desktop_shortcut, sysinfo_text and
// plat_clipboard_set for a bug report, lastrun_state / lastrun_dismiss. This file gathers the snapshot tools_view.cpp
// draws and carries out what it answers with.
#include <stdio.h>
#include <string.h>

#include <string>

#include "pages_env.h"
#include "tools_view.h"
#include "ui/launcher/launcher_players.h"
#include "ui/launcher/launcher_setup.h"

extern "C" {
#include "cfg.h"
#include "platform/platform.h"
#include "sysinfo.h"
#include "ui_text.h"
extern const char rt_port_version[];
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace pages {

namespace {

enum { JOB_BACKUP = 1 };   // launcher.cpp's job ids: the Tools page's backup, then Add to Steam (2)

ToolsView g_view;
bool g_tools;

// The program the shortcuts start: the AppImage on Linux (its AppRun's copy of mkw needs the AppImage's libraries).
bool shortcut_target(char *exe, size_t cap) {
    const char *appimage = getenv("APPIMAGE");
    if (appimage && *appimage && strlen(appimage) < cap) return snprintf(exe, cap, "%s", appimage), true;
    return plat_exe_path(exe, cap) != 0;
}

void make_shortcut() {
    char exe[1100], made[1100];
    if (!shortcut_target(exe, sizeof exe)) return;
    const int ok = plat_desktop_shortcut("Mario Kart World", exe, env::exe_dir().c_str(), made, sizeof made);
    char note[1400];
    snprintf(note, sizeof note, menu_text(ok ? UI_LAUNCH_SHORTCUT_DONE : UI_LAUNCH_SHORTCUT_FAILED), made);
    g_view.shortcut_note = note;
    rt_log("launcher: desktop shortcut %s %s", ok ? "made:" : "failed", ok ? made : "");
}

}  // namespace

void tools(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    (void)ui;
    ToolsView &v = g_view;
    const std::string &exe = env::exe_dir();
    if (ctx.entered) g_tools = setup_available(exe.c_str()) != 0;
    char player[PLAT_PATH_MAX * 2];
    launcher_player_dir(player, sizeof player);
    v.job = tool_state();
    v.backup_job = JOB_BACKUP;
    v.player_name = launcher_player_name();
    v.player_dir = player[0] != 0;
    v.version = rt_port_version;
    v.last = lastrun_state();
    v.setup_tools = g_tools;

    const ToolsOut out = tools_view(ui, v, r);

    char backups[PLAT_PATH_MAX + 16];
    snprintf(backups, sizeof backups, "%s/backups", cfg_game_dir());
    if (out.backup && v.player_dir) {
        const std::string name = launcher_player_name();
        const char *args[] = {"backup", "--profile", player, "--dest", backups, "--name", name.c_str(), nullptr};
        tool_start(exe.c_str(), JOB_BACKUP, "prepare/saves.py", args);
    }
    if (out.open_saves && v.player_dir) plat_open_folder(player);
    if (out.open_backups) {
        plat_file_mkdir_p(backups);
        plat_open_folder(backups);
    }
    if (out.shortcut) make_shortcut();
    if (out.updates) ctx.open(ctx.self, "update");
    if (out.report) {
        // what a bug report needs, on the clipboard to paste into the form the button opens
        static char info[16384];
        const bool copied = sysinfo_text(info, sizeof info) > 0 && plat_clipboard_set(info);
        v.report_note = menu_text(copied ? UI_TOOLS_REPORT_COPIED : UI_MENU_ACTION_FAILED);
        env::open_url(std::string("https://github.com/") + env::report_repo() + "/issues/new?template=bug_report.yml");
    }
    if (out.open_log) {
        char dir[PLAT_PATH_MAX];
        if (sysinfo_log_folder(dir, sizeof dir)) plat_open_folder(dir);
    }
    if (out.lastrun_open) {
        char url[300];
        if (v.last.kind == LASTRUN_KNOWN) snprintf(url, sizeof url, "https://github.com/%s/issues/%d", env::known_repo(), v.last.issue);
        else snprintf(url, sizeof url, "https://github.com/%s/issues/new?template=bug_report.yml", env::report_repo());
        env::open_url(url);
    }
    if (out.lastrun_dismiss) lastrun_dismiss();
}

}  // namespace pages
