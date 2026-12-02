// The UI kit's icons: line drawings on a 24 x 24 grid, stroked with round caps and joins in the colour asked for;
// a few solid ones ("fill.*"). No icon font and no bitmaps: the same picture at any scale.
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/kit.h and
// launcher/src/Mkwmp.App/Themes/Icons.xaml, commit 77bbef6), released under MIT in this repo by its author.
#pragma once

#include <vector>

#include "imgui.h"

namespace kit {

// The icon `name` in a box of `size` pixels at `origin`, stroked `thickness` grid units. An unknown name draws "info".
void DrawIcon(ImDrawList *dl, const char *name, ImVec2 origin, float size, ImU32 color, float thickness = 2.0f);
// A solid icon ("fill.gamepad", "fill.play", "fill.star", "fill.user"): its first figure filled, the others (its
// holes) filled with `hole`.
void FillIcon(ImDrawList *dl, const char *name, ImVec2 origin, float size, ImU32 color, ImU32 hole);

bool HasIcon(const char *name);
// The names, for a gallery: `index` from 0 to IconCount() - 1.
int IconCount();
const char *IconName(int index);

// Path data as the icons are written (M L H V C A Z, absolute; arcs are circular) flattened to polylines, for drawings
// kept outside the icon table (kit_pads.cpp). corner marks the vertices of line commands (they get a round join).
struct IconFigure {
    std::vector<ImVec2> points;
    std::vector<bool> corner;
    bool closed = false;
};
std::vector<IconFigure> ParseIconPath(const char *d);

} // namespace kit
