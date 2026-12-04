// The start screen's decisions that are not drawing (shell_launch.h). Each check is the classic start screen's, from
// ui/launcher/launcher.cpp at 0.1.20 (page_main's Play, console_start, no_window, launcher_run, files_gone,
// setup_from_other_version, last_run_fatal, start_screen_asked, setup_paths_finished), in one place and without its
// window: read that file's comments for the issues behind them.
#include "shell_launch.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui/launcher/launcher.h"
#include "ui/launcher/launcher_finddumps.h"
#include "ui/launcher/launcher_lastrun.h"
#include "ui/launcher/launcher_players.h"
#include "ui/launcher/launcher_setup.h"
#include "ui/launcher/launcher_update.h"
#include "ui/launcher/mods.h"

extern "C" {
#include "cfg.h"
#include "gamelib.h"
#include "platform/platform.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
extern const char rt_port_version[];
}

namespace shell {

namespace {

struct {
    char exe_dir[1024];
    char updated[96];
    bool was_updated, other_version, tools, shot;
    bool play_after_setup; // Play with code mods changed: the setup builds the game code, then the game
    char romfs[PLAT_PATH_MAX * 2], exefs[PLAT_PATH_MAX * 2];
} L;

void StatePath(char *out, size_t cap) { snprintf(out, cap, "%s/setup-state.json", cfg_game_dir()); }

bool StateExists() {
    char state[PLAT_PATH_MAX * 3];
    StatePath(state, sizeof state);
    return plat_file_exists(state) != 0;
}

// The last setup was made by another version (a player who updated by hand kept the old shaders and game code):
// its record names no port version, or another one.
bool SetupFromOtherVersion() {
    char path[PLAT_PATH_MAX * 3];
    StatePath(path, sizeof path);
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    if (!data) return false;
    static char buf[16384];
    const size_t n = size < sizeof buf - 1 ? static_cast<size_t>(size) : sizeof buf - 1;
    memcpy(buf, data, n);
    buf[n] = 0;
    free(data);
    char want[96];
    snprintf(want, sizeof want, "\"port\": \"%s\"", rt_port_version);
    return !strstr(buf, want);
}

// The last game run ended in a fatal error (logs/mkw.log, the previous run's until the next Play moves it).
bool LastRunFatal() {
    char p[PLAT_PATH_MAX * 2];
    snprintf(p, sizeof p, "%s/logs/mkw.log", cfg_game_dir());
    PlatFile *f = plat_file_open(p);
    if (!f) return false;
    static char tail[65536];
    PlatFileId id;
    int64_t got = 0;
    if (plat_file_id(f, &id)) {
        const uint64_t from = id.size > sizeof tail - 1 ? id.size - (sizeof tail - 1) : 0;
        got = plat_file_pread(f, tail, sizeof tail - 1, from);
    }
    plat_file_close(f);
    if (got <= 0) return false;
    tail[got] = 0;
    return strstr(tail, "FATAL") != nullptr || strstr(tail, "fatal signal") != nullptr;
}

// View / Select (Minus) held on any gamepad in the first 400 ms: the player asks for the start screen.
bool StartScreenAsked() {
    if (cfg_bool("MKW_WHEEL") && cfg_bool("MKW_WHEEL_FFB_ON")) SDL_InitSubSystem(SDL_INIT_HAPTIC); // first: input.c
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) return false;
    bool asked = false;
    for (int t = 0; t < 8 && !asked; t++) {
        SDL_UpdateGamepads();
        int n = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&n);
        for (int i = 0; ids && i < n && !asked; i++) {
            SDL_Gamepad *g = SDL_OpenGamepad(ids[i]);
            if (!g) continue;
            SDL_UpdateGamepads();
            asked = SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_BACK);
            SDL_CloseGamepad(g);
        }
        SDL_free(ids);
        if (!asked) SDL_Delay(50);
    }
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    return asked;
}

// What every way into the game does last: a stale .merged must not boot (usually a no-op fresh-check), and with
// another set of mods than the last start the save of the player about to play is copied first.
void BeforeGame() {
    mods_merge_sync(L.exe_dir);
    char player[PLAT_PATH_MAX * 2];
    launcher_player_dir(player, sizeof player);
    if (player[0]) mods_before_play(player);
}

// prepare.py wrote the linked package or folder (or "romfs" for a copy) into mkw.ini in another process: the mods
// merge against the path the next game process will read.
void SetupPathsFinished(const SetupState &state) {
    static unsigned seen;
    if (!state.finished || seen == state.generation) return;
    seen = state.generation;
    if (state.finished > 0 && cfg_reload_key("MKW_ROMFS")) launcher_refresh_romfs();
}

} // namespace

void LaunchInit(bool shot) {
    L.shot = shot;
    L.exe_dir[0] = 0;
    if (plat_exe_path(L.exe_dir, sizeof L.exe_dir)) {
        char *cut = plat_last_sep(L.exe_dir);
        if (cut) *cut = 0;
    } else {
        L.exe_dir[0] = 0;
    }
    L.was_updated = update_just_installed(L.exe_dir, L.updated, sizeof L.updated) != 0;
    // or the warm step's caches are for another GPU driver (setup_gpu_changed): warmed again there, with its bar
    L.other_version = !L.was_updated && !L.shot && (SetupFromOtherVersion() || setup_gpu_changed(cfg_game_dir()));
    L.tools = false;
}

const char *LaunchExeDir() { return L.exe_dir; }
bool LaunchTools() { return L.tools; }
const char *LaunchUpdatedTag() { return L.was_updated ? L.updated : ""; }

void LaunchSetRomfs(const char *romfs) { snprintf(L.romfs, sizeof L.romfs, "%s", romfs ? romfs : ""); }
void LaunchSetExefs(const char *exefs) { snprintf(L.exefs, sizeof L.exefs, "%s", exefs ? exefs : ""); }

const char *LaunchFilesGone() {
    static uint64_t at;
    static const char *gone;
    const uint64_t now = SDL_GetTicks();
    if (at && now - at < 1000) return gone;
    at = now ? now : 1;
    const char *was = gone;
    gone = nullptr;
    if (!rt_game_present()) return gone; // not set up: the setup page says that already
    if (L.romfs[0] && !plat_dir_exists(L.romfs) && !plat_file_exists(L.romfs)) gone = L.romfs;
    else if (L.exefs[0] && !plat_dir_exists(L.exefs)) gone = L.exefs;
    if (gone != was) {
        if (gone) rt_log("launcher: the game files are not at %s", gone);
        else rt_log("launcher: the game files are back");
    }
    return gone;
}

bool LaunchReady() { return rt_game_present() && !LaunchFilesGone(); }

bool LaunchConsoleStart(bool wants_page) {
    if (L.shot || wants_page) return false;
    const char *mode = cfg_value("MKW_START_SCREEN");
    const bool skip = !strcmp(mode, "skip") || (!strcmp(mode, "auto") && cfg_steam_console());
    if (!skip) return false;
    const char *why = !rt_game_present()                       ? "the game files are not set up"
                      : LaunchFilesGone()                      ? "the game files are not where the setup left them"
                      : L.was_updated || L.other_version       ? "the game files are to be set up again"
                      : mods_code_changed() && StateExists()   ? "a code mod is to be built"
                      : LastRunFatal()                         ? "the last run ended in an error"
                      : StartScreenAsked()                     ? "View / Select held"
                                                               : nullptr;
    if (why) {
        rt_log("launcher: start screen shown (MKW_START_SCREEN=%s): %s", mode, why);
        return false;
    }
    BeforeGame(); // as Play does
    rt_log("launcher: start screen skipped (MKW_START_SCREEN=%s%s): the game starts", mode,
           cfg_steam_console() ? ", started by Steam's Big Picture or Gaming Mode" : "");
    return true;
}

bool LaunchWithoutWindow() {
    if (SDL_WasInit(SDL_INIT_VIDEO) && rt_game_present() && !LaunchFilesGone()) {
        rt_log("launcher: no start screen: the game starts");
        return true;
    }
    return false;
}

bool LaunchStartWork() {
    L.tools = setup_available(L.exe_dir) != 0;
    const bool state = StateExists();
    if (!L.shot && state) { // a set-up folder: GameBanana's 1-Click opens this program
        char exe[PLAT_PATH_MAX * 2];
        const char *appimage = getenv("APPIMAGE"); // Linux: the AppImage, not the mounted copy inside it
        if (appimage && *appimage) snprintf(exe, sizeof exe, "%s", appimage);
        else if (!plat_exe_path(exe, sizeof exe)) exe[0] = 0;
        if (exe[0] && !plat_url_scheme("mkw-recomp", "MKW Recomp mods", exe, "--gb-install"))
            rt_log("launcher: the mkw-recomp: links (GameBanana 1-Click) could not be registered");
    }
    bool resetup = false;
    if ((L.was_updated || L.other_version) && L.tools && state) {
        if (L.other_version) rt_log("launcher: the game files were set up by another version or driver: setting up again what changed");
        // no source and no mode: prepare.py takes both from the record, so the player's RomFS choice survives an
        // update (asking for "copy" here would copy the whole RomFS over a linked one)
        setup_start(L.exe_dir, cfg_game_dir(), nullptr, -1);
        resetup = true;
    } else if (!L.shot || getenv("MKW_UPDATE_AS")) {
        update_check_start(L.exe_dir, false);
    }
    if (!L.shot || getenv("MKW_LAUNCHER_LASTRUN")) lastrun_start(L.exe_dir, cfg_game_dir());
    if (L.tools && (!L.shot || getenv("MKW_LAUNCHER_FIND"))) finddumps_start(L.exe_dir, cfg_game_dir());
    rt_log("launcher: start screen (native), game files %s, setup tools %s", rt_game_present() ? "ready" : "not set up",
           L.tools ? "present" : "missing");
    return resetup;
}

const char *LaunchFirstPage() { return (!rt_game_present() || LaunchFilesGone()) && !L.shot ? "setup" : nullptr; }

Play LaunchPlay() {
    if (!LaunchReady()) return Play::NotReady;
    if (mods_code_changed() && L.tools && StateExists()) { // a set-up folder (not build/mkw)
        // a code mod changed: the game code is built again first (generate and compile), on the setup page
        L.play_after_setup = true;
        setup_start(L.exe_dir, cfg_game_dir(), nullptr, -1); // the RomFS mode is not part of this: the record's
        return Play::Setup;
    }
    BeforeGame();
    return Play::Start;
}

bool LaunchTick() {
    const SetupState setup = setup_state();
    SetupPathsFinished(setup); // before the merge below, or a new import from this frame's input
    if (!L.play_after_setup || !setup.finished) return false;
    L.play_after_setup = false; // the same snapshot: a new completion must refresh paths first
    if (setup.finished <= 0) return false;
    mods_code_built();
    BeforeGame();
    return true;
}

} // namespace shell
