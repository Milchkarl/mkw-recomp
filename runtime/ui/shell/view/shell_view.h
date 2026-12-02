// The native start screen between the kit's BeginFrame and EndFrame (shell_view.cpp): the page on top of the stack
// with its transition, the header and the hint bar around it, Back, the pages' ShellCtx, the routing of page ids to
// pages::* and to the mods' pages (a mod's page that is a drawer over the page on top), and what the UI registry sends up (pages a mod asks to open, toasts and the press
// of one, questions, the mods' welcome steps, the notice of a mod that faulted). No window, no SDL, no settings: the window host (shell_host.cpp) owns those and calls
// Frame; a test calls it on a headless context.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "kit.h"
#include "pages.h"
#include "shell_feed.h"
#include "shell_launch.h"
#include "shell_modpage.h"
#include "shell_stack.h"

namespace pages {
// "home": the tiles, the state line and the dock, with the mods' home items (pages/home.cpp). It draws the whole
// stage above the hint bar: the home has no header.
void home(kit::Ui &ui, const ShellCtx &ctx, PageRect r);
} // namespace pages

namespace shell {

// What the host does for the view; a test gives its own. Each may stay unset.
struct Services {
    Play (*play)() = nullptr;      // the Play sequence (shell_launch.h LaunchPlay)
    void (*mods_sync)() = nullptr; // the enabled mods changed (plugin/ui_ext.h ui_ext_launcher_sync)
    TextureFn texture = nullptr;   // a mod's texture as the draw list's
    // A welcome step that is not required was opened once for the player (plugin/ui_ext.h ui_ext_welcome_seen)
    int (*welcome_seen)(uint32_t owner, const char *id, int set) = nullptr;
    int (*copy)(const char *utf8) = nullptr; // onto the clipboard (platform.h plat_clipboard_set)
};

// The first welcome step (mkw_ui.h MkwUiWelcome) that is required, not done and whose page is there: Play waits for
// it. False when there is none.
bool RequiredWelcome(UiReg *out);

enum class End : uint8_t { None, Play, Quit };

class View {
  public:
    explicit View(const Services &services);
    ~View();
    View(const View &) = delete;
    View &operator=(const View &) = delete;

    // The home at the bottom and, when first_page names another page, that page over it.
    void Start(const char *first_page, uint64_t now_ms);
    // One frame, between ui.BeginFrame and ui.EndFrame.
    void Frame(kit::Ui &ui);

    // What a page asks through its ShellCtx, done at the start of the next frame.
    void Open(const std::string &page_id);
    void Back();
    void Play();
    void Quit();

    End Ended() const { return end_; }
    void EndWith(End end) { end_ = end; } // the host: the setup Play waited for is done, the window was closed
    const Stack &Pages() const { return stack_; }
    // The mod's page open as a drawer over the page on top ("mod:<mod folder>/<page>"), "" none. A page whose
    // registration says MKW_UI_PRESENT_DRAWER opens so: over the stack, not on it. Back closes it; a page opened
    // while it is up closes it first; one drawer at a time.
    const std::string &Drawer() const { return drawer_; }

    // shell.h's calls of the pages land here.
    void ModsChanged() { mods_changed_ = true; }
    void BackUsed() { back_used_ = true; }
    void Hints(const std::vector<kit::Hint> &hints) { hints_ = hints; }
    static View *Active(); // the one made last and still there, or nullptr
    TextureFn Textures() const { return services_.texture; } // for the home's pictures of the mods' items

  private:
    struct Ask {
        enum Type : uint8_t { OpenPage, GoBack, StartPlay } type;
        std::string id;
    };
    void Strings(kit::Ui &ui);
    void FromRegistry(kit::Ui &ui);
    void Welcome();
    void OpenOf(uint32_t owner, const char *page); // a page a registration names: the owner's, or "core:<page>"
    void Navigate(kit::Ui &ui);
    void OpenNow(kit::Ui &ui, const std::string &id);
    void BackNow(kit::Ui &ui);
    void LeaveTop();
    bool DrawMod(kit::Ui &ui, const Entry &top, PageRect r);
    void OpenDrawer(const std::string &id);
    void CloseDrawer();
    bool DrawDrawer(kit::Ui &ui);
    std::string DrawerLayer() const { return "shell.drawer:" + drawer_; }

    Services services_;
    Stack stack_;
    std::vector<Ask> asks_;
    std::map<std::string, std::unique_ptr<ModPage>> mod_pages_; // by the id of the stack entry showing it
    std::string drawer_;                     // the page open as a drawer, "" none
    std::unique_ptr<ModPage> drawer_page_;
    bool drawer_entered_ = false;            // not drawn yet since it opened
    std::vector<kit::Hint> hints_;
    End end_ = End::None;
    bool mods_changed_ = false, back_used_ = false;
    ToastFeed toasts_;
    AskFeed questions_;
    std::set<std::string> welcomed_; // the welcome steps opened by themselves in this run: "<owner>:<id>|<player>"
    uint32_t welcome_version_ = 0;   // the registry's version and the player when they were last looked at
    std::string welcome_player_;
    bool welcome_looked_ = false;
    const char *strings_lang_ = nullptr;
};

} // namespace shell
