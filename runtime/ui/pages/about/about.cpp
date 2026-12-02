// pages::about: the version (the port's, and the game's the last setup installed), the licence texts folder and the
// credits' links, as the settings' About rows do in the start screen (ui/launcher/launcher.cpp).
#include <stdio.h>
#include <string.h>

#include <string>

#include "about_view.h"
#include "pages_env.h"

extern "C" {
#include "cfg.h"
#include "platform/platform.h"
extern const char rt_port_version[];
}

namespace pages {

namespace {

AboutView g_view;
std::string g_licences;   // the licenses/ folder beside the program, when it is there

// The game version of the last setup's record: its compile step's key is "<build id> <version> ..." (as setup.cpp).
std::string game_version() {
    char path[PLAT_PATH_MAX * 3];
    snprintf(path, sizeof path, "%s/setup-state.json", cfg_game_dir());
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    if (!data) return "";
    const std::string buf(reinterpret_cast<const char *>(data), size < 16383 ? static_cast<size_t>(size) : 16383);
    free(data);
    const size_t at = buf.find("\"compile\": \"");
    if (at == std::string::npos) return "";
    char version[32] = "";
    sscanf(buf.c_str() + at + 12, "%*s %31[0-9.]", version);
    return version;
}

}  // namespace

void about(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    if (ctx.entered || g_view.version.empty()) {
        g_view.version = rt_port_version;
        g_view.game_version = game_version();
        g_licences = env::exe_dir() + "/licenses";
        g_view.licence_files = plat_dir_exists(g_licences.c_str()) != 0;
    }
    const AboutOut out = about_view(ui, g_view, r);
    if (out.open_licences) plat_open_folder(g_licences.c_str());
    if (out.open_recomp) env::open_url(std::string("https://github.com/") + env::known_repo());
}

}  // namespace pages
