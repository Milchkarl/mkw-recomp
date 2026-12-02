// The file explorer's machine side (explorer_fs.h). The places are found as MKWMP's picker finds them
// (launcher/src/Mkwmp.Core/Files/FileBrowser.cs Places, commit 77bbef6, released under MIT in this repo by its author):
// the player's own folders, Steam's libraries (from Steam's libraryfolders.vdf), then the drives, cards and mounts
// (plat_volumes); only what is there now.
#include "explorer_fs.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
#include "platform/platform.h"
#include "ui_text.h"
}

namespace pages {
namespace {

enum { kMaxEntries = 20000 };

bool IsDir(const std::string &path) { return !path.empty() && plat_dir_exists(path.c_str()); }

std::string NoEndSep(std::string p) {
    while (p.size() > 1 && (p.back() == '/' || p.back() == '\\') && !(p.size() == 3 && p[1] == ':')) p.pop_back();
    return p;
}

std::string UserFolder(SDL_Folder which) {
    const char *f = SDL_GetUserFolder(which);
    return f && *f ? NoEndSep(f) : "";
}

// The "path" values of a libraryfolders.vdf (their \\ undone).
std::vector<std::string> VdfPaths(const std::string &vdf) {
    std::vector<std::string> out;
    size_t at = 0;
    while ((at = vdf.find("\"path\"", at)) != std::string::npos && out.size() < 32) {
        at += 6;
        const size_t q = vdf.find('"', at);
        if (q == std::string::npos) break;
        std::string v;
        size_t i = q + 1;
        for (; i < vdf.size() && vdf[i] != '"'; ++i) {
            if (vdf[i] == '\\' && i + 1 < vdf.size()) ++i;
            v += vdf[i];
        }
        out.push_back(v);
        at = i;
    }
    return out;
}

// Steam's libraries: each one's steamapps/common, from the libraryfolders.vdf of every Steam install found.
std::vector<std::string> SteamLibraries(const std::string &home) {
    std::vector<std::string> installs;
#ifdef _WIN32
    (void)home; // Steam's own folder, not the user's, on Windows
    char pf[1024];
    if (plat_getenv("ProgramFiles(x86)", pf, sizeof pf)) installs.push_back(std::string(pf) + "\\Steam");
    if (plat_getenv("ProgramFiles", pf, sizeof pf)) installs.push_back(std::string(pf) + "\\Steam");
#else
    if (!home.empty()) {
        installs.push_back(home + "/.local/share/Steam");
        installs.push_back(home + "/.steam/steam");
        installs.push_back(home + "/.var/app/com.valvesoftware.Steam/.local/share/Steam");
    }
#endif
    std::vector<std::string> out;
    for (const std::string &install : installs) {
        uint64_t size = 0;
        const std::string vdf_path = install + "/steamapps/libraryfolders.vdf";
        uint8_t *data = plat_file_read(vdf_path.c_str(), &size);
        std::vector<std::string> libs;
        if (data && size < 1000000) libs = VdfPaths(std::string(reinterpret_cast<const char *>(data), static_cast<size_t>(size)));
        free(data);
        if (libs.empty()) libs.push_back(install);
        for (const std::string &lib : libs) {
#ifdef _WIN32
            const std::string common = lib + "\\steamapps\\common";
#else
            const std::string common = lib + "/steamapps/common";
#endif
            if (!IsDir(common)) continue;
            bool seen = false;
            for (const std::string &o : out) seen = seen || PathUnder(o, common);
            if (!seen) out.push_back(common);
        }
    }
    return out;
}

class MachineFiles final : public FileSource {
  public:
    std::vector<FsPlace> Places() override {
        std::vector<FsPlace> out;
        auto add = [&](PlaceKind kind, const std::string &path, const std::string &name = "", long long free_bytes = -1) {
            if (!IsDir(path)) return;
            for (const FsPlace &p : out)
                if (PathUnder(p.path, path) && PathUnder(path, p.path)) return;
            FsPlace p;
            p.kind = kind, p.path = path, p.name = name, p.free = free_bytes;
            out.push_back(std::move(p));
        };
        const std::string home = UserFolder(SDL_FOLDER_HOME);
        add(PlaceKind::Home, home);
        add(PlaceKind::Downloads, UserFolder(SDL_FOLDER_DOWNLOADS));
        add(PlaceKind::Desktop, UserFolder(SDL_FOLDER_DESKTOP));
        add(PlaceKind::Documents, UserFolder(SDL_FOLDER_DOCUMENTS));
        for (const std::string &lib : SteamLibraries(home)) add(PlaceKind::Steam, lib);
        PlatVolume vols[48];
        const int n = plat_volumes(vols, 48);
        for (int i = 0; i < n; ++i) {
            const PlatVolume &v = vols[i];
            const PlaceKind kind = v.kind == PLAT_VOL_REMOVABLE ? PlaceKind::Removable
                                   : v.kind == PLAT_VOL_NETWORK ? PlaceKind::Network
                                   : v.kind == PLAT_VOL_MOUNT   ? PlaceKind::Mount
                                   : v.kind == PLAT_VOL_ROOT    ? PlaceKind::Root
                                                                : PlaceKind::Drive;
            if (kind == PlaceKind::Network) { // never asked whether it is there: a server that is gone answers late
                FsPlace p;
                p.kind = kind, p.path = v.root;
                out.push_back(std::move(p));
                continue;
            }
            add(kind, v.root, v.label, v.free_bytes);
        }
        return out;
    }

    FsListing List(const std::string &folder) override {
        FsListing l;
        l.path = folder;
        struct Ctx {
            FsListing *l;
            const std::string *folder;
        } ctx{&l, &folder};
        const int r = plat_dir_list(
            folder.c_str(),
            [](const PlatDirEntry *e, void *p) {
                Ctx &c = *static_cast<Ctx *>(p);
                if (c.l->entries.size() >= kMaxEntries) {
                    c.l->truncated = true;
                    return 0;
                }
                FsEntry x;
                x.name = e->name, x.path = PathJoin(*c.folder, e->name);
                x.folder = e->dir != 0, x.link = e->link != 0, x.hidden = e->hidden != 0;
                x.size = static_cast<long long>(e->size), x.mtime = e->mtime;
                c.l->entries.push_back(std::move(x));
                return 1;
            },
            &ctx);
        if (r == PLAT_DIR_MISSING) l.problem = FsListing::Missing;
        else if (r == PLAT_DIR_DENIED) l.problem = FsListing::Denied;
        else if (r != PLAT_DIR_OK) l.problem = FsListing::Unreadable;
        return l;
    }

    int Kind(const std::string &path) override {
        if (plat_dir_exists(path.c_str())) return 1;
        return plat_file_exists(path.c_str()) ? 0 : -1;
    }

    // Steam's Gaming Mode (gamescope's session) has no desktop and no file manager to show; a Windows build under
    // Proton sees the same variable.
    bool CanOpenExternally() override {
        const char *gs = getenv("GAMESCOPE_WAYLAND_DISPLAY");
        return !(gs && *gs);
    }

    void OpenExternally(const std::string &folder) override { plat_open_folder(folder.c_str()); }
};

} // namespace

FileSource &machine_files() {
    static MachineFiles files;
    return files;
}

const ExplorerText &explorer_text() {
    static ExplorerText t;
    static std::string lang = "?";
    if (lang == menu_lang()) return t;
    lang = menu_lang();
    t.up = menu_text(UI_EXPL_UP);
    t.go = menu_text(UI_EXPL_GO);
    t.path_title = menu_text(UI_EXPL_PATH_TITLE);
    t.places = menu_text(UI_EXPL_PLACES);
    t.name = menu_text(UI_EXPL_COL_NAME);
    t.modified = menu_text(UI_EXPL_COL_MODIFIED);
    t.size = menu_text(UI_EXPL_COL_SIZE);
    t.use_folder = menu_text(UI_BROWSE_USE);
    t.open_system = menu_text(UI_EXPL_OPEN_SYSTEM);
    t.close = menu_text(UI_LAUNCH_LASTRUN_DISMISS);
    t.empty = menu_text(UI_BROWSE_EMPTY);
    t.empty_folder = menu_text(UI_EXPL_EMPTY_FOLDER);
    t.empty_hidden = menu_text(UI_EXPL_EMPTY_HIDDEN);
    t.denied = menu_text(UI_EXPL_DENIED);
    t.missing = menu_text(UI_EXPL_MISSING);
    t.unreadable = menu_text(UI_BROWSE_UNREADABLE);
    t.not_found = menu_text(UI_EXPL_NOT_FOUND);
    t.truncated = menu_text(UI_EXPL_TRUNCATED);
    t.folder_only = menu_text(UI_EXPL_FOLDER_ONLY);
    t.home = menu_text(UI_EXPL_HOME);
    t.downloads = menu_text(UI_EXPL_DOWNLOADS);
    t.desktop = menu_text(UI_EXPL_DESKTOP);
    t.documents = menu_text(UI_EXPL_DOCUMENTS);
    t.steam = menu_text(UI_EXPL_STEAM);
    t.root = menu_text(UI_EXPL_ROOT);
    t.computer = menu_text(UI_EXPL_COMPUTER);
    t.drive = menu_text(UI_EXPL_DRIVE);
    t.removable = menu_text(UI_EXPL_REMOVABLE);
    t.network = menu_text(UI_EXPL_NETWORK);
    t.free = menu_text(UI_EXPL_FREE);
    t.hint_places = menu_text(UI_EXPL_HINT_PLACES);
    t.hint_list = menu_text(UI_EXPL_HINT_LIST);
    t.hint_all = menu_text(UI_EXPL_HINT_ALL);
    t.hint_fewer = menu_text(UI_EXPL_HINT_FEWER);
    t.hint_use = menu_text(UI_EXPL_HINT_USE);
    t.hint_system = menu_text(UI_EXPL_HINT_SYSTEM);
    return t;
}

} // namespace pages
