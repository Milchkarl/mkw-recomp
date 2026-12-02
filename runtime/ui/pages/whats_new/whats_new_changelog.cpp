// CHANGELOG.md built into the program, for the What's new page (whats_new_notes.h BuiltInChangelog): the notes it shows
// before the releases were ever read (offline at the first start), and those of a build that is no release. #embed as
// ui/kit/text/kit_fonts_data.cpp does: the path is relative to this file (#embed does not search the -I directories).
// Why built in and not read beside the program: the packages carry no CHANGELOG.md, and 130 KB of text is nothing
// next to the fonts.
#include "whats_new_notes.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"   // #embed in C++
static const unsigned char changelog[] = {
#embed "../../../../CHANGELOG.md"
};
#pragma clang diagnostic pop
static_assert(sizeof changelog > 1000, "CHANGELOG.md not embedded");

namespace pages {

std::string BuiltInChangelog() { return std::string(reinterpret_cast<const char *>(changelog), sizeof changelog); }

}  // namespace pages
