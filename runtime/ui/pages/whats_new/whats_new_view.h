// The "whats_new" page's drawing (whats_new_view.cpp): the releases' notes, newest first, one card each (its version,
// its date or "Not released", "This version" on the one in use), under the update on offer with its highlights. It
// reads a snapshot the glue (whats_new.cpp) refreshes every frame and answers with what the player asked for; it calls
// nothing of the runtime, so a test can fill the snapshot and rasterise it.
#ifndef MKW_UI_WHATS_NEW_VIEW_H
#define MKW_UI_WHATS_NEW_VIEW_H

#include <string>
#include <vector>

#include "kit_doc.h"
#include "pages.h"
#include "ui/launcher/launcher_update.h"
#include "whats_new_notes.h"

namespace pages {

struct WhatsNewView {
    std::string version;                // the version in use
    UpdateState u = {};
    bool setup_running = false;         // no update starts meanwhile (as on the update page)
    std::vector<ReleaseNote> releases;  // MergeReleases's, newest first
    int running = -1;                   // the one in use (RunningRelease), -1 none
    std::string highlights;             // the offered release's (ReleaseHighlights), "" not known yet
    bool loading = false;               // the releases are being asked for and none are known yet
    // the view's own: each release's notes laid out, kept between frames
    std::vector<kit::Doc> docs;
    kit::Doc highlights_doc;
};

struct WhatsNewOut {
    bool update_now = false;   // Update on the release offered: its download starts, the update page shows it
    bool update = false;       // the update page (a download or a setup under way, a release ready)
    bool all = false;          // every release, on the project's web page
};

WhatsNewOut whats_new_view(kit::Ui &ui, WhatsNewView &v, const PageRect &r);

}  // namespace pages

#endif
