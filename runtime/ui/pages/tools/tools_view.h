// The "tools" page's drawing (tools_view.cpp): backing up and opening the saves, the desktop shortcut, the way to the
// update page, the last run's notice and the report a problem buttons. It reads a snapshot the glue (tools.cpp)
// refreshes every frame and answers with what the player asked for; it calls nothing of the runtime, so a test can
// fill the snapshot and rasterise it.
#ifndef MKW_UI_TOOLS_VIEW_H
#define MKW_UI_TOOLS_VIEW_H

#include <string>

#include "pages.h"
#include "ui/launcher/launcher_lastrun.h"
#include "ui/launcher/launcher_tools.h"

namespace pages {

struct ToolsView {
    ToolState job = {};            // the last script's state (launcher_tools.h); backup is job 1
    int backup_job = 1;            // the job id of the backup (the page's own)
    std::string player_name;       // the player whose save is backed up
    bool player_dir = false;       // the player's folder is known
    std::string shortcut_note, report_note;
    std::string version;           // the version in use
    LastRun last = {};             // how the last game ended
    bool setup_tools = true;       // the package's Python is there (the backup needs it)
};

struct ToolsOut {
    bool backup = false, open_saves = false, open_backups = false;
    bool shortcut = false;
    bool updates = false;      // the update page
    bool report = false, open_log = false;
    bool lastrun_open = false, lastrun_dismiss = false;
};

ToolsOut tools_view(kit::Ui &ui, ToolsView &v, const PageRect &r);

}  // namespace pages

#endif
