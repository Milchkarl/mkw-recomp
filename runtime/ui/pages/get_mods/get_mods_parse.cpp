// The reading of gamebanana.py's event lines (get_mods_parse.h). The same fields, in the same order, as the classic
// Get Mods tab reads them (ui/launcher/mods_browse.cpp on_line), which stays as it is.
#include "get_mods_parse.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace pages {
namespace {

std::vector<std::string> Fields(const std::string &line, size_t max) {
    std::vector<std::string> f;
    size_t at = 0;
    while (f.size() < max) {
        const size_t tab = line.find('\t', at);
        if (tab == std::string::npos || f.size() + 1 == max) {
            f.push_back(line.substr(at));
            break;
        }
        f.push_back(line.substr(at, tab - at));
        at = tab + 1;
    }
    return f;
}

// gamebanana.py writes a text's line breaks as \n
std::string Unescape(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == 'n') out += '\n', ++i;
        else out += s[i];
    }
    return out;
}

int Int(const std::string &s) { return atoi(s.c_str()); }

} // namespace

bool GbApplyLine(GbResult &out, const std::string &line) {
    const std::vector<std::string> f = Fields(line, 12);
    const size_t n = f.size();
    const std::string &kind = f[0];
    if (kind == "mod" && n >= 8) {
        GbCard c;
        c.id = Int(f[1]), c.name = f[2], c.author = f[3], c.likes = Int(f[4]), c.views = Int(f[5]);
        c.category = f[6], c.url = f[7];
        c.thumb = n >= 9 ? f[8] : "";
        c.vis = n >= 10 ? f[9] : "show";
        c.rated = n >= 11 && Int(f[10]) != 0;
        out.listing.cards.push_back(std::move(c));
    } else if (kind == "page" && n >= 3) {
        out.listing.page = Int(f[1]), out.listing.total = Int(f[2]);
    } else if (kind == "info" && n >= 7) {
        GbDetail &d = out.detail;
        d.id = Int(f[1]), d.name = f[2], d.author = f[3], d.license = f[4], d.url = f[5], d.version = f[6];
        d.vis = n >= 8 ? f[7] : "show";
        d.ratings = n >= 9 ? f[8] : "";
    } else if (kind == "text" && n >= 2) {
        out.detail.text = Unescape(f[1]);
    } else if (kind == "file" && n >= 6) {
        GbFile x;
        x.id = Int(f[1]), x.name = f[2], x.size = atoll(f[3].c_str()), x.clean = f[4] == "clean", x.note = f[5];
        out.detail.files.push_back(std::move(x));
    } else if (kind == "image" && n >= 3 && out.detail.shots.size() < 6) {
        out.detail.shots.push_back(f[1]), out.detail.full.push_back(f[2]);
    } else if (kind == "progress" && n >= 3) {
        out.dl_done = atoll(f[1].c_str()), out.dl_size = atoll(f[2].c_str());
    } else if (kind == "done" && n >= 2) {
        out.dl_path = f[1];
    } else if (kind == "error") {
        out.error = (n >= 2 ? f[1] : "") + (n >= 3 ? ": " + f[2] : "");
    } else {
        return false;
    }
    return true;
}

std::vector<std::string> GbCategories(const std::vector<GbCard> &cards) {
    std::vector<std::string> out;
    for (const GbCard &c : cards)
        if (!c.category.empty() && std::find(out.begin(), out.end(), c.category) == out.end()) out.push_back(c.category);
    return out;
}

std::string GbSizeText(long long bytes) {
    char out[32];
    if (bytes >= 1 << 20) snprintf(out, sizeof out, "%.1f MB", static_cast<double>(bytes) / 1048576.0);
    else snprintf(out, sizeof out, "%lld KB", (bytes + 1023) / 1024);
    return out;
}

bool GbParseLink(const std::string &url, int *mod, int *file) {
    const char *p = url.c_str();
    if (!strncmp(p, "mkw-recomp:", 11)) p += 11;
    int f = 0, m = 0;
    char tail = 0;
    if (sscanf(p, "https://gamebanana.com/mmdl/%d,Mod,%d%c", &f, &m, &tail) != 2 || f <= 0 || m <= 0) return false;
    if (mod) *mod = m;
    if (file) *file = f;
    return true;
}

} // namespace pages
