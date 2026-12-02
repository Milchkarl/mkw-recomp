// The "setup" page's drawing (setup_view.cpp): the game files, first run and "set up again". It reads a snapshot of
// the setup's state the glue (setup.cpp) refreshes every frame and answers with what the player asked for; it calls
// nothing of the runtime, so a test can fill the snapshot and rasterise it.
#ifndef MKW_UI_SETUP_VIEW_H
#define MKW_UI_SETUP_VIEW_H

#include <stddef.h>

#include <string>
#include <vector>

#include "pages.h"
#include "ui/launcher/launcher_finddumps.h"
#include "ui/launcher/launcher_setup.h"

namespace pages {

struct SetupView {
    // what the player chose (kept by the page between frames)
    std::string source;          // the copy: a folder, or a .nup / .nx file
    bool link_romfs = false;     // 0 copy the RomFS into the game folder, 1 use it where it is
    bool expanded = false;       // "Set up again" opened (a set up game only)
    // the snapshot
    bool tools = true;           // the setup's tools are there (setup_available)
    bool ready = false;          // the game files are set up (rt_game_present)
    bool picking = false;        // a file dialog is up
    std::string gone;            // set up, but the files are no longer at this path
    std::string game_version, port, setup_source, setup_mode;   // the last setup's record
    std::string game_dir;
    bool game_dir_env = false, game_dir_invalid = false, save_failed = false;
    SetupState st = {};
    std::vector<FoundDump> found;
    bool searching = false;
};

struct SetupOut {
    bool pick_folder = false, pick_file = false;
    bool start = false;      // Set up / Set up again / Try again
    bool cancel = false;
    bool open_folder = false, open_log = false;
    bool finish = false;     // Done, after a setup that finished
};

SetupOut setup_view(kit::Ui &ui, SetupView &v, const PageRect &r);
// Why a setup failed, in the menu language: prepare.py's error code picks the text, its detail goes in as it is.
std::string setup_error_text(const SetupState &st);
// The state line: ready (with the version), not set up, or the files are gone.
std::string setup_state_text(const SetupView &v);
// The name of one of prepare.py's steps (0..SETUP_STEPS - 1) in the menu language; "" outside them.
std::string setup_step_name(int step);

}  // namespace pages

#endif
