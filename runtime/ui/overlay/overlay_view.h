// The in-game overlay between the kit's BeginFrame and EndFrame (overlay_view.cpp): the tab bar, the tab shown, the
// hint bar, the game's picture on its way into the Game tab's tile and back, Back and LB / RB, and the pages the
// tabs and the mods ask to open. No window, no Vulkan, no SDL, no settings: the host (overlay_host.cpp) owns those
// and calls Frame on the present thread; a test calls it on a headless context.
//
// The tabs, left to right: Game (the picture, Continue, Restart game, Quit game), every tab a mod registered for the overlay
// (mkw_ui.h MKW_UI_TAB_OVERLAY, in the registry's order; there while the registration is, so one comes and goes with
// its mod), Settings (pages::settings, the start screen's page), Mods (what is installed, and a mod's Options page).
// A mod's tab and page are drawn by the start screen's renderer of descriptors (shell_modpage.h); a page that says
// MKW_UI_PRESENT_DRAWER opens as the start screen's drawer over whatever is shown (shell_modpage.h DrawModDrawer).
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "kit.h"
#include "pages.h"
#include "registry.h"
#include "shell_modpage.h"

namespace overlay {

struct ModLine {
    std::string folder, title;
    bool on = false;
};

// The game's picture of this frame, live.
struct Picture {
    ImTextureID tex = 0;  // 0: there is none (an HDR10 swapchain, no image): the overlay fades over the dimmed game
    float w = 0, h = 0;   // its pixels
    kit::Rect on_stage;   // where the game shows it, in stage units
};

// What the host does for the view; a test gives its own. Each may stay unset.
struct Services {
    void (*close)() = nullptr;                // Continue, Back: the menu closes (the view sees it as open = false)
    void (*quit)() = nullptr;                 // Quit game, once the player said yes (with to_start: Quit application)
    // Restart game, once the player said yes: the game ends as Quit game ends it and starts again at once, so the
    // settings read at start apply. Unset: no Restart game row.
    void (*restart)() = nullptr;
    // Close game: the game ends and the start screen comes back. Set: the question before Quit game offers both,
    // Close game and Quit application. Unset (no start screen started this game): it asks about Quit game alone.
    void (*to_start)() = nullptr;
    std::vector<ModLine> (*mods)() = nullptr; // what is installed, asked when the Mods tab comes on screen
    std::string (*status)() = nullptr;        // why the settings could not be saved; empty: they were
    std::string (*profile)() = nullptr;       // the player playing, for the mods' builds
    shell::TextureFn texture = nullptr;       // a mod's texture as the draw list's
};

// The overlay's own words (the host takes them from the runtime's catalog).
struct Text {
    std::string game = "Game", settings = "Settings", mods = "Mods";
    std::string back_to_game = "Back to the Game", in_game = "In game";
    std::string resume = "Continue", quit = "Quit game", quit_body = "Progress since the last save is lost.";
    std::string close_game = "Close game", quit_app = "Quit application"; // the question's two answers (Services.to_start)
    std::string restart = "Restart game", restart_body = "Progress since the last save is lost. Settings that apply after a restart take effect.";
    std::string mods_note = "Mods are turned on and off on the start screen.", mods_none = "No mods here.";
    std::string on = "On", off = "Off";
    std::string version; // under the picture: the port's version and the game's
};

class View {
  public:
    explicit View(const Services &services);
    ~View();
    View(const View &) = delete;
    View &operator=(const View &) = delete;

    Text text;

    // One frame. open: the menu's state now (input.h has the game's pad idle while it is). A change of it starts the
    // picture's way in or back; false once nothing of the overlay is on screen (closed, and the way back over). The
    // host gives a closing a kit::Ui of its own: a modal or the keyboard left open must not stay over the game.
    bool Frame(kit::Ui &ui, const Picture &pic, bool open);
    // Something of the overlay was on screen in the last frame.
    bool Showing() const { return showing_; }
    // The picture is between its places: the host asks for it whole. Else Tile() of it is enough.
    bool Moving() const { return moving_; }
    // The height of the picture's tile in stage units while the Game tab shows it, 0 when no picture is shown.
    float Tile() const { return tile_h_; }

    // The key of the tab shown: "game", "settings", "mods", "tab:<owner>:<id>".
    const std::string &Shown() const { return selected_; }
    void Select(const std::string &key);
    // A page over the tab shown: "mod:<mod folder>/<page>" (a mod's page), "settings[/<tab>]" and "mods" (their tab).
    // Done at the start of the next frame; an id that names none of these is logged and ignored.
    void Open(const std::string &page_id);
    void Back();     // the page over the tab goes; none: nothing
    void AskQuit();  // the question before Quit game
    void AskRestart(); // the question before Restart game
    size_t Depth() const { return over_.size(); } // pages over the tab
    // The mod's page open as a drawer (mkw_ui.h MKW_UI_PRESENT_DRAWER) over the tab or the page over it:
    // "mod:<mod folder>/<page>", "" none. Back closes it; a page or tab asked while it is up closes it first.
    const std::string &Drawer() const { return drawer_; }

    // shell.h's calls of the pages land here (shell_page_sink).
    void BackUsed() { back_used_ = true; }
    void Hints(const std::vector<kit::Hint> &hints) { hints_ = hints; }

  private:
    struct Tab {
        enum Kind : uint8_t { Game, Settings, Mods, Mod } kind = Game;
        std::string key, title, icon;
        kit::Art art;   // Mod: its icon when that is a picture
        UiReg reg = {}; // Mod: the tab's registration
        bool off = false, busy = false;
    };
    struct Over { // a mod's page over the tab
        std::string id, mod, page;
        bool entered = true;
        kit::FocusMemo under; // where the focus was in what it covers
    };
    std::vector<Tab> Tabs();
    void Asks(kit::Ui &ui);
    int TabBar(kit::Ui &ui, const std::vector<Tab> &tabs, int at, bool inert); // the tab picked there, or -1
    kit::Rect GameTab(kit::Ui &ui, PageRect r, const Picture &pic);            // where its tile is
    void ModsTab(kit::Ui &ui, PageRect r, bool entered);
    bool ModTab(kit::Ui &ui, const Tab &tab, PageRect r, bool entered);
    bool OverPage(kit::Ui &ui, PageRect r);
    shell::ModPage *PageFor(const std::string &key);
    void Leave(const std::string &key);
    void Show(kit::Ui &ui, const std::string &key, int from, int to);
    void CloseDrawer();

    Services services_;
    bool open_ = false, showing_ = false, moving_ = false;
    bool pending_ = false;       // the state changed: its way starts with the frame that has the picture
    bool waited_ = false;        // ... and a frame went by without one
    bool with_picture_ = false;  // this opening or closing moves the picture
    uint64_t moved_at_ = 0;
    float tile_h_ = 0;
    kit::Rect tile_{};           // the Game tab's tile when it was last drawn
    bool tile_shown_ = false;

    std::string selected_ = "game", settings_arg_;
    bool entered_ = true;        // the tab shown was not drawn yet since it came on screen
    bool moved_ = false;         // ... and it came by Show or Select, not yet seen by the tab bar
    bool focus_tile_ = false;    // the opening's focus: the tile, once it is drawn
    uint64_t tab_at_ = 0;        // when the tab shown came, and from which side
    int tab_dir_ = 0;
    std::vector<Over> over_;
    std::string drawer_;                    // the page open as a drawer, "" none
    std::unique_ptr<shell::ModPage> drawer_page_;
    bool drawer_entered_ = false;
    std::vector<std::string> asks_;
    int ask_back_ = 0;
    bool ask_quit_ = false, ask_restart_ = false;
    std::map<std::string, std::unique_ptr<shell::ModPage>> pages_; // by tab key or the id of a page over a tab
    std::vector<UiReg> regs_;    // the mods' tabs at regs_version_ of the registry (and one empty record at the end)
    uint32_t regs_version_ = 0;
    std::vector<ModLine> mods_;
    std::vector<bool> mods_options_; // which of mods_ has an Options page now
    bool mods_stale_ = true;
    std::vector<kit::Hint> hints_;
    bool back_used_ = false;
};

} // namespace overlay
