// The What's new page's releases (whats_new_notes.h). The highlights follow MKWMP's What's New page
// (github.com/anarqz/mkwmp, launcher/src/Mkwmp.Core/Changelog.cs Highlights), which showed the new version's own lines
// in its update card.
#include "whats_new_notes.h"

#include <cctype>
#include <cstring>

#include "kit_doc.h"

namespace pages {

namespace {

std::string trimmed(const std::string &s, const char *drop = " \t\r") {
    const size_t a = s.find_first_not_of(drop), b = s.find_last_not_of(drop);
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string no_v(const std::string &tag) { return (tag.size() > 1 && (tag[0] == 'v' || tag[0] == 'V')) ? tag.substr(1) : tag; }

// The lines of a text, without their line ends.
std::vector<std::string> lines_of(const std::string &text) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
        at = end + 1;
    }
    return out;
}

// A heading line's hashes (0: not a heading) and its text.
size_t heading(const std::string &line, std::string *text) {
    size_t n = 0;
    while (n < line.size() && line[n] == '#') ++n;
    if (n == 0 || n > 6 || n >= line.size() || line[n] != ' ') return 0;
    *text = trimmed(line.substr(n + 1), " \t#");
    return n;
}

bool same_words(const std::string &a, const char *b) {
    if (a.size() != strlen(b)) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (tolower(static_cast<unsigned char>(a[i])) != tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

// The sections of docs/project/release-template.md every release repeats, and what was tested before publishing.
bool repeated_section(const std::string &title) {
    static const char *const kCut[] = {"Install", "Updating", "Reporting a problem", "Tested before publishing", "Tested"};
    for (const char *c : kCut)
        if (same_words(title, c)) return true;
    return false;
}

std::string plain(const std::vector<kit::DocSpan> &spans) {
    std::string s;
    for (const kit::DocSpan &sp : spans) s += sp.text;
    return s;
}

}  // namespace

std::vector<ReleaseNote> ParseReleaseCache(const std::string &text) {
    std::vector<ReleaseNote> out;
    bool in = false;
    for (const std::string &line : lines_of(text)) {
        if (line.compare(0, 8, "release\t") == 0) {
            ReleaseNote r;
            std::vector<std::string> f;
            for (size_t at = 8;;) {
                const size_t tab = line.find('\t', at);
                f.push_back(line.substr(at, tab == std::string::npos ? std::string::npos : tab - at));
                if (tab == std::string::npos) break;
                at = tab + 1;
            }
            in = !f.empty() && !f[0].empty();
            if (!in) continue;
            r.version = no_v(f[0]);
            r.date = f.size() > 1 ? f[1] : "";
            r.prerelease = f.size() > 2 && f[2] == "1";
            r.published = true;
            out.push_back(r);
        } else if (in && !line.empty() && line[0] == '|') {
            std::string &notes = out.back().notes;
            if (!notes.empty()) notes += '\n';
            notes.append(line, 1, std::string::npos);
        }
    }
    return out;
}

std::vector<ReleaseNote> ParseChangelog(const std::string &text) {
    std::vector<ReleaseNote> out;
    bool fence = false, in = false;
    for (const std::string &line : lines_of(text)) {
        if (trimmed(line).compare(0, 3, "```") == 0) fence = !fence;
        std::string title;
        if (!fence && heading(line, &title) == 2) {   // a "## " that is no version stays in the section above
            const size_t cut = title.find_first_of(" \t");
            const std::string version = no_v(trimmed(title.substr(0, cut), "[] "));
            if (!version.empty() && version[0] >= '0' && version[0] <= '9') {
                ReleaseNote r;
                r.version = version;
                if (cut != std::string::npos) r.date = trimmed(title.substr(cut), " \t()-\xE2\x80\x93\x94");   // "- 2026-11-19", "(2026-11-19)", em and en dashes
                out.push_back(r);
                in = true;
                continue;
            }
        }
        if (in) out.back().notes += line + "\n";
    }
    for (ReleaseNote &r : out) r.notes = trimmed(r.notes, " \t\r\n");
    return out;
}

std::string ReleaseOwnNotes(const std::string &notes) {
    std::string out;
    size_t cut_level = 0;   // inside a section left out: its heading's hashes
    bool fence = false;
    for (const std::string &line : lines_of(notes)) {
        if (trimmed(line).compare(0, 3, "```") == 0) fence = !fence;
        std::string title;
        const size_t level = fence ? 0 : heading(line, &title);
        if (level && cut_level && level <= cut_level) cut_level = 0;   // the next section at its level or above
        if (level && !cut_level && repeated_section(title)) cut_level = level;
        if (!cut_level) out += line + "\n";
    }
    return trimmed(out, " \t\r\n");
}

std::string ReleaseHighlights(const std::string &notes, size_t most) {
    const std::vector<kit::DocBlock> blocks = kit::ParseDoc(ReleaseOwnNotes(notes));
    std::vector<std::string> leads, items;
    std::string first_para;
    for (const kit::DocBlock &b : blocks) {
        if (b.kind == kit::DocBlock::Para && first_para.empty() && leads.empty() && items.empty()) first_para = plain(b.spans);
        if (b.kind != kit::DocBlock::Item || b.depth > 0) continue;
        if (items.size() < most) items.push_back(plain(b.spans));
        if (leads.size() < most && b.spans.size() > 1 && b.spans[0].bold) leads.push_back(trimmed(b.spans[0].text, " .:,;"));
        if (leads.size() >= most) break;
    }
    const std::vector<std::string> &list = !leads.empty() ? leads : items;
    if (list.empty()) return first_para;
    std::string out;
    for (const std::string &s : list) out += "- " + s + "\n";
    return out;
}

int RunningRelease(const std::vector<ReleaseNote> &list, const std::string &running) {
    const std::string v = no_v(running);
    int best = -1;
    size_t best_len = 0;
    for (size_t i = 0; i < list.size(); ++i) {
        const std::string &r = list[i].version;
        if (r.empty()) continue;
        if (r == v) return static_cast<int>(i);
        if (v.size() > r.size() && v.compare(0, r.size(), r) == 0 && v[r.size()] == '-' && r.size() > best_len)
            best = static_cast<int>(i), best_len = r.size();
    }
    return best;
}

std::vector<ReleaseNote> MergeReleases(const std::vector<ReleaseNote> &releases, bool known, const std::vector<ReleaseNote> &changelog,
                                       const std::string &running) {
    std::vector<ReleaseNote> out;
    if (known) {
        out = releases;
        const int own = RunningRelease(changelog, running);
        if (RunningRelease(releases, running) < 0 && own >= 0) {
            ReleaseNote r = changelog[static_cast<size_t>(own)];
            r.unreleased = true;
            r.date.clear();
            out.insert(out.begin(), r);
        }
    } else {
        out = changelog;
    }
    for (ReleaseNote &r : out) r.notes = ReleaseOwnNotes(r.notes);
    return out;
}

}  // namespace pages
