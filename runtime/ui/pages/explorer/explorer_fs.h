// The file explorer's machine side (explorer_fs.cpp): the places, the listings and the system's file manager of this
// computer through runtime/platform (plat_dir_list, plat_volumes, plat_open_folder) and SDL's user folders, and the
// explorer's words in the menu language. The pages that pick or show files (mods.cpp, setup.cpp) draw explorer.h's
// view over this source.
#pragma once

#include "explorer.h"

namespace pages {

// This computer's disk. One for the program: it keeps nothing between calls.
FileSource &machine_files();
// The explorer's words from the runtime's catalog, in the menu language as it is now.
const ExplorerText &explorer_text();

} // namespace pages
