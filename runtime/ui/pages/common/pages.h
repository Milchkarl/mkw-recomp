// The native start screen's core pages (owner 0 of the UI registry). The shell (runtime/ui/shell) owns the window,
// the page stack and its transitions, the header and the hint bar; a page draws only its content area, in stage units
// (runtime/ui/kit: 1080 high), every frame, and asks the shell to move through ShellCtx. Pages read and change state
// only through the runtime's UI-free logic (cfg, setup, update, mods, players, lastrun, tools...), never by drawing
// ImGui windows of their own.
#ifndef MKW_UI_PAGES_H
#define MKW_UI_PAGES_H

#include "kit.h"

struct ShellCtx {
    // Push a page by id: "home", "settings", "settings/<tab>", "mods", "mods/<mod folder>", "get_mods",
    // "get_mods/<GameBanana mod id>", "mod:<mod folder>/<page>"
    // (a page a mod registered through mkw_ui.h, e.g. "mod:photo-mode/options"), "setup", "update", "profiles",
    // "whats_new", "about", "tools". An unknown id is logged and ignored.
    void (*open)(void *self, const char *page_id);
    void (*back)(void *self);   // pop; on the root page it does nothing
    void (*play)(void *self);   // the one Play sequence (checks, then the game): pages never start the game themselves
    void (*quit)(void *self);
    void *self;
    const char *arg;   // the part of the opened id after the first '/', NULL if none ("settings/graphics": "graphics")
    int entered;       // 1 on the first frame after this page was opened or came back to the top
};

struct PageRect {
    float x, y, w, h;   // the content area in stage units, below the shell's header and above its hint bar
};

namespace pages {
// Each returns nothing; a page keeps its own state in statics or in a struct of its file.
void settings(kit::Ui &ui, const ShellCtx &ctx, PageRect r);    // "settings[/<tab>]", rows from the settings recorder
void mods(kit::Ui &ui, const ShellCtx &ctx, PageRect r);        // "mods[/<mod>]": list, on/off, details, Options
void get_mods(kit::Ui &ui, const ShellCtx &ctx, PageRect r);    // "get_mods[/<GameBanana mod id>]": GameBanana's mods, install
void setup(kit::Ui &ui, const ShellCtx &ctx, PageRect r);       // "setup": first run and set up again
void update(kit::Ui &ui, const ShellCtx &ctx, PageRect r);      // "update": the runtime's update check and install
void profiles(kit::Ui &ui, const ShellCtx &ctx, PageRect r);    // "profiles": players
void whats_new(kit::Ui &ui, const ShellCtx &ctx, PageRect r);   // "whats_new": release notes
void about(kit::Ui &ui, const ShellCtx &ctx, PageRect r);       // "about": version, licences, credits
void tools(kit::Ui &ui, const ShellCtx &ctx, PageRect r);       // "tools": the start screen's tools (report a bug...)

// The Settings page is drawn in the running game (the in-game overlay, ui/overlay) and not on the start screen: a
// setting the game reads at start is marked "after restart", and LB / RB are left to the host's own tabs.
void settings_in_game(bool on);

// The header title of a page id (already translated), for the shell.
const char *title(const char *page_id);
}  // namespace pages

#endif
