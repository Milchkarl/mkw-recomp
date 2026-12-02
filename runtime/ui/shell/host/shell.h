// The native start screen's shell: what core/boot/main.c starts instead of the classic launcher_run(), and what the
// pages (ui/pages) may ask of it beyond pages.h's ShellCtx. The window, the page stack and the Play sequence are
// behind it (shell_host.cpp, shell_view.cpp, shell_launch.cpp).
//
// Which start screen runs: MKW_UI=native|classic in the environment, else mkw.ini's [ui] shell (MKW_SHELL), classic
// by default: the start screen as it was (ui/launcher/launcher.cpp), untouched.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// ---- core/boot/main.c
// 1: the native start screen; 0: the classic one. After cfg_init. A value that is neither warns and gives the default.
int shell_native(void);
// Every frame of a start screen or of the in-game menu (one thread): 1 once the player changed which interface mkw.ini
// asks for (Settings, General, Interface) and it is no longer the one running (running: 1 the new one, 0 the classic).
// The change is the player's word: an MKW_UI in the environment no longer overrides it, for this process and the next.
// The first call only takes note of the value.
int shell_switch_wanted(int running);
// Before ui_ext_launcher_start: what the mods' start may already ask of the start screen (their images, the
// runtime's own words by key).
void shell_hooks(void);
// As launcher_run(): LAUNCHER_PLAY (the Play sequence is done: start the game), LAUNCHER_QUIT or LAUNCHER_FAILED.
int shell_run(void);
// Where the game will read its files, as launcher_set_romfs / _exefs get them (main.c gives both the same paths):
// Play and the home's state check that they are still there.
void shell_set_romfs(const char *romfs);
void shell_set_exefs(const char *exefs);
// Before shell_run: a page to open over the home at start (GameBanana's 1-Click: "get_mods"), when the game files are
// there. NULL or "": none.
void shell_start_page(const char *page_id);
// Before shell_run: the player closed the game to come back here (the in-game overlay's Close game, main.c): the
// start screen shows whatever Start screen in the General tab says (skip, or Automatic from Steam's Big Picture).
void shell_from_game(void);
// A GameBanana 1-Click link (--gb-install URL; ui/pages/get_mods/get_mods.cpp): the Get Mods page opens with that mod's page and
// the question about that file. 1 when the link is one (the caller then starts "get_mods"), 0 when it is not.
int shell_gb_install(const char *url);

// ---- the pages (the UI thread, while shell_run runs)
// The folder of the executable (setup_start, mods_refresh, update_* take it); "" before shell_run.
const char *shell_exe_dir(void);
// The setup's tools are beside the executable (setup_available at start).
int shell_has_tools(void);
// The Mods page changed which mods are on: the mods' pages, tabs and home items follow at the end of this frame
// (plugin/ui_ext.h ui_ext_launcher_sync: a mod turned off loses them, one turned on is started).
void shell_mods_changed(void);
// A page used Back itself this frame (it closed a panel of its own, left its content for its sidebar): the shell does
// not go back a page for that press. Call it in the frame ui.Pressed(kit::Pad::Back) was acted on.
void shell_back_used(void);
// The window of the start screen (an SDL_Window *), for a system dialog's parent; NULL without one (a test).
void *shell_window(void);
// The window's fullscreen (F11 does the same): 0 or 1 sets it, -1 only asks. Returns what it is now.
int shell_fullscreen(int set);
// The start screen ends and the program starts again in a new process: the game folder changed
// (cfg_select_game_dir said 1).
void shell_restart(void);
// The start screen ends and the update in place starts (update_apply or update_revert said 1): update_relaunch
// once the window is gone.
void shell_relaunch_update(void);
// 1 while no GPU here can run the game (none, or only a CPU renderer; vk_gpu_check.h), checked again when the GPU
// settings change. 0 in a test.
int shell_gpu_bad(void);
// The game files the setup left that are not there now (a path), or NULL: launcher.cpp's files_gone, checked at most
// once a second.
const char *shell_files_gone(void);

#ifdef __cplusplus
}

#include <vector>

#include "kit.h"

// The hints of the page drawn this frame, between the shell's own Back and OK (a page calls it every frame it wants
// them: {kit::Pad::X, "Turn off"}, {kit::Pad::Y, "Sort"}). The buttons themselves are the page's to read
// (ui.Pressed).
void shell_hints(const std::vector<kit::Hint> &hints);

// Another host of the pages than the start screen's view (the in-game overlay, ui/overlay): shell_back_used,
// shell_hints and shell_mods_changed land in it while no view of the start screen is up. Each entry may stay unset;
// NULL takes the sink away.
struct ShellPageSink {
    void (*back_used)(void *self) = nullptr;
    void (*hints)(void *self, const std::vector<kit::Hint> &hints) = nullptr;
    void (*mods_changed)(void *self) = nullptr;
    void *self = nullptr;
};
void shell_page_sink(const ShellPageSink *sink);
#endif
