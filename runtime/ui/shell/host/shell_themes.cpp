// The mods' themes for the native UI (shell_themes.h): found in the game folder's mods, read with the kit's parser.
#include "shell_themes.h"

#include <cstdlib>
#include <cstring>
#include <set>

extern "C" {
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
}

namespace shell {

namespace {

constexpr uint64_t kMaxBytes = 64 * 1024; // a theme is a few lines; anything larger is not one
constexpr const char *kPrefix = "mod:";

std::string ModsDir() { return std::string(cfg_game_dir()) + "/mods"; }

// Its text, or empty when the file is missing or too large.
std::string ReadSmall(const std::string &path) {
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path.c_str(), &size);
    std::string out;
    if (data && size <= kMaxBytes) out.assign(reinterpret_cast<const char *>(data), size);
    free(data);
    return out;
}

// The folder's theme: theme.ini first, then theme.yaml. false: none, or nothing usable in it.
bool ReadFolder(const std::string &folder, kit::ThemeFile *out, std::string *file) {
    const std::string dir = ModsDir() + "/" + folder;
    std::string text = ReadSmall(dir + "/theme.ini");
    bool ok = false;
    if (!text.empty()) *file = "theme.ini", ok = kit::ParseThemeIni(text, out);
    else if (!(text = ReadSmall(dir + "/theme.yaml")).empty()) *file = "theme.yaml", ok = kit::ParseBase16(text, out);
    else return false;
    if (out->name.empty()) out->name = folder;
    return ok;
}

int Folder(const PlatDirEntry *e, void *ctx) {
    if (e->dir && e->name[0] != '.') static_cast<std::vector<std::string> *>(ctx)->push_back(e->name);
    return 1;
}

} // namespace

const std::vector<ThemeChoice> &ModThemes() {
    static std::vector<ThemeChoice> list;
    static uint64_t at = 0;
    const uint64_t now = plat_now_ns();
    if (at && now - at < 2000000000ull) return list;
    at = now;
    list.clear();
    std::vector<std::string> folders;
    plat_dir_list(ModsDir().c_str(), Folder, &folders);
    for (const std::string &folder : folders) {
        kit::ThemeFile f;
        std::string file;
        if (ReadFolder(folder, &f, &file)) list.push_back({kPrefix + folder, f.name});
    }
    return list;
}

bool LoadModTheme(const std::string &value, kit::ThemeFile *out) {
    static std::set<std::string> told; // a broken theme's warnings once, not at every settings change
    const bool tell = told.insert(value).second;
    const std::string folder = value.substr(std::strlen(kPrefix));
    std::string file;
    if (value.rfind(kPrefix, 0) != 0 || folder.empty() || folder.find_first_of("/\\") != std::string::npos ||
        folder == "..") {
        if (tell) rt_log("ui: theme %s: not a mod's folder", value.c_str());
        return false;
    }
    const bool ok = ReadFolder(folder, out, &file);
    if (tell) {
        for (const std::string &w : out->warnings) rt_log("ui: theme %s (%s): %s", folder.c_str(), file.c_str(), w.c_str());
        if (!ok) rt_log("ui: theme %s: no theme.ini or theme.yaml with a colour or a shape in it: the built-in theme", folder.c_str());
    }
    return ok;
}

} // namespace shell
