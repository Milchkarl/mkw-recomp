// pages::setup: the start screen's game files setup, as launcher.cpp page_files runs it. This file only gathers the
// snapshot setup_view.cpp draws and carries out what the player asked for, with the same calls: setup_start /
// setup_cancel (launcher_setup.h) and the found copies (launcher_finddumps.h). The copy is picked in the native file
// explorer (explorer.h), never the system's dialog: it works with a controller in Steam's Gaming Mode as anywhere else.
// Not carried over: choosing another game folder (it restarts the start screen), see README.md.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include <mutex>
#include <string>

#include "explorer_fs.h"
#include "pages_env.h"
#include "setup_view.h"
#include "shell.h"

extern "C" {
#include "cfg.h"
#include "gamelib.h"
#include "platform/platform.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace pages {

namespace {

SetupView g_view;
bool g_first_run;          // the page was entered with the game not set up: Done goes home
bool g_inited;
ExplorerState g_explorer;  // the copy's pick

// The last setup's record (tools/prepare/prepare.py), as launcher.cpp reads it for its game files page.
bool read_record(std::string *text) {
    char path[PLAT_PATH_MAX * 3];
    snprintf(path, sizeof path, "%s/setup-state.json", cfg_game_dir());
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    if (!data) return false;
    text->assign(reinterpret_cast<const char *>(data), size < 16383 ? static_cast<size_t>(size) : 16383);
    free(data);
    return true;
}

// A string of the record: the first "key": "..." with its escapes (\\, \") undone; "" when absent.
std::string json_str(const std::string &buf, const char *key) {
    const std::string pat = std::string("\"") + key + "\": \"";
    const size_t at = buf.find(pat);
    std::string out;
    if (at == std::string::npos) return out;
    for (size_t i = at + pat.size(); i < buf.size() && buf[i] != '"'; i++) {
        if (buf[i] == '\\' && i + 1 < buf.size()) i++;
        out += buf[i];
    }
    return out;
}

// What the last setup installed: the game version (its compile step's key is "<build id> <version> ..."), the port
// version, the copy and how its RomFS is kept; the copy and the mode fill the choices when none was made.
void read_info(SetupView &v) {
    std::string buf;
    v.game_version.clear(), v.port.clear(), v.setup_source.clear(), v.setup_mode.clear();
    if (!read_record(&buf)) return;
    char version[32] = "";
    sscanf(json_str(buf, "compile").c_str(), "%*s %31[0-9.]", version);
    v.game_version = version;
    v.port = json_str(buf, "port");
    v.setup_source = json_str(buf, "source");
    v.setup_mode = json_str(buf, "romfs_mode");
    if (v.source.empty() && !v.setup_source.empty()) {
        v.source = v.setup_source;
        v.link_romfs = v.setup_mode == "link";
    }
}

// The file explorer for the player's copy: a .nup or .nx file, or the folder with exefs and romfs; it opens where the
// copy chosen now is.
void pick(bool folder, const std::string &current) {
    ExplorerRequest q;
    q.mode = folder ? ExplorerMode::PickFolder : ExplorerMode::PickFile;
    q.purpose = "game_copy";
    q.title = menu_text(folder ? UI_LAUNCH_PICK : UI_LAUNCH_PICK_NUP);
    q.icon = "package";
    q.caption = menu_text(UI_EXPL_NOTE_GAME);
    if (!folder) q.exts = {"nup", "nx"};
    q.start = current;
    ExplorerOpen(g_explorer, q);
}

// Game files the setup left (a linked RomFS package or folder) that are not there now: where they were, else "". The
// start screen's files_gone() also looks at exefs/; this sees the one thing the record names.
std::string gone_path(const SetupView &v) {
    if (!v.ready || v.setup_mode != "link" || v.setup_source.empty()) return "";
    return plat_dir_exists(v.setup_source.c_str()) || plat_file_exists(v.setup_source.c_str()) ? "" : v.setup_source;
}

void enter(void) {
    const std::string &exe = env::exe_dir();
    g_view.tools = setup_available(exe.c_str()) != 0;
    g_view.ready = rt_game_present() != 0;
    g_first_run = !g_view.ready;
    read_info(g_view);
    if (g_view.tools && !g_inited) finddumps_start(exe.c_str(), cfg_game_dir());
    g_inited = true;
}

}  // namespace

void setup(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    if (ctx.entered || !g_inited) enter();
    SetupView &v = g_view;
    const bool was_running = v.st.running != 0;
    v.st = setup_state();
    v.ready = rt_game_present() != 0;
    if (was_running && !v.st.running) read_info(v);   // a setup ended: its record is new
    v.game_dir = cfg_game_dir();
    v.game_dir_env = cfg_from_env("MKW_GAME_DIR") != 0;
    v.game_dir_invalid = cfg_game_dir_invalid() != 0;
    v.save_failed = !cfg_last_save_ok();
    v.gone = gone_path(v);
    v.picking = g_explorer.open;
    FoundDump found[FOUND_MAX];
    int running = 0;
    const int n = finddumps_list(found, FOUND_MAX, &running);
    v.found.assign(found, found + n);
    v.searching = running != 0;

    const SetupOut out = setup_view(ui, v, r);
    if (g_explorer.open) { // over the page, with every button while it is up
        const ExplorerOut ex = explorer_view(ui, g_explorer, machine_files(), explorer_text(), r.y + r.h);
        if (ex.back_used) shell_back_used();
        if (g_explorer.open) shell_hints(ex.hints);
        if (ex.picked) v.source = ex.path;
    }

    const std::string &exe = env::exe_dir();
    if (out.pick_folder) pick(true, v.source);
    if (out.pick_file) pick(false, v.source);
    if (out.start) setup_start(exe.c_str(), cfg_game_dir(), v.source.empty() ? nullptr : v.source.c_str(), v.link_romfs);
    if (out.cancel) setup_cancel();
    if (out.open_folder) plat_open_folder(cfg_game_dir());
    if (out.open_log) {
        char logs[PLAT_PATH_MAX + 16];
        snprintf(logs, sizeof logs, "%s/logs", cfg_game_dir());
        plat_open_folder(logs);
    }
    if (out.finish) {
        if (g_first_run) ctx.open(ctx.self, "home");
        else ctx.back(ctx.self);
        g_first_run = false;
    }
}

}  // namespace pages
