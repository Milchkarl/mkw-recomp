// The "update" page's drawing (update_view.cpp): the runtime's update, as the start screen offers it. It reads a
// snapshot of launcher_update.h's state the glue (update.cpp) refreshes every frame and answers with what the player
// asked for; it calls nothing of the runtime, so a test can fill the snapshot and rasterise it.
#ifndef MKW_UI_UPDATE_VIEW_H
#define MKW_UI_UPDATE_VIEW_H

#include <string>

#include "pages.h"
#include "ui/launcher/launcher_update.h"

namespace pages {

struct UpdateView {
    UpdateState u = {};
    std::string version;       // the version in use (rt_port_version)
    bool managed = false;      // another program owns updates (RecompLauncher): no check from here
    bool setup_running = false;
    std::string previous;      // the tag the last update replaced, kept for Undo; "" none
    std::string undo_error;    // why the last Undo did not start
    std::string just_updated;  // the release the previous run installed; "" none
};

struct UpdateOut {
    bool fetch = false;        // Update / Try again
    bool check = false;        // Check now
    bool restart = false;      // Restart with it
    bool notes = false;        // the offered release's notes (opened in the browser)
    bool whats_new = false;    // the What's new page
    bool undo = false;         // Undo update, confirmed
};

UpdateOut update_view(kit::Ui &ui, UpdateView &v, const PageRect &r);

}  // namespace pages

#endif
