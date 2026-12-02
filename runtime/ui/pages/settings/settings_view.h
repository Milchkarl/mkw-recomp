// The Settings page's drawing (settings_view.cpp): the launcher's [sidebar | rows] frame over a source of tabs and
// rows. The page (settings.cpp) gives it the runtime's recorder; the tests (tests/ui/pages) give it a fake one, so
// nothing here knows cfg, the plugins or a window.
#pragma once

#include <string>
#include <vector>

#include "pages.h"
#include "settings_rows.h"

namespace pages {

struct SettingsTab {
    enum Kind : uint8_t {
        Rows,     // the recorder's rows
        Embedded, // a mod's tab of the in-game menu (MkwPluginApi.settings_tab): the source draws it (Dear ImGui)
    };
    std::string key;   // "settings/<key>" opens on it; unique
    std::string title; // translated
    std::string icon;  // the kit's
    Kind kind = Rows;
    int index = 0;     // the source's own number for it
    bool quiet = false; // testing and troubleshooting (Advanced, Hacks): after a rule, at the end of the list
};

// The words the frame adds to the rows' own (the page takes them from the runtime's catalog).
struct SettingsText {
    std::string after_restart = "Applies after restarting the game"; // under a row, in the game only
    std::string start_note;   // over the rows on the start screen: changes save at once, apply when the game starts
    std::string reset = "Reset", cancel = "Cancel";
    std::string reset_ask;    // the reset's question; empty: the row's description
    std::string none = "Nothing to set here.";
};

class SettingsSource {
  public:
    virtual ~SettingsSource() = default;
    virtual std::vector<SettingsTab> Tabs() = 0;
    virtual std::vector<SetRow> Rows(const SettingsTab &tab) = 0; // replayed now
    // Changes the row as the runtime's menu does, with what follows it there. false: refused.
    virtual bool Set(const SettingsTab &tab, const std::string &id, const std::string &value) = 0;
    virtual void ResetAll() = 0;                // every setting back to its default (after the page asked)
    virtual std::string Status() { return {}; } // why the settings could not be saved; empty: they were
    virtual bool InGame() { return false; }     // the game runs: a setting read at start says "after restart"
    virtual bool Capturing() { return false; }  // a binding waits for a key or a button: every press is the runtime's
    virtual bool TabKeys() { return true; }     // LB / RB step through the tabs (false: the host has its own use for them)
    virtual void Embedded(const SettingsTab &, kit::Ui &, const kit::Rect &, bool /*entered*/) {}
    // The shell: this frame's Back was the page's own (from the rows to the list of tabs; a capture's Esc).
    virtual void BackUsed() {}
};

struct SettingsState {
    std::string selected; // the shown tab's key
    std::string reset_tab; // the tab whose reset is being asked
};

// One frame of the page in `r`. ctx.arg picks the tab when the page is entered.
void settings_view(kit::Ui &ui, const ShellCtx &ctx, PageRect r, SettingsSource &src, const SettingsText &text, SettingsState &st);

} // namespace pages
