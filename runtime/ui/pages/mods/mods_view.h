// The Mods page's drawing (mods_view.cpp): the launcher's Mods page over a source of mods. The page (mods.cpp) gives
// it the runtime's mods logic (ui/launcher/mods.h); the tests (tests/ui/pages) give it a fake one, so nothing here
// knows cfg, the plugins, a window or a file dialog.
#pragma once

#include <string>
#include <vector>

#include "explorer.h"
#include "mods_meta.h"
#include "pages.h"

namespace pages {

struct ModItem {
    std::string name;   // its folder: what every call takes
    std::string title;
    std::string detail; // one line of what it ships ("12 game files  -  code: 2 switches")
    std::vector<std::string> warnings; // what the player should know before turning it on
    bool enabled = false;
    bool can_toggle = true;
    bool code = false;       // native code or a change of the game's code: the "Code" mark
    bool has_update = false; // a newer file is known: the Update button and the Updates filter
    std::string options_page; // the page id its Options button opens ("mod:<folder>/options"); "": see legacy_options
    bool legacy_options = false; // an options page of the older kind (MkwPage): drawn by the source, inside this page
    std::string folder;          // where it is on the disk: its Contents button shows it in the file explorer
    int files = -1;              // how many files it has there (below 0: not counted)
    ModMeta gb;                  // what GameBanana said of it when it was installed from there
    // a theme of the native UI (theme.ini or theme.yaml, shell_themes.h): on means it is the theme in use, at once,
    // and nothing waits for the game; its colours in the icon's place
    bool theme = false, theme_dark = false;
    uint32_t swatch[3] = {};
};

struct ModsImport {
    enum State : uint8_t {
        Idle,     // nothing picked: the import buttons
        Picked,   // a zip or a folder is picked: its name, the risk, Import
        Running,
        Done,     // message: what was imported
        Failed,   // message: why
        Variants, // the archive holds several mods: pick one of `variants`
    } state = Idle;
    std::string path;
    std::string message;
    std::vector<std::string> variants;
    std::string blocked; // why nothing can be imported here (no game files, no tools); "": it can
    bool risk_acked = false;
};

struct ModsConflict {
    std::string archive, inner;
    std::vector<std::string> choices; // the mods, then the original file when there is one
    int winner = -1;
    bool resolved = false;
};

// The words of the page (the page takes them from the runtime's catalog). %s: the mod's title.
struct ModsText {
    std::string installed = "Installed", all = "All", on = "On", off = "Off", updates = "Updates";
    std::string get_mods = "Get Mods"; // the button to GameBanana's page
    std::string update = "Update", options = "Options", code = "Code";
    std::string empty = "No mods yet: import a zip or a folder below", filter_none = "No mods here.";
    std::string restart = "Changes count the next time the game starts.";
    std::string theme = "Theme", theme_now = "Turned on, it is the interface's theme, at once.";
    std::string import_zip = "Import zip...", import_folder = "Import folder...", import_go = "Import", name = "Name";
    std::string cancel = "Cancel", back = "Back", ok = "OK";
    std::string risk, risk_ack = "I understand";
    std::string variants = "This archive holds several mods: pick the one to import";
    std::string merging = "Merging mods...", resolve = "Resolve conflicts", conflicts;
    std::string enabled = "Turned On", about = "About This Mod", contents = "Contents";
    std::string remove = "Delete", remove_ask = "Delete %s?";
    std::string hint_toggle = "On / Off", all_off = "Turn All Off", all_on = "Turn All Back On";
    std::string no_options = "This mod has no options";
    std::string files = "%d files", files_1 = "1 file";
    std::string by = "by %s", license = "License: %s", open_page = "Open its GameBanana page", description = "Description";
    std::string version = "Version", category = "Category", installed_file = "Installed file", installed_on = "Installed on";
    std::string likes = "Likes", downloads = "Downloads", views = "Views";
    std::string note_zip = "A mod archive: a .zip, .rar or .7z file.";
    std::string note_folder = "A mod's folder: the one with romfs, exefs or plugin inside.";
    std::string note_content = "This mod's files, as they are on your disk.";
    ExplorerText explorer;
};

class ModsSource {
  public:
    virtual ~ModsSource() = default;
    virtual void Enter() {} // the page came on screen: scan again
    virtual void Poll() {}  // every frame: what an import or a merge left
    virtual std::vector<ModItem> Mods() = 0;
    virtual void Toggle(const std::string &name, bool on) = 0;
    virtual void Remove(const std::string &name) = 0;
    virtual void Update(const std::string & /*name*/) {}

    virtual ModsImport Import() { return {}; }
    virtual void Pick(bool /*zip*/) {} // asks for a zip or a folder (the system's dialog; without Files())
    // The disk the page's file explorer shows (the import's pick, a mod's Contents); NULL: none, the page calls Pick.
    virtual FileSource *Files() { return nullptr; }
    virtual void Picked(const std::string & /*path*/, bool /*zip*/) {} // what the explorer picked to import
    // A mod's picture from GameBanana (ModMeta.thumb): its texture, 0 until it is on the screen's side.
    virtual ImTextureID Picture(const ModItem &, float * /*w*/, float * /*h*/) { return 0; }
    virtual void OpenUrl(const std::string &) {}
    virtual void SetImportName(const std::string &) {}
    virtual void AckRisk() {}
    virtual void StartImport() {}
    virtual void ImportVariant(const std::string &) {}
    virtual void CancelImport() {} // a running one
    virtual void ClearImport() {}  // the pick or the result: back to the buttons

    virtual bool Merging() { return false; }
    virtual std::vector<ModsConflict> Conflicts() { return {}; }
    virtual void SetWinner(const ModsConflict &, int /*choice*/) {}
    virtual void KeepWinners() {} // every conflict's shown winner becomes the player's pick

    // An options page of the older kind in `area`, one frame; `opened`: its first.
    virtual void LegacyOptions(const ModItem &, kit::Ui &, const kit::Rect & /*area*/, bool /*opened*/) {}
    // The shell: this frame's Back was the page's own; the page's hints.
    virtual void BackUsed() {}
    virtual void Hints(const std::vector<kit::Hint> &) {}
};

enum class ModsFilter : uint8_t { All, On, Off, Updates };

struct ModsPageState {
    ModsFilter filter = ModsFilter::All;
    std::string drawer;  // the mod whose details are open
    std::string legacy;  // the mod whose older options page is open
    bool legacy_opened = false;
    std::string removing; // the mod the delete question is about
    std::string import_name;
    std::vector<std::string> turned_off; // what "Turn All Off" turned off, in order: "Turn All Back On" brings them back
    std::string conflict_archive, conflict_inner; // the conflict being asked
    ExplorerState explorer;    // the file explorer (an import's pick, a mod's files)
    int explorer_for = 0;      // what it was opened for: 1 a zip, 2 a folder, 3 a mod's files
};

// The mods a filter shows, as indexes into `mods`. Updates never lists a mod without one.
std::vector<int> ModsFiltered(const std::vector<ModItem> &mods, ModsFilter filter);
// The filters worth a chip: none without mods, Updates only when a mod has one. A filter that went away falls back
// to All (`filter` is corrected).
std::vector<ModsFilter> ModsFilters(const std::vector<ModItem> &mods, ModsFilter *filter);

// One frame of the page in `r`. ctx.arg names a mod whose details open when the page is entered.
void mods_view(kit::Ui &ui, const ShellCtx &ctx, PageRect r, ModsSource &src, const ModsText &text, ModsPageState &st);

} // namespace pages
