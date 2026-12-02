// What the Get Mods page knows of GameBanana, without a window or a process (get_mods_parse.cpp): the page's data
// types, and the reading of the event lines tools/mod/gamebanana.py writes on its stdout (tab-separated, one event
// each: see that script's header). The page's view (get_mods_view.cpp) draws these types; the glue
// (get_mods_gb.cpp) fills them from the child process; the tests (tests/ui/pages) fill them by hand.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pages {

constexpr int kGbPerPage = 20; // gamebanana.py's PER_PAGE

struct GbCard {
    int id = 0, likes = 0, views = 0;
    bool rated = false; // GameBanana marks the mod (content ratings)
    std::string name, author, category, url, thumb, vis; // vis: show, warn or hide
    // A mod whose pictures stay blurred unless the player chose to see them.
    bool Mature() const { return rated || vis == "hide"; }
};

struct GbFile {
    int id = 0;
    long long size = 0;
    bool clean = false; // GameBanana's scan: only these can be installed
    std::string name, note;
};

struct GbDetail {
    enum State : uint8_t { None, Loading, Ready, Failed } state = None;
    int id = 0;
    std::string name, author, license, url, version, text, vis, ratings, error;
    std::vector<GbFile> files;
    std::vector<std::string> shots, full; // 530 pixels wide, and the original for the enlarged view
    bool Mature() const { return !ratings.empty() || vis == "hide"; }
};

enum class GbSort : uint8_t { Downloads, New, Likes };

struct GbListing {
    enum State : uint8_t { Idle, Loading, Ready, Failed } state = Idle;
    std::vector<GbCard> cards;
    int page = 1, total = 0;
    std::string error;
    int Pages() const { return total > 0 ? (total + kGbPerPage - 1) / kGbPerPage : 1; }
};

// What one run of gamebanana.py has said so far.
struct GbResult {
    GbListing listing;
    GbDetail detail;
    long long dl_done = 0, dl_size = 0;
    std::string dl_path, error;
};

// One event line (no line break). Unknown or short lines are ignored. Returns false for those.
bool GbApplyLine(GbResult &out, const std::string &line);

// The distinct categories of the cards, in the order first seen.
std::vector<std::string> GbCategories(const std::vector<GbCard> &cards);

// "12.3 MB" or "340 KB".
std::string GbSizeText(long long bytes);

// A 1-Click link ("mkw-recomp:https://gamebanana.com/mmdl/<file>,Mod,<mod>" or without the scheme): its mod and file.
bool GbParseLink(const std::string &url, int *mod, int *file);

} // namespace pages
