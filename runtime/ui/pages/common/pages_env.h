// What the glue files of the smaller core pages (setup.cpp, update.cpp, profiles.cpp, whats_new.cpp, about.cpp,
// tools.cpp) ask the machine: where the program is, which repository its releases are in, a link opened in the browser.
// Header only; the drawing files (*_view.cpp) never include it, so the tests build without the runtime.
#ifndef MKW_UI_PAGES_ENV_H
#define MKW_UI_PAGES_ENV_H

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

extern "C" {
#include "platform/platform.h"
}

namespace pages {
namespace env {

// The folder of the running program (the package's, or build/ in a source checkout).
inline const std::string &exe_dir() {
    static std::string dir;
    if (dir.empty()) {
        char path[PLAT_PATH_MAX * 2] = "";
        if (plat_exe_path(path, sizeof path)) {
            char *cut = plat_last_sep(path);
            if (cut) *cut = 0;
        }
        dir = path;
    }
    return dir;
}

// The GitHub repository the releases are in: MKW_UPDATE_REPO (tests, forks), else the project's (as launcher.cpp repo()).
inline std::string repo() {
    const char *r = getenv("MKW_UPDATE_REPO");
    return r && *r ? r : "adriadam10/mkw-recomp";
}
// Where a new bug report goes, and whose issue bot numbers a known problem: the project's issues.
inline const char *report_repo() { return "adriadam10/mkw-recomp"; }
inline const char *known_repo() { return "adriadam10/mkw-recomp"; }

// plat_open_url, not SDL_OpenURL: from the AppImage the browser starts without the AppImage's libraries
inline void open_url(const std::string &url) { plat_open_url(url.c_str()); }

}  // namespace env
}  // namespace pages

#endif
