// The "about" page's drawing (about_view.cpp): what the program is, its version, the licences of what it is made of and
// who made what. Static text, a snapshot of two facts from the glue (about.cpp); a test can fill it and rasterise it.
#ifndef MKW_UI_ABOUT_VIEW_H
#define MKW_UI_ABOUT_VIEW_H

#include <string>

#include "pages.h"

namespace pages {

struct AboutView {
    std::string version;        // the port's version (rt_port_version)
    std::string game_version;   // the game version the last setup installed; "" none yet
    bool licence_files = false; // the program's licenses/ folder is beside it
};

struct AboutOut {
    bool open_licences = false;   // open the folder with the licence texts
    bool open_recomp = false;     // the mkw-recomp repository
};

AboutOut about_view(kit::Ui &ui, AboutView &v, const PageRect &r);

}  // namespace pages

#endif
