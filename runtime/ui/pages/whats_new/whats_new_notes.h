// What the What's new page knows of the releases, without a window, a process or a file (whats_new_notes.cpp): the
// reading of the cache tools/prepare/update.py releases writes (GitHub's newest releases of env::repo() with their
// notes) and of CHANGELOG.md (built into the program: whats_new_changelog.cpp), the part of a release's notes that is
// its own, its highlights for the update card, and the list the page shows. The glue (whats_new.cpp) reads the files;
// the tests (tests/ui/pages) feed these texts by hand.
#ifndef MKW_UI_WHATS_NEW_NOTES_H
#define MKW_UI_WHATS_NEW_NOTES_H

#include <string>
#include <vector>

namespace pages {

struct ReleaseNote {
    std::string version;       // the tag without its v: "0.1.20-fork"
    std::string date;          // the day it was published, "2026-11-29"; "" unknown
    bool prerelease = false;   // GitHub's prerelease mark
    bool published = false;    // a release of the repository (else a section of the changelog built in)
    bool unreleased = false;   // known not to be one: the releases were read and none is this version
    std::string notes;         // Markdown
};

// update.py releases's file: "release<TAB>tag<TAB>date<TAB>0|1" lines, each followed by its notes as "|" lines; other
// lines are ignored. Newest first, as written.
std::vector<ReleaseNote> ParseReleaseCache(const std::string &text);
// CHANGELOG.md: one "## <version>" section a release ("## 0.1.20", "## v1.2.0 - 2026-11-19": the date after it is
// kept); the text before the first one is the file's own and is left out. In the file's order (newest first).
std::vector<ReleaseNote> ParseChangelog(const std::string &text);
// A release's notes without what every release repeats (docs/project/release-template.md's Install, Updating and
// Reporting a problem) and the list of what was tested: the summary, the changes and the known issues.
std::string ReleaseOwnNotes(const std::string &notes);
// The highlights of a release for the update card, as Markdown: the bold lead-ins of its first list items (at most
// `most`), else those items whole, else its first paragraph.
std::string ReleaseHighlights(const std::string &notes, size_t most = 5);
// The release `running` (rt_port_version) is: the same version, else the longest one it starts with before a "-"
// (git describe's "0.1.20-fork-5-g1c15097" is 0.1.20-fork's build). -1 none.
int RunningRelease(const std::vector<ReleaseNote> &list, const std::string &running);
// What the page shows, newest first: the releases when they were read (known), with the changelog's section of the
// running version on top when none of them is it (a build not released: "Not released"); else, offline before the
// first answer, the changelog's sections. Each one's notes cut to its own part (ReleaseOwnNotes).
std::vector<ReleaseNote> MergeReleases(const std::vector<ReleaseNote> &releases, bool known, const std::vector<ReleaseNote> &changelog,
                                       const std::string &running);

// The repository's CHANGELOG.md as it was when the program was built (whats_new_changelog.cpp: the program's, not the
// tests').
std::string BuiltInChangelog();

}  // namespace pages

#endif
