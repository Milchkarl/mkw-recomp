// What the shell asks of the update page (update.cpp, tools.cpp): an update or an Undo that is in place needs the
// program started again once the start screen's window is gone (launcher_update.h update_relaunch), which only the
// shell can do; and the release the previous run installed is known to whoever runs update_just_installed at start.
#ifndef MKW_UI_UPDATE_HOOKS_H
#define MKW_UI_UPDATE_HOOKS_H

namespace pages {

// True once Restart with it or Undo update has put the files in place and asked the shell to quit: after its window is
// gone, call update_relaunch(exe_dir). Stays true.
bool update_relaunch_requested();
// The tag the previous run installed (update_just_installed's), shown as "Updated to ..." on the update page; "" none.
void update_set_installed(const char *tag);

}  // namespace pages

#endif
