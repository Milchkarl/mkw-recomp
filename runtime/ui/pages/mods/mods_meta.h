// What GameBanana said of a mod when it was installed from the Get Mods page (mods_meta.cpp): tools/mod/gamebanana.py
// writes it beside the downloaded archive and tools/mod/import.py copies it into the mod's folder as
// <mod>/.gamebanana/info.json, with the mod's picture beside it. A dot folder: the mods' scan, merge.py and the game's
// RomFS overlay read only mod.json, romfs/, exefs/ and plugin/, so nothing of it reaches the game.
//
// info.json is one flat JSON object (UTF-8): "source": "gamebanana", "id", "name", "author", "version", "category",
// "license", "url", "text" (the description, plain text, "\n" between paragraphs, "• " before a list's items),
// "file_id", "file_name", "file_size", "thumb" (the picture's file name in the same folder), "likes", "downloads",
// "views", "date_added", "date_updated" (GameBanana's, seconds since 1970), "downloaded", "installed" (ours). Keys
// may be missing; others are ignored.
#pragma once

#include <string>

namespace pages {

struct ModMeta {
    bool present = false;
    long long id = 0;
    std::string name, author, version, category, license, url, text, file_name, thumb;
    long long file_size = -1, likes = -1, downloads = -1, views = -1, installed = 0, date_updated = 0;
};

// Reads info.json's text. False (and out cleared) when it is not such an object or not GameBanana's.
bool ModMetaParse(const std::string &json, ModMeta *out);

} // namespace pages
