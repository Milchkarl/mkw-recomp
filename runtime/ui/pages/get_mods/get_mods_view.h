// The Get Mods page's drawing (get_mods_view.cpp): GameBanana's Mario Kart World mods as a grid of cards over a source
// of mods. The page (get_mods.cpp) gives it the runtime's GameBanana job (get_mods_gb.cpp); the tests (tests/ui/pages)
// give it a fake one, so nothing here knows cfg, a process, the mods' import, a window or a texture upload.
#pragma once

#include <string>
#include <vector>

#include "get_mods_parse.h"
#include "pages.h"

namespace pages {

// What an install is doing: the file downloaded, then handed to the Mods page's import.
struct GbInstall {
    enum State : uint8_t {
        Idle,
        Downloading,
        Importing,
        Done,     // message: what was imported
        Failed,   // message: why
        Variants, // the archive holds several mods: the Mods page asks which
    } state = Idle;
    std::string file, message;
    long long done = 0, size = 0;
};

// The words of the page (the page takes them from the runtime's catalog). %s / %d: as the catalog's texts.
struct GetModsText {
    std::string search = "Search", sort = "Sort By", sort_downloads = "Most downloaded", sort_new = "Newest", sort_likes = "Most liked";
    std::string all = "All", loading = "Loading...", none = "No mods found";
    std::string by = "by %s", license = "License: %s", rated = "Content rating: %s", open = "Open its GameBanana page";
    std::string install = "Install %s", confirm = "Download %s by %s from GameBanana and install it?";
    std::string unsafe = "Not offered: GameBanana's virus scan has not marked this file clean";
    std::string page = "Page %d of %d", error = "GameBanana did not answer: %s", retry = "Try again";
    std::string mature = "NSFW mods", mature_blur = "Obfuscate", mature_show = "Show";
    std::string blurred = "The pictures are blurred: GameBanana marks this mod as mature.";
    std::string note = "Mods are made by their authors and downloaded from GameBanana when you install them. This project is not affiliated with GameBanana or the mods' authors, and does not host, review or endorse mods. Each mod has its own license.";
    std::string files = "Files", description = "Description", prev = "Previous", next = "Next";
    std::string downloading = "Downloading", installing = "Installing the Mod", installed = "Mod installed", failed = "The mod was not installed";
    std::string risk, risk_ack = "I understand", cancel = "Cancel", back = "Back", close = "Close", ok = "OK";
    std::string hint_page_prev = "Previous", hint_page_next = "Next", variants = "This archive holds several mods: pick the one to import";
    std::string blocked_title = "Get Mods";
};

class GetModsSource {
  public:
    virtual ~GetModsSource() = default;
    virtual void Enter() {} // the page came on screen
    virtual void Poll() {}  // every frame: what a job left
    // Why nothing can be listed here (no setup tools: the network job is a script); "": it can.
    virtual std::string Blocked() { return ""; }
    // Why nothing can be installed (no game files); "": it can.
    virtual std::string InstallBlocked() { return ""; }

    // The list: asked for again whenever the query, the order or the page differ from the last ask.
    virtual void Browse(const std::string &query, GbSort sort, int page) = 0;
    virtual GbListing Listing() = 0;
    // A mod's page: asked for, then read each frame (a page seen before comes at once).
    virtual void Open(int mod) = 0;
    virtual GbDetail Detail(int mod) = 0;
    // A preview picture: its texture (0 until it is on the screen's side), asked for; blur: never sharp.
    virtual ImTextureID Picture(const std::string &url, bool blur, float *w, float *h) {
        (void)url, (void)blur, (void)w, (void)h;
        return 0;
    }

    // NSFW mods (MKW_GB_MATURE): shown, or blurred.
    virtual bool ShowMature() { return false; }
    virtual void SetShowMature(bool) {}
    virtual bool RiskAcked() { return true; }
    virtual void AckRisk() {}

    virtual void Install(int /*mod*/, const GbFile & /*file*/) {}
    virtual GbInstall InstallState() { return {}; }
    virtual void CancelInstall() {}
    virtual void ClearInstall() {} // the result is read: back to idle

    // The 1-Click link the program was started with: its mod and file, once (0 mod: none).
    virtual bool TakeLink(int *mod, int *file) {
        (void)mod, (void)file;
        return false;
    }
    virtual void OpenUrl(const std::string &) {}
    // The shell: this frame's Back was the page's own; the page's hints.
    virtual void BackUsed() {}
    virtual void Hints(const std::vector<kit::Hint> &) {}
};

struct GetModsState {
    std::string query;        // what the search asks (the field's text)
    GbSort sort = GbSort::Downloads;
    int page = 1;
    std::string category;     // "": every category of this page
    bool asked = false;       // the list for (asked_*) was asked of the source
    std::string asked_query;
    GbSort asked_sort = GbSort::Downloads;
    int asked_page = 0;
    int drawer = 0;           // the mod whose page is open
    int opened = 0;           // the mod whose page was asked of the source
    bool focus_first = false; // a new page of cards: the focus goes to the first
    int viewer = -1;          // the screenshot enlarged
    int link_file = 0;        // a 1-Click link's file, asked once its page is there
    int confirm_mod = 0, confirm_file = 0; // the install question
    bool installing = false;  // the download and the import, behind the progress card
    std::string last_toast;
};

// The cards a category shows (all of them for ""), as indexes into `cards`.
std::vector<int> GbFiltered(const std::vector<GbCard> &cards, const std::string &category);

// One frame of the page in `r`. ctx.arg ("get_mods/<mod id>") opens that mod's page when the page is entered.
void get_mods_view(kit::Ui &ui, const ShellCtx &ctx, PageRect r, GetModsSource &src, const GetModsText &text, GetModsState &st);

} // namespace pages
