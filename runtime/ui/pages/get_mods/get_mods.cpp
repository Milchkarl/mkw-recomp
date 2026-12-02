// The native Get Mods page (pages.h pages::get_mods): get_mods_view.cpp's page over the runtime's own GameBanana logic:
// tools/mod/gamebanana.py through get_mods_gb.cpp (the same script and cache as the classic tab, ui/launcher/
// mods_browse.cpp, which stays as it is), and an install is the Mods page's own import (ui/launcher/mods.h mods_pick,
// mods_import_start) of the file downloaded into <game>/mods/.downloads, so a mod comes in exactly as one imported by
// hand. The pictures are decoded in get_mods_gb.cpp and handed to the shell's texture service.
//
// GameBanana's 1-Click (--gb-install URL, core/boot/main.c): shell_gb_install keeps the link's mod and file, and the
// page, started by the shell, opens that mod's page and asks about that file. NSFW mods: MKW_GB_MATURE, as the classic
// tab (obfuscate: a rated mod's pictures are blurred; show: nothing is).
#include <cstdio>
#include <cstring>
#include <string>

#include "get_mods_gb.h"
#include "get_mods_view.h"
#include "mods.h"
#include "pages.h"
#include "shell.h"

extern "C" {
#include "cfg.h"
#include "platform/platform.h"
#include "ui_text.h"
int rt_game_present(void); // core/boot/gamelib.h
}

namespace {

using namespace pages;

int g_link_mod, g_link_file; // a 1-Click link, until the page takes it

// text with its one printf argument put in; a translation that lost the argument keeps its words.
std::string Format1(const char *text, const char *arg) {
    char out[900];
    if (strstr(text, "%s")) snprintf(out, sizeof out, text, arg);
    else snprintf(out, sizeof out, "%s", text);
    return out;
}

class RuntimeGetMods final : public GetModsSource {
  public:
    void Enter() override {
        if (stage_ == GbInstall::Done || stage_ == GbInstall::Failed || stage_ == GbInstall::Variants) stage_ = GbInstall::Idle;
    }

    void Poll() override {
        gb::PicturesTick(shell_exe_dir());
        PollInstall();
    }

    std::string Blocked() override { return gb::Available(shell_exe_dir()) ? "" : menu_text(UI_LAUNCH_NO_TOOLS); }

    std::string InstallBlocked() override {
        if (!rt_game_present()) return menu_text(UI_LAUNCH_FILES_MISSING);
        if (!shell_has_tools()) return menu_text(UI_LAUNCH_NO_TOOLS);
        return "";
    }

    void Browse(const std::string &query, GbSort sort, int page) override { gb::Browse(shell_exe_dir(), query, sort, page); }
    GbListing Listing() override { return gb::Listing(); }
    void Open(int mod) override { gb::Open(shell_exe_dir(), mod); }
    GbDetail Detail(int mod) override { return gb::Detail(mod); }

    ImTextureID Picture(const std::string &url, bool blur, float *w, float *h) override { return gb::Picture(url, blur, w, h); }

    bool ShowMature() override { return !strcmp(cfg_value("MKW_GB_MATURE"), "show"); }
    void SetShowMature(bool on) override {
        cfg_set("MKW_GB_MATURE", on ? "show" : "obfuscate");
        cfg_save();
    }
    bool RiskAcked() override {
        const char *ack = cfg_get("MKW_MODS_ACK");
        return ack && !strcmp(ack, "1");
    }
    void AckRisk() override {
        cfg_set("MKW_MODS_ACK", "1");
        cfg_save();
    }

    void Install(int mod, const GbFile &file) override {
        if (stage_ == GbInstall::Downloading || stage_ == GbInstall::Importing) return;
        const std::string why = InstallBlocked();
        if (!why.empty()) {
            stage_ = GbInstall::Failed, message_ = why, file_ = file.name;
            return;
        }
        stage_ = GbInstall::Downloading, file_ = file.name, message_.clear();
        gb::StartDownload(shell_exe_dir(), mod, file.id, file.name);
    }

    GbInstall InstallState() override {
        GbInstall in;
        in.state = stage_, in.file = file_, in.message = message_;
        if (stage_ == GbInstall::Downloading) {
            const gb::Download d = gb::CurrentDownload();
            in.done = d.done, in.size = d.size;
        }
        return in;
    }

    void CancelInstall() override {
        if (stage_ == GbInstall::Downloading) gb::CancelDownload();
        else if (stage_ == GbInstall::Importing) mods_cancel();
        stage_ = GbInstall::Idle;
        gb::ClearDownload();
    }

    void ClearInstall() override { stage_ = GbInstall::Idle; }

    bool TakeLink(int *mod, int *file) override {
        if (!g_link_mod) return false;
        *mod = g_link_mod, *file = g_link_file;
        g_link_mod = g_link_file = 0;
        return true;
    }

    void OpenUrl(const std::string &url) override {
        if (url.rfind("https://gamebanana.com/", 0) == 0) plat_open_url(url.c_str()); // only the site the mod is from
    }

    void BackUsed() override { shell_back_used(); }
    void Hints(const std::vector<kit::Hint> &hints) override { shell_hints(hints); }

  private:
    // The download's end hands the file to the import; the import's end is the install's.
    void PollInstall() {
        if (stage_ == GbInstall::Downloading) {
            const gb::Download d = gb::CurrentDownload();
            if (d.state == gb::Download::Finished) {
                gb::ClearDownload();
                mods_pick(d.path.c_str(), 1);
                mods_name_buf()[0] = 0;
                mods_import_start(shell_exe_dir());
                stage_ = GbInstall::Importing;
            } else if (d.state == gb::Download::Failed) {
                gb::ClearDownload();
                stage_ = GbInstall::Failed, message_ = Format1(menu_text(UI_GB_ERROR), d.error.c_str());
            }
        }
        if (stage_ == GbInstall::Importing) {
            mods_poll();
            const ::ModsState ms = mods_state();
            if (ms.running) return;
            if (ms.finished > 0) {
                stage_ = GbInstall::Done, message_ = Format1(menu_text(UI_MOD_IMPORTED), ms.done);
                shell_mods_changed(); // the import turns its mod on
            } else if (ms.finished < 0 && !strcmp(ms.code, "variants")) {
                stage_ = GbInstall::Variants; // the Mods page shows the archive's mods to pick from
            } else if (ms.finished < 0) {
                stage_ = !strcmp(ms.code, "stopped") ? GbInstall::Idle : GbInstall::Failed;
                message_ = ms.error[0] ? ms.error : ms.code;
            }
        }
    }

    GbInstall::State stage_ = GbInstall::Idle;
    std::string file_, message_;
};

} // namespace

extern "C" int shell_gb_install(const char *url) {
    int mod = 0, file = 0;
    if (!url || !pages::GbParseLink(url, &mod, &file)) return 0;
    g_link_mod = mod, g_link_file = file;
    return 1;
}

void pages::get_mods(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    static RuntimeGetMods source;
    static GetModsState state;
    static GetModsText text;
    static std::string text_lang = "?";
    if (text_lang != menu_lang()) {
        text_lang = menu_lang();
        text.search = menu_text(UI_GB_SEARCH);
        text.sort = menu_text(UI_GB_SORT);
        text.sort_downloads = menu_text(UI_GB_SORT_DOWNLOADS);
        text.sort_new = menu_text(UI_GB_SORT_NEW);
        text.sort_likes = menu_text(UI_GB_SORT_LIKES);
        text.all = menu_text(UI_MODS_FILTER_ALL);
        text.loading = menu_text(UI_GB_LOADING);
        text.none = menu_text(UI_GB_NONE);
        text.by = menu_text(UI_GB_BY);
        text.license = menu_text(UI_GB_LICENSE);
        text.rated = menu_text(UI_GB_RATED);
        text.open = menu_text(UI_GB_OPEN);
        text.install = menu_text(UI_GB_INSTALL);
        text.confirm = menu_text(UI_GB_CONFIRM);
        text.unsafe = menu_text(UI_GB_UNSAFE);
        text.page = menu_text(UI_GB_PAGE);
        text.error = menu_text(UI_GB_ERROR);
        text.retry = menu_text(UI_LAUNCH_RETRY);
        text.mature = menu_text(UI_GB_MATURE);
        text.mature_blur = menu_text(UI_GB_MATURE_OBFUSCATE);
        text.mature_show = menu_text(UI_GB_MATURE_SHOW);
        text.blurred = menu_text(UI_GB_BLURRED);
        text.note = menu_text(UI_GB_NOTE);
        text.files = menu_text(UI_GB_FILES);
        text.description = menu_text(UI_GB_DESCRIPTION);
        text.prev = menu_text(UI_GB_PREV);
        text.next = menu_text(UI_GB_NEXT);
        text.downloading = menu_text(UI_GB_DOWNLOADING);
        text.installing = menu_text(UI_GB_INSTALLING);
        text.installed = menu_text(UI_GB_INSTALLED);
        text.failed = menu_text(UI_GB_FAILED);
        text.risk = menu_text(UI_MOD_RISK);
        text.risk_ack = menu_text(UI_MOD_RISK_ACK);
        text.cancel = menu_text(UI_LAUNCH_CANCEL);
        text.back = menu_text(UI_LAUNCH_BACK);
        text.close = menu_text(UI_LAUNCH_LASTRUN_DISMISS);
        text.ok = menu_text(UI_MOD_OK);
        text.hint_page_prev = menu_text(UI_GB_PREV);
        text.hint_page_next = menu_text(UI_GB_NEXT);
        text.variants = menu_text(UI_MOD_VARIANTS);
    }
    get_mods_view(ui, ctx, r, source, text, state);
}
