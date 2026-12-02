// The native UI's file explorer (explorer.cpp): a drawer from the right over the dimmed page, with the quick places at
// the left (home, Downloads, Desktop, Documents, the cards and drives with their free space, Steam's libraries), the
// path (Up, a box to type one with the on-screen keyboard, Go, and its steps), the open folder's list (folders first,
// then files, with their date and size), and under it what is asked for, "Open in file manager" and "Use this folder".
// Three modes: browse a folder and what is under it (a mod's files: nothing above it, no places), pick a file (by its
// extensions), pick a folder. Controller first: A opens or picks, B goes back the way the player came and then closes,
// X uses the open folder, Y shows every file, LB / RB jump to the places and to the list, Start opens the folder in the
// system's file manager.
//
// Drawn from a FileSource, so the tests give it a fake disk; explorer_fs.h is the machine's. Nothing here knows a
// window, SDL or the runtime.
//
// Ported from MKWMP (github.com/anarqz/mkwmp, launcher/src/Mkwmp.App/Views/PickerSidebar.xaml,
// ViewModels/PickerViewModel.cs and launcher/src/Mkwmp.Core/Files/FileBrowser.cs, commit 77bbef6), released under MIT
// in this repo by its author. Changed here: the listing is the source's, made when a folder opens (not off the
// window's thread), Wine's Z:\ paths are not translated, and the browse mode is new.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pages.h"

namespace pages {

// A line of a folder's listing.
struct FsEntry {
    std::string name, path;
    bool folder = false, link = false, hidden = false;
    long long size = -1;  // a file's bytes
    long long mtime = 0;  // the last write, seconds since 1970 UTC; 0 unknown
    std::string detail;   // a drive's line in "This computer": its free space, across both columns
    bool dimmed = false;  // shown only with "show all": cannot be picked here
    bool match = false;   // a file the request takes
};

enum class PlaceKind : uint8_t { Home, Downloads, Desktop, Documents, Steam, Removable, Drive, Network, Mount, Root, Computer };

// A quick place. Computer (every drive) is the explorer's own, at the end; its path is "".
struct FsPlace {
    PlaceKind kind = PlaceKind::Home;
    std::string path, name; // name: a drive's or a card's label
    long long free = -1;    // bytes free; below 0 unknown
};

struct FsListing {
    enum Problem : uint8_t { None, Missing, Denied, Unreadable } problem = None;
    std::string path;
    std::vector<FsEntry> entries;
    bool truncated = false; // the folder holds more than was read
};

// The machine's side, or a fake one.
class FileSource {
  public:
    virtual ~FileSource() = default;
    virtual std::vector<FsPlace> Places() = 0;
    virtual FsListing List(const std::string &folder) = 0;
    // -1 missing, 0 a file, 1 a folder
    virtual int Kind(const std::string &path) = 0;
    // The system's file manager is there to open a folder in (not in Steam's Gaming Mode).
    virtual bool CanOpenExternally() { return false; }
    virtual void OpenExternally(const std::string & /*folder*/) {}
};

enum class ExplorerMode : uint8_t { Browse, PickFile, PickFolder };

struct ExplorerRequest {
    ExplorerMode mode = ExplorerMode::PickFolder;
    std::string purpose;            // the last folder is remembered under it (ExplorerState.last)
    std::string title, icon = "folder";
    std::string caption;            // under the list: what is asked for
    std::vector<std::string> exts;  // PickFile: the extensions taken ("zip"), letter case aside; empty: any file
    std::string root;               // Browse: the folder shown; nothing above it can be opened, the places are hidden
    std::string start;              // where to open (a file: its folder); else the purpose's last folder, else Downloads
};

// The explorer's words (the glue takes them from the runtime's catalog). %s / %d as the catalog's texts.
struct ExplorerText {
    std::string up = "Up", go = "Go", path_title = "Go to a folder", places = "Places";
    std::string name = "Name", modified = "Modified", size = "Size";
    std::string use_folder = "Use this folder", open_system = "Open in file manager", close = "Close";
    std::string empty = "Nothing to choose in this folder", empty_folder = "This folder is empty";
    std::string empty_hidden = "%d items are hidden: Y shows them";
    std::string denied = "You do not have permission to open this folder", missing = "This folder is not there any more";
    std::string unreadable = "This folder cannot be read", not_found = "Not found: %s";
    std::string truncated = "Only the first %d items are shown", folder_only = "Pick a folder: open it, then use this folder";
    std::string home = "Home", downloads = "Downloads", desktop = "Desktop", documents = "Documents";
    std::string steam = "Steam library", root = "File system", computer = "This computer";
    std::string drive = "Drive %s", removable = "Removable drive", network = "Network drive %s", free = "%s free";
    std::string hint_places = "Places", hint_list = "List", hint_all = "Show all", hint_fewer = "Show fewer";
    std::string hint_use = "Use folder", hint_system = "File manager";
};

struct ExplorerState {
    bool open = false;
    ExplorerRequest req;
    std::string path;                // the open folder ("": every drive)
    std::vector<std::string> back;   // the folders B goes back to
    FsListing listing;
    std::vector<FsEntry> lines;      // what the list shows of it: folders, then files, each by name
    int hidden = 0;                  // entries not shown (hidden ones; files the request does not take)
    bool listed = false;             // the first listing was made
    std::vector<FsPlace> places;
    bool show_all = false;
    std::string note;                // under the list: the caption, or why something cannot be done
    int note_tone = 0;               // 0 plain, 1 good, 2 bad
    std::string focus_path;          // the line to put the focus on once the listing is drawn
    bool focus_pending = false;
    std::string focus_zone;          // "places" / "list" / "use": LB, RB
    std::vector<std::pair<std::string, std::string>> last; // purpose -> the last folder picked in
};

// What a frame of the explorer did.
struct ExplorerOut {
    bool closed = false;    // it went (picked or not)
    bool picked = false;
    std::string path;       // what was picked
    bool back_used = false; // this frame's Back was the explorer's (the page tells the shell)
    std::vector<kit::Hint> hints;
};

// Opens the explorer for a request; its first listing is made in its first frame.
void ExplorerOpen(ExplorerState &st, const ExplorerRequest &req);
// One frame of the open explorer over the page: a layer from the right, down to `bottom` (the hint bar's top).
ExplorerOut explorer_view(kit::Ui &ui, ExplorerState &st, FileSource &src, const ExplorerText &text, float bottom);

// ---- the path rules the explorer goes by (Windows "C:\a\b" and Unix "/a/b" alike, whatever the machine)
bool PathIsRoot(const std::string &path);
// The folder above; "" above a root.
std::string PathParent(const std::string &path);
std::string PathJoin(const std::string &dir, const std::string &name);
// The last step ("C:" for "C:\", "/" for "/").
std::string PathName(const std::string &path);
// path is folder or under it (a Windows path's letter case aside).
bool PathUnder(const std::string &path, const std::string &folder);
// Names as people count them: "track2" before "track10", letters without their case.
bool NaturalLess(const std::string &a, const std::string &b);
// "12.3 MB", "340 KB", "12 B" (1000 to a kilobyte, as the file managers count).
std::string FsSizeText(long long bytes);
// "2026-11-21" in the machine's time zone; "" for 0.
std::string FsDateText(long long mtime);

} // namespace pages
