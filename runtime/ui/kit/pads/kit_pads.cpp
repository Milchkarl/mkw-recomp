// The UI kit's controllers (kit_pads.h): the pictures and the button glyphs.
//
// A picture is designed on a 48 x 48 grid: the body is path data as the icons' (kit_icons.h ParseIconPath), what is on
// it (sticks, d-pad, buttons, touchpad) is placed with the Pen below, which knows the two looks (a line drawing, or
// solid with the marks cut out) and the two levels of detail. A glyph is designed 42 high, the hint bar's size.
// All of it is this kit's own drawing: generic shapes, no logo, no lettering of a maker, nothing copied.
// The families' labels and the layout rule follow MKWMP's launcher (github.com/anarqz/mkwmp,
// launcher/src/Mkwmp.App/Input/PadLayout.cs and Controls/Display.cs HintGlyph, commit 77bbef6), released under MIT in
// this repo by its author.
#include "kit_pads.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "kit_icons.h"

namespace kit {

// ================================================================ families
const char *PadFamilyName(PadFamily family) {
    switch (family) {
    case PadFamily::Generic: return "Generic";
    case PadFamily::Xbox: return "Xbox";
    case PadFamily::Xbox360: return "Xbox 360";
    case PadFamily::PS3: return "PS3";
    case PadFamily::PS4: return "PS4";
    case PadFamily::PS5: return "PS5";
    case PadFamily::SwitchPro: return "Switch Pro";
    case PadFamily::JoyConLeft: return "Joy-Con (L)";
    case PadFamily::JoyConRight: return "Joy-Con (R)";
    case PadFamily::JoyConPair: return "Joy-Con pair";
    case PadFamily::Keyboard: return "Keyboard";
    default: return "";
    }
}

// SDL3's SDL_GamepadType (SDL_gamepad.h), by number: the kit includes no SDL. A host that does can keep this honest
// with static_assert(SDL_GAMEPAD_TYPE_PS5 == 6) and the like.
PadFamily PadFamilyFromSdlType(int sdl_gamepad_type) {
    switch (sdl_gamepad_type) {
    case 2: return PadFamily::Xbox360;     // SDL_GAMEPAD_TYPE_XBOX360
    case 3: return PadFamily::Xbox;        // SDL_GAMEPAD_TYPE_XBOXONE
    case 4: return PadFamily::PS3;         // SDL_GAMEPAD_TYPE_PS3
    case 5: return PadFamily::PS4;         // SDL_GAMEPAD_TYPE_PS4
    case 6: return PadFamily::PS5;         // SDL_GAMEPAD_TYPE_PS5
    case 7: return PadFamily::SwitchPro;   // SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO
    case 8: return PadFamily::JoyConLeft;  // SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT
    case 9: return PadFamily::JoyConRight; // SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT
    case 10: return PadFamily::JoyConPair; // SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR
    default: return PadFamily::Generic;    // 0 UNKNOWN, 1 STANDARD, 11 GAMECUBE, 12 STEAM, later ones
    }
}

namespace {

bool IsPlayStation(PadFamily f) { return f == PadFamily::PS3 || f == PadFamily::PS4 || f == PadFamily::PS5; }
bool IsJoyCon(PadFamily f) { return f == PadFamily::JoyConLeft || f == PadFamily::JoyConRight; } // one, sideways
bool IsSwitch(PadFamily f) { return f == PadFamily::SwitchPro || f == PadFamily::JoyConPair || IsJoyCon(f); }

} // namespace

FaceLayout DefaultFaceLayout(PadFamily family) { return IsSwitch(family) ? FaceLayout::EastAccepts : FaceLayout::SouthAccepts; }

Glyph GlyphFor(Pad role, FaceLayout layout) {
    const bool east = layout == FaceLayout::EastAccepts;
    switch (role) {
    case Pad::Accept: return east ? Glyph::East : Glyph::South;
    case Pad::Back: return east ? Glyph::South : Glyph::East;
    case Pad::X: return east ? Glyph::North : Glyph::West;
    case Pad::Y: return east ? Glyph::West : Glyph::North;
    case Pad::LB: return Glyph::L1;
    case Pad::RB: return Glyph::R1;
    case Pad::Start: return Glyph::Start;
    case Pad::Select: return Glyph::Select;
    case Pad::Up: return Glyph::Up;
    case Pad::Down: return Glyph::Down;
    case Pad::Left: return Glyph::Left;
    case Pad::Right: return Glyph::Right;
    default: return Glyph::None;
    }
}

namespace {

constexpr float kPi = 3.14159265f;

int Segments(float radius_px) { return std::clamp(static_cast<int>(radius_px * 1.5f) + 12, 12, 64); }

// A line with round ends.
void RoundLine(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 col, float w) {
    dl->AddLine(a, b, col, w);
    dl->AddCircleFilled(a, w / 2, col, 12);
    dl->AddCircleFilled(b, w / 2, col, 12);
}

// ================================================================ the pictures
struct Pen {
    ImDrawList *dl = nullptr;
    ImVec2 origin;        // the box's top left, in pixels
    float k = 1;          // pixels per grid unit
    float w = 2;          // the line's width, in pixels
    ImU32 ink = 0, ground = 0;
    bool solid = false, fine = true;
    float zoom = 1, dx = 0, dy = 0; // the drawing scaled about the box's centre, then moved (grid units)
    size_t step = 1;                // a curve's points are taken one in step: a small picture needs few

    ImVec2 At(float x, float y) const { return ImVec2(origin.x + ((x - 24) * zoom + 24 + dx) * k, origin.y + ((y - 24) * zoom + 24 + dy) * k); }
    float Len(float units) const { return units * zoom * k; }
    ImU32 Mark() const { return solid ? ground : ink; } // what is on the body
    float Thin() const { return w * 0.8f; }
    bool Keeps(const IconFigure &f, size_t i) const { return f.corner[i] || i % step == 0 || i + 1 == f.points.size(); }

    void Stroke(const std::vector<IconFigure> &figures, ImU32 col, float width) const {
        for (const IconFigure &f : figures) {
            if (f.points.empty()) continue;
            for (size_t i = 0; i < f.points.size(); ++i)
                if (Keeps(f, i)) dl->PathLineTo(At(f.points[i].x, f.points[i].y));
            dl->PathStroke(col, f.closed ? ImDrawFlags_Closed : ImDrawFlags_None, width);
            for (size_t i = 0; i < f.points.size(); ++i) {
                const bool end = !f.closed && (i == 0 || i + 1 == f.points.size());
                if (end || f.corner[i]) dl->AddCircleFilled(At(f.points[i].x, f.points[i].y), width / 2, col, 12);
            }
        }
    }
    void Body(const std::vector<IconFigure> &figures) const {
        if (!solid) {
            Stroke(figures, ink, w);
            return;
        }
        std::vector<ImVec2> points;
        for (const IconFigure &f : figures) {
            if (f.points.size() < 3) continue;
            points.clear();
            for (size_t i = 0; i < f.points.size(); ++i)
                if (Keeps(f, i)) points.push_back(At(f.points[i].x, f.points[i].y));
            dl->AddConcavePolyFilled(points.data(), static_cast<int>(points.size()), ink);
        }
    }
    // A line of the shell, on the body: only in the detailed drawing.
    void Contour(const std::vector<IconFigure> &figures) const {
        if (fine) Stroke(figures, Mark(), w * 0.7f);
    }
    void Stick(float x, float y, float r) const {
        const ImVec2 c = At(x, y);
        const float rp = Len(r);
        if (solid) {
            dl->AddCircleFilled(c, rp, ground, Segments(rp));
            if (fine) dl->AddCircleFilled(c, rp * 0.5f, ink, Segments(rp));
        } else if (fine) {
            dl->AddCircle(c, rp, ink, Segments(rp), Thin());
            dl->AddCircleFilled(c, rp * 0.42f, ink, Segments(rp));
        } else {
            dl->AddCircleFilled(c, rp * 0.74f, ink, Segments(rp));
        }
    }
    // A cross: `arm` from the centre to an end, `half` half its width.
    void Dpad(float x, float y, float arm, float half) const {
        const ImVec2 c = At(x, y);
        const float a = Len(arm), t = Len(half);
        if (solid || !fine) {
            const float h = solid ? t : std::max(t * 0.6f, w * 0.5f);
            dl->AddRectFilled(ImVec2(c.x - a, c.y - h), ImVec2(c.x + a, c.y + h), Mark(), h * 0.5f);
            dl->AddRectFilled(ImVec2(c.x - h, c.y - a), ImVec2(c.x + h, c.y + a), Mark(), h * 0.5f);
            return;
        }
        const ImVec2 p[12] = {{c.x - t, c.y - a}, {c.x + t, c.y - a}, {c.x + t, c.y - t}, {c.x + a, c.y - t}, {c.x + a, c.y + t}, {c.x + t, c.y + t},
                              {c.x + t, c.y + a}, {c.x - t, c.y + a}, {c.x - t, c.y + t}, {c.x - a, c.y + t}, {c.x - a, c.y - t}, {c.x - t, c.y - t}};
        dl->AddPolyline(p, 12, ink, ImDrawFlags_Closed, Thin());
    }
    // The four face buttons: `d` from the centre of the diamond, each `r` in radius.
    void Face(float x, float y, float d, float r) const {
        const float rp = Len(fine ? r : r * 1.12f);
        const float at[4][2] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}};
        for (const auto &o : at) dl->AddCircleFilled(At(x + o[0] * d, y + o[1] * d), rp, Mark(), Segments(rp));
    }
    void Dot(float x, float y, float r) const {
        if (fine) dl->AddCircleFilled(At(x, y), Len(r), Mark(), Segments(Len(r)));
    }
    void Pill(float x0, float y0, float x1, float y1) const {
        if (!fine) return;
        const ImVec2 a = At(x0, y0), b = At(x1, y1);
        dl->AddRectFilled(a, b, Mark(), std::min(b.x - a.x, b.y - a.y) / 2);
    }
    void Square(float x, float y, float half) const {
        if (fine) dl->AddRectFilled(At(x - half, y - half), At(x + half, y + half), Mark(), Len(half) * 0.3f);
    }
    // A filled cross, whatever the detail (on a disc).
    void Cross(float x, float y, float arm, float half, ImU32 col) const {
        const ImVec2 c = At(x, y);
        const float a = Len(arm), h = Len(half);
        dl->AddRectFilled(ImVec2(c.x - a, c.y - h), ImVec2(c.x + a, c.y + h), col, h * 0.4f);
        dl->AddRectFilled(ImVec2(c.x - h, c.y - a), ImVec2(c.x + h, c.y + a), col, h * 0.4f);
    }
    // A plate on the body (a touchpad): its outline, or cut out of a solid body.
    void Box(float x0, float y0, float x1, float y1, float r) const {
        if (!fine) return;
        if (solid) dl->AddRectFilled(At(x0, y0), At(x1, y1), ground, Len(r));
        else dl->AddRect(At(x0, y0), At(x1, y1), ink, Len(r), 0, Thin());
    }
    void Ring(float x, float y, float r) const {
        if (!fine) return;
        if (solid) dl->AddCircleFilled(At(x, y), Len(r), ground, Segments(Len(r)));
        else dl->AddCircle(At(x, y), Len(r), ink, Segments(Len(r)), w * 0.7f);
    }
    void Line(float x0, float y0, float x1, float y1) const {
        if (fine) RoundLine(dl, At(x0, y0), At(x1, y1), Mark(), Thin());
    }
    void Plus(float x, float y, float s) const {
        Line(x - s, y, x + s, y);
        Line(x, y - s, x, y + s);
    }
};

// The bodies, on the 48 x 48 grid (the pads about 44 wide, centred on 24, 24).
const char *const kBodyGeneric =
    "M14,9 H34 C40,9 43.2,14 44.2,21 L45.8,31.6 C46.4,36.8 40.8,39.2 37.8,35.4 L33.4,30 H14.6 L10.2,35.4 C7.2,39.2 1.6,36.8 2.2,31.6 L3.8,21 C4.8,14 8,9 14,9 Z";
// long grips that lean out, two shoulders with a dip between them
const char *const kBodyXbox =
    "M16,9 C19,9 20.5,10.6 24,10.6 C27.5,10.6 29,9 32,9 C37.5,9 40.6,11.6 42,16.5 L45.6,31 C46.9,36.6 45,40.6 41.6,40.8 C38.6,41 37.2,38.6 35.6,35.4 "
    "C34.4,33 33,31.4 30.4,31.4 H17.6 C15,31.4 13.6,33 12.4,35.4 C10.8,38.6 9.4,41 6.4,40.8 C3,40.6 1.1,36.6 2.4,31 L6,16.5 C7.4,11.6 10.5,9 16,9 Z";
// rounder, with the bump of its battery pack at the top
const char *const kBody360 =
    "M15,10.4 C17.5,10.4 19,11.2 20.6,11.2 L21.6,8.4 H26.4 L27.4,11.2 C29,11.2 30.5,10.4 33,10.4 C38,10.4 41,12.8 42.4,17.8 L45.4,30 "
    "C46.8,36 45,40.6 41.4,40.6 C38,40.6 36.6,37.2 34.6,34.2 C33.4,32.4 32,31.8 30,31.8 H18 C16,31.8 14.6,32.4 13.4,34.2 C11.4,37.2 10,40.6 6.6,40.6 "
    "C3,40.6 1.2,36 2.6,30 L5.6,17.8 C7,12.8 10,10.4 15,10.4 Z";
// two round ends, slim handles straight down, the sticks' wells bulging under the middle
const char *const kBodyPs3 =
    "M18,11.4 H30 C31.5,10.2 33,9.5 35.5,9.5 C41,9.5 45,13.6 45,19.4 C45,22.4 45.7,25.6 46.1,29 L46.7,36 C47,40 44.7,42 42.5,41.4 "
    "C40.7,40.9 39.9,39 39.1,36.5 L37.4,31 C37,29.8 36.6,29.2 36,28.8 C35.6,34.9 26.2,35.1 25.8,28.6 H22.2 C21.8,35.1 12.4,34.9 12,28.8 "
    "C11.4,29.2 11,29.8 10.6,31 L8.9,36.5 C8.1,39 7.3,40.9 5.5,41.4 C3.3,42 1,40 1.3,36 L1.9,29 C2.3,25.6 3,22.4 3,19.4 C3,13.6 7,9.5 12.5,9.5 "
    "C15,9.5 16.5,10.2 18,11.4 Z";
// the same family, thicker handles, a flat top for the touchpad
const char *const kBodyPs4 =
    "M17,10 H31 C32.5,9.4 34,9 36,9 C41.4,9 45.2,12.6 45.6,18.4 C45.8,22 46.6,26 47,30 L47.4,35.6 C47.7,40 45,42.4 42.2,41.8 C39.8,41.2 38.8,39 38,36.4 "
    "L36.6,31.6 C36.3,30.4 36,29.8 35.6,29.2 C35.2,35.2 26.2,35.4 25.8,29 H22.2 C21.8,35.4 12.8,35.2 12.4,29.2 C12,29.8 11.7,30.4 11.4,31.6 L10,36.4 "
    "C9.2,39 8.2,41.2 5.8,41.8 C3,42.4 0.3,40 0.6,35.6 L1,30 C1.4,26 2.2,22 2.4,18.4 C2.8,12.6 6.6,9 12,9 C14,9 15.5,9.4 17,10 Z";
// wide wings, long handles, a smooth arch between them
const char *const kBodyPs5 =
    "M17,9.4 H31 C33,8.6 35,8.4 37,8.6 C41.6,9 44.4,11.6 45.2,16.4 L47,30 C47.3,32.6 47.4,35 47.3,37.4 C47.2,41 45,43 42.4,42.6 C39.8,42.2 38.6,40 38,37 "
    "L37.2,33 C36.6,30.4 34.6,29.8 32.4,30.6 C30,31.5 27.5,31.9 24,31.9 C20.5,31.9 18,31.5 15.6,30.6 C13.4,29.8 11.4,30.4 10.8,33 L10,37 "
    "C9.4,40 8.2,42.2 5.6,42.6 C3,43 0.8,41 0.7,37.4 C0.6,35 0.7,32.6 1,30 L2.8,16.4 C3.6,11.6 6.4,9 11,8.6 C13,8.4 15,8.6 17,9.4 Z";
const char *const kShellPs5 = "M17.6,17.6 C14.2,18.8 12,22.6 12.4,29.6 M30.4,17.6 C33.8,18.8 36,22.6 35.6,29.6";
// plump, one smooth arc on top, short round grips
const char *const kBodyPro =
    "M14,9.6 C18,8.4 30,8.4 34,9.6 C39,10 42.4,12.4 43.6,17.2 L45.6,29 C46.6,35 44.4,38.8 41,38.6 C38.4,38.4 37,36.6 35.4,34.6 C34.2,33.1 33,32.4 31,32.4 "
    "H17 C15,32.4 13.8,33.1 12.6,34.6 C11,36.6 9.6,38.4 7,38.6 C3.6,38.8 1.4,35 2.4,29 L4.4,17.2 C5.6,12.4 9,10 14,9.6 Z";
// a slab: round on its outer side, straight where the rail is
const char *const kBodyJoyLeft = "M24,5 H29.8 A1.2,1.2 0 0 1 31,6.2 V41.8 A1.2,1.2 0 0 1 29.8,43 H24 A7,7 0 0 1 17,36 V12 A7,7 0 0 1 24,5 Z";
const char *const kBodyJoyRight = "M24,5 A7,7 0 0 1 31,12 V36 A7,7 0 0 1 24,43 H18.2 A1.2,1.2 0 0 1 17,41.8 V6.2 A1.2,1.2 0 0 1 18.2,5 Z";
const char *const kBodyKeyboard = "M5,12 H43 A3,3 0 0 1 46,15 V33 A3,3 0 0 1 43,36 H5 A3,3 0 0 1 2,33 V15 A3,3 0 0 1 5,12 Z";

enum BodyId { kGeneric, kXbox, k360, kPs3, kPs4, kPs5, kPs5Shell, kPro, kJoyLeft, kJoyRight, kKeys, kBodyCount };

// Flattened once, on first use (a function-local static: safe from two threads), never changed afterwards.
const std::vector<IconFigure> &Figures(BodyId id) {
    static const std::vector<std::vector<IconFigure>> all = [] {
        const char *const sources[kBodyCount] = {kBodyGeneric, kBodyXbox, kBody360, kBodyPs3, kBodyPs4, kBodyPs5, kShellPs5, kBodyPro, kBodyJoyLeft, kBodyJoyRight, kBodyKeyboard};
        std::vector<std::vector<IconFigure>> out;
        for (const char *s : sources) out.push_back(ParseIconPath(s));
        return out;
    }();
    return all[id];
}

void JoyLeft(const Pen &p) {
    p.Body(Figures(kJoyLeft));
    p.Stick(23.6f, 14.6f, 3.7f);
    p.Face(23.6f, 26, 3.6f, 1.45f); // its four direction buttons
    p.Line(25.6f, 8.6f, 28.2f, 8.6f); // minus
    p.Square(26.4f, 34.4f, 1.5f);     // capture
}

void JoyRight(const Pen &p) {
    p.Body(Figures(kJoyRight));
    p.Face(24.4f, 14.6f, 3.6f, 1.45f);
    p.Stick(24.4f, 26, 3.7f);
    p.Plus(21, 8.8f, 1.3f);
    p.Ring(21.6f, 34.4f, 1.6f); // home
}

void Picture(Pen p, PadFamily family) {
    switch (family) {
    case PadFamily::Xbox:
        p.Body(Figures(kXbox));
        p.Stick(13.4f, 17.8f, 3.9f);
        p.Dpad(18.6f, 25.6f, 3.5f, 1.25f);
        p.Stick(29.4f, 25.6f, 3.9f);
        p.Face(34.8f, 17.8f, 3.3f, 1.4f);
        p.Ring(24, 15.4f, 2);
        p.Dot(20.6f, 19.6f, 0.9f);
        p.Dot(27.4f, 19.6f, 0.9f);
        break;
    case PadFamily::Xbox360:
        p.Body(Figures(k360));
        p.Stick(13.2f, 18.6f, 3.9f);
        if (p.fine) { // its d-pad is a disc: on one cut out of a solid body, the cross is the body's colour again
            p.Ring(18.6f, 26, 4.5f);
            p.Cross(18.6f, 26, 2.9f, 0.85f, p.ink);
        } else {
            p.Dpad(18.6f, 26, 3.4f, 1.2f);
        }
        p.Stick(29.4f, 26, 3.9f);
        p.Face(34.8f, 18.6f, 3.3f, 1.4f);
        p.Ring(24, 18.8f, 2.6f);
        p.Dot(19.4f, 18.8f, 0.9f);
        p.Dot(28.6f, 18.8f, 0.9f);
        break;
    case PadFamily::PS3:
        p.Body(Figures(kPs3));
        p.Dpad(12.4f, 19.2f, 3.9f, 1.3f);
        p.Face(35.6f, 19.2f, 3.7f, 1.45f);
        p.Stick(17.2f, 27.4f, 3.6f);
        p.Stick(30.8f, 27.4f, 3.6f);
        p.Pill(20.2f, 18.6f, 22.8f, 19.9f); // select
        p.Pill(25.2f, 18.6f, 27.8f, 19.9f); // start
        p.Dot(24, 23.4f, 1.1f);
        break;
    case PadFamily::PS4:
        p.zoom = 0.95f;
        p.Body(Figures(kPs4));
        p.Box(17.6f, 10.6f, 30.4f, 18.6f, 1.6f); // the touchpad
        p.Dpad(11.2f, 19, 3.7f, 1.25f);
        p.Face(36.8f, 19, 3.6f, 1.4f);
        p.Stick(17.2f, 27.7f, 3.6f);
        p.Stick(30.8f, 27.7f, 3.6f);
        p.Pill(14.7f, 11.2f, 15.9f, 13.8f); // share
        p.Pill(32.1f, 11.2f, 33.3f, 13.8f); // options
        p.Dot(24, 26.6f, 1.1f);
        break;
    case PadFamily::PS5:
        p.zoom = 0.94f;
        p.Body(Figures(kPs5));
        p.Contour(Figures(kPs5Shell)); // where the outer shell ends
        p.Box(18, 10.2f, 30, 17.6f, 1.8f);
        p.Dpad(10.6f, 18.4f, 3.6f, 1.2f);
        p.Face(37.4f, 18.4f, 3.5f, 1.4f);
        p.Stick(18.2f, 25.2f, 3.6f);
        p.Stick(29.8f, 25.2f, 3.6f);
        p.Pill(14.8f, 10.6f, 16, 13);   // create
        p.Pill(32, 10.6f, 33.2f, 13);   // options
        p.Dot(24, 22.6f, 1.1f);
        break;
    case PadFamily::SwitchPro:
        p.Body(Figures(kPro));
        p.Stick(13, 17.6f, 4);
        p.Dpad(18.4f, 25.8f, 3.5f, 1.25f);
        p.Stick(29.6f, 25.8f, 4);
        p.Face(35, 17.6f, 3.6f, 1.55f);
        p.Line(19, 14, 21, 14);        // minus
        p.Plus(28, 14, 1);
        p.Square(21.4f, 19.1f, 1.15f); // capture
        p.Ring(26.6f, 19.1f, 1.3f);    // home
        break;
    case PadFamily::JoyConLeft: JoyLeft(p); break;
    case PadFamily::JoyConRight: JoyRight(p); break;
    case PadFamily::JoyConPair:
        p.zoom = 0.92f;
        p.dx = -9.5f;
        JoyLeft(p);
        p.dx = 9.5f;
        JoyRight(p);
        break;
    case PadFamily::Keyboard:
        p.Body(Figures(kKeys));
        if (p.fine) {
            for (int row = 0; row < 3; ++row)
                for (int i = 0; i < 8 - row % 2; ++i) p.Pill(7 + static_cast<float>(i) * 4.6f + static_cast<float>(row % 2) * 2.3f, 16 + static_cast<float>(row) * 4.4f,
                                                             9.6f + static_cast<float>(i) * 4.6f + static_cast<float>(row % 2) * 2.3f, 18.6f + static_cast<float>(row) * 4.4f);
            p.Pill(14, 29.6f, 34, 32.2f); // the space bar
            p.Pill(7, 29.6f, 11, 32.2f);
            p.Pill(37, 29.6f, 41, 32.2f);
        } else {
            const float h = std::max(1.6f, p.w / p.k);
            for (int i = 0; i < 4; ++i) p.dl->AddCircleFilled(p.At(11 + static_cast<float>(i) * 8.6f, 20), p.Len(h), p.Mark(), 12);
            RoundLine(p.dl, p.At(14, 28.4f), p.At(34, 28.4f), p.Mark(), p.w);
        }
        break;
    default: // Generic: a d-pad, four buttons, two in the middle
        p.Body(Figures(kGeneric));
        p.Dpad(14.6f, 19.4f, 4.2f, 1.4f);
        p.Face(33.4f, 19.4f, 3.8f, 1.5f);
        p.Pill(20.6f, 18.7f, 23, 20.1f);
        p.Pill(25, 18.7f, 27.4f, 20.1f);
        break;
    }
}

void Bolt(ImDrawList *dl, ImVec2 c, float h, ImU32 col) {
    const ImVec2 p[6] = {{c.x + 0.10f * h, c.y - 0.5f * h}, {c.x - 0.30f * h, c.y + 0.08f * h}, {c.x - 0.02f * h, c.y + 0.08f * h},
                         {c.x - 0.10f * h, c.y + 0.5f * h}, {c.x + 0.30f * h, c.y - 0.08f * h}, {c.x + 0.02f * h, c.y - 0.08f * h}};
    dl->AddConcavePolyFilled(p, 6, col);
}

ImFont *LetterFont(const FontSet *fonts, float unit, float em_px) {
    if (!fonts) return nullptr;
    const float s = unit > 0 ? unit : fonts->scale > 0 ? fonts->scale : 1;
    return FontFor(fonts, Weight::ExtraBold, em_px / s);
}

} // namespace

void DrawPadPicture(ImDrawList *dl, PadFamily family, ImVec2 center, float size, const Theme &theme, const PadPictureOptions &o) {
    if (!dl || size <= 0) return;
    const Palette &pal = theme.pal;
    const uint32_t colour = o.colour ? o.colour : o.solid ? pal.glyph : pal.text, ground = o.ground ? o.ground : pal.background;
    Pen pen;
    pen.dl = dl;
    pen.origin = ImVec2(center.x - size / 2, center.y - size / 2);
    pen.k = size / 48;
    pen.w = o.stroke > 0 ? o.stroke : 1.1f + size * 0.03f;
    pen.ink = Col(colour, o.alpha);
    pen.ground = Col(ground, o.alpha);
    pen.solid = o.solid;
    pen.fine = size >= 40;
    pen.step = size >= 200 ? 1 : size >= 72 ? 2 : 4;
    Picture(pen, family);

    const float x0 = pen.origin.x, y0 = pen.origin.y;
    if (o.battery >= 0) { // top right: the cell, its cap, what is left in it
        const float level = std::min(1.0f, o.battery), t = std::max(1.0f, size * 0.022f);
        const float bx1 = x0 + size * 0.965f, bx0 = bx1 - size * 0.30f, by0 = y0 + size * 0.045f, by1 = by0 + size * 0.155f, rim = size * 0.035f;
        dl->AddRectFilled(ImVec2(bx0 - rim, by0 - rim), ImVec2(bx1 + rim + size * 0.03f, by1 + rim), pen.ground, size * 0.06f);
        dl->AddRect(ImVec2(bx0 + t / 2, by0 + t / 2), ImVec2(bx1 - t / 2, by1 - t / 2), Col(colour, o.alpha), size * 0.03f, 0, t);
        dl->AddRectFilled(ImVec2(bx1, by0 + size * 0.045f), ImVec2(bx1 + size * 0.028f, by1 - size * 0.045f), Col(colour, o.alpha), size * 0.012f);
        const float in = t + std::max(1.0f, size * 0.014f), room = bx1 - bx0 - 2 * in;
        const uint32_t tone = level <= 0.15f ? pal.bad : level <= 0.35f ? pal.warn : pal.good;
        if (level > 0) dl->AddRectFilled(ImVec2(bx0 + in, by0 + in), ImVec2(bx0 + in + std::max(room * level, size * 0.02f), by1 - in), Col(tone, o.alpha), size * 0.012f);
        if (o.charging && size >= 40) { // a bolt over it, rimmed so that it reads on the level's colour
            const ImVec2 c((bx0 + bx1) / 2, (by0 + by1) / 2);
            const float h = (by1 - by0) * 1.25f, rim_w = std::max(1.0f, size * 0.016f);
            for (int i = 0; i < 8; ++i) Bolt(dl, ImVec2(c.x + std::cos(static_cast<float>(i) * kPi / 4) * rim_w, c.y + std::sin(static_cast<float>(i) * kPi / 4) * rim_w), h, pen.ground);
            Bolt(dl, c, h, Col(colour, o.alpha));
        }
    }
    if (o.connected) { // bottom right, as an avatar's presence dot
        const ImVec2 c(x0 + size * 0.905f, y0 + size * 0.80f);
        dl->AddCircleFilled(c, size * 0.135f, pen.ground, Segments(size * 0.135f));
        dl->AddCircleFilled(c, size * 0.095f, Col(pal.good, o.alpha), Segments(size * 0.095f));
    }
    if (o.player > 0) { // bottom left
        const ImVec2 c(x0 + size * 0.115f, y0 + size * 0.79f);
        const float r = size * 0.135f;
        dl->AddCircleFilled(c, r + size * 0.035f, pen.ground, Segments(r));
        dl->AddCircleFilled(c, r, Col(pal.accent, o.alpha), Segments(r));
        const float em = size * 0.19f;
        ImFont *font = size >= 40 ? LetterFont(o.fonts, o.unit, em) : nullptr;
        if (font) {
            const char digit[2] = {static_cast<char>('0' + std::clamp(o.player, 1, 9)), 0};
            const ImVec2 ts = font->CalcTextSizeA(em * kLine, FLT_MAX, 0, digit);
            dl->AddText(font, em * kLine, ImVec2(c.x - ts.x / 2, c.y - em * kLine / 2), Col(pal.on_accent, o.alpha), digit);
        } else { // no letters (or too small for one): pips, two a row
            const int n = std::clamp(o.player, 1, 4);
            const float step = r * 0.56f, pr = r * 0.2f;
            for (int i = 0; i < n; ++i) {
                const int row = i / 2, in_row = std::min(2, n - row * 2), rows = (n + 1) / 2;
                const float px = c.x + (static_cast<float>(i % 2) - static_cast<float>(in_row - 1) / 2) * step;
                const float py = c.y + (static_cast<float>(row) - static_cast<float>(rows - 1) / 2) * step;
                dl->AddCircleFilled(ImVec2(px, py), pr, Col(pal.on_accent, o.alpha), 12);
            }
        }
    }
}

// ================================================================ the glyphs
namespace {

float Pill(float size) { return size * 68.0f / 42.0f; } // the width of a two-letter glyph

bool IsMouse(Glyph g) { return g == Glyph::MouseLeft || g == Glyph::MouseRight || g == Glyph::MouseMiddle || g == Glyph::Mouse; }

// The letters on a button; nullptr for one drawn as a picture.
const char *Lettering(PadFamily f, Glyph g) {
    const bool ps = IsPlayStation(f), sw = f == PadFamily::SwitchPro || f == PadFamily::JoyConPair;
    switch (g) {
    case Glyph::South: return ps || IsJoyCon(f) ? nullptr : sw ? "B" : "A";
    case Glyph::East: return ps || IsJoyCon(f) ? nullptr : sw ? "A" : "B";
    case Glyph::West: return ps || IsJoyCon(f) ? nullptr : sw ? "Y" : "X";
    case Glyph::North: return ps || IsJoyCon(f) ? nullptr : sw ? "X" : "Y";
    case Glyph::L1: return ps ? "L1" : sw ? "L" : IsJoyCon(f) ? "SL" : "LB";
    case Glyph::R1: return ps ? "R1" : sw ? "R" : IsJoyCon(f) ? "SR" : "RB";
    case Glyph::L2: return ps ? "L2" : sw ? "ZL" : f == PadFamily::JoyConLeft ? "L" : f == PadFamily::JoyConRight ? "R" : "LT";
    case Glyph::R2: return ps ? "R2" : sw ? "ZR" : f == PadFamily::JoyConLeft ? "ZL" : f == PadFamily::JoyConRight ? "ZR" : "RT";
    case Glyph::LStick: return "L";
    case Glyph::RStick: return "R";
    case Glyph::L3: return ps ? "L3" : IsSwitch(f) ? "L" : "LS";
    case Glyph::R3: return ps ? "R3" : IsSwitch(f) ? "R" : "RS";
    case Glyph::SL: return "SL";
    case Glyph::SR: return "SR";
    default: return nullptr;
    }
}

// The key a cap shows when the caller names none: the kit's own keys for the roles (kit.h Strings.key_names).
const char *DefaultKey(Glyph g) {
    switch (g) {
    case Glyph::South: return "Enter";
    case Glyph::East: return "Esc";
    case Glyph::West: return "X";
    case Glyph::North: return "F";
    case Glyph::L1: return "Q";
    case Glyph::R1: return "E";
    case Glyph::Start: return "F1";
    case Glyph::Select: return "F2";
    default: return "";
    }
}

int Direction(Glyph g) { // 0 up, 1 right, 2 down, 3 left; -1: not one
    switch (g) {
    case Glyph::Up: case Glyph::DpadUp: return 0;
    case Glyph::Right: case Glyph::DpadRight: return 1;
    case Glyph::Down: case Glyph::DpadDown: return 2;
    case Glyph::Left: case Glyph::DpadLeft: return 3;
    default: return -1;
    }
}

const char *KeyLabel(Glyph g, const GlyphStyle &st) { return st.label ? st.label : DefaultKey(g); }

bool Light(ImU32 c) { // of a disc: its coloured letters are then the dark ones
    const float r = static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF), g = static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF), b = static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF);
    return 0.299f * r + 0.587f * g + 0.114f * b > 140;
}

// The usual colour of a face button (0: none): Xbox's letters, PlayStation's shapes; a pair each, for a dark and for
// a light disc.
uint32_t FaceColour(PadFamily f, Glyph g, bool on_light) {
    const int i = g == Glyph::South ? 0 : g == Glyph::East ? 1 : g == Glyph::West ? 2 : g == Glyph::North ? 3 : -1;
    if (i < 0) return 0;
    static const uint32_t xbox[2][4] = {{0xFF7DDB5B, 0xFFFF6A5E, 0xFF5CABFF, 0xFFFFCB3D}, {0xFF1B7A2A, 0xFFC4261C, 0xFF1A5DC2, 0xFF8F5C00}};
    static const uint32_t ps[2][4] = {{0xFF8FB8FF, 0xFFFF6A5E, 0xFFFF8FE8, 0xFF52DDAE}, {0xFF2F55B8, 0xFFC4261C, 0xFFB02E97, 0xFF0A7A60}};
    if (f == PadFamily::Xbox || f == PadFamily::Xbox360) return xbox[on_light][i];
    if (IsPlayStation(f)) return ps[on_light][i];
    return 0;
}

struct Brush {
    ImDrawList *dl = nullptr;
    ImVec2 c;
    float size = 42, u = 1; // u: a pixel of the 42-high design
    ImU32 fill = 0, ink = 0;
    const GlyphStyle *st = nullptr;

    ImVec2 At(float x, float y) const { return ImVec2(c.x + x * u, c.y + y * u); }
    void Base(float w) const { dl->AddRectFilled(ImVec2(c.x - w / 2, c.y - size / 2), ImVec2(c.x + w / 2, c.y + size / 2), fill, size / 2); }
    float TextWidth(const char *t, float em) const {
        ImFont *font = LetterFont(st->fonts, st->unit, em * u);
        return font && t && *t ? font->CalcTextSizeA(em * u * kLine, FLT_MAX, 0, t).x : 0;
    }
    void Letter(const char *t, float em, ImU32 col, float dy = 0) const {
        ImFont *font = LetterFont(st->fonts, st->unit, em * u);
        if (!font || !t || !*t) return;
        const float px = em * u * kLine;
        const ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, 0, t);
        dl->AddText(font, px, ImVec2(c.x - ts.x / 2, c.y + dy * u - px / 2), col, t);
    }
    void Line(float x0, float y0, float x1, float y1, float w, ImU32 col) const { RoundLine(dl, At(x0, y0), At(x1, y1), col, w * u); }
    // A filled arrow head pointing `dir` (0 up, 1 right, 2 down, 3 left): `tip` and `base` from the centre, `half` wide.
    void Arrow(int dir, float tip, float base, float half, ImU32 col) const {
        const float s[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
        const float ax = s[dir][0], ay = s[dir][1];
        dl->AddTriangleFilled(At(ax * tip, ay * tip), At(ax * base - ay * half, ay * base + ax * half), At(ax * base + ay * half, ay * base - ax * half), col);
    }
    void Bars(int n, float half, float gap, float w) const { // the menu's lines
        for (int i = 0; i < n; ++i) {
            const float y = (static_cast<float>(i) - static_cast<float>(n - 1) / 2) * gap;
            dl->AddLine(At(-half, y), At(half, y), ink, w * u);
        }
    }
    void Capsule(float cy, float hw, float hh) const { dl->AddRect(At(-hw, cy - hh), At(hw, cy + hh), ink, hw * u, 0, 2.8f * u); }
};

void KeyCap(const Brush &b, float w, const char *label, int dir) {
    const float half = 1.25f * b.u; // the outline, 2.5 wide, inside the edge
    b.dl->AddRect(ImVec2(b.c.x - w / 2 + half, b.c.y - b.size / 2 + half), ImVec2(b.c.x + w / 2 - half, b.c.y + b.size / 2 - half), b.fill, (9 - 1.25f) * b.u, 0, 2.5f * b.u);
    if (label && *label) b.Letter(label, 22, b.fill);
    else if (dir >= 0) b.Arrow(dir, 8, -6, 8.5f, b.fill);
}

void MouseGlyph(const Brush &b, Glyph g) {
    const float hw = 12.5f, top = -19.5f, bottom = 19.5f, split = -3, w = 2.5f * b.u;
    b.dl->AddRect(b.At(-hw, top), b.At(hw, bottom), b.fill, hw * b.u, 0, w);
    if (g == Glyph::MouseLeft || g == Glyph::MouseRight) { // the button, filled: a quarter of the round top
        const float r = hw * b.u, side = g == Glyph::MouseLeft ? -1.0f : 1.0f;
        const ImVec2 arc = b.At(0, top + hw);
        b.dl->PathLineTo(b.At(0, split));
        b.dl->PathLineTo(b.At(0, top));
        if (side < 0) b.dl->PathArcTo(arc, r, -kPi / 2, -kPi, 16);
        else b.dl->PathArcTo(arc, r, -kPi / 2, 0, 16);
        b.dl->PathLineTo(b.At(side * hw, split));
        b.dl->PathFillConvex(b.fill);
    }
    b.dl->AddLine(b.At(-hw, split), b.At(hw, split), b.fill, w * 0.8f);
    if (g == Glyph::MouseMiddle) {
        b.dl->AddRectFilled(b.At(-3.6f, top + 4), b.At(3.6f, split + 3.5f), b.fill, 3.6f * b.u);
    } else {
        b.dl->AddLine(b.At(0, top), b.At(0, split), b.fill, w * 0.8f);
    }
}

// PlayStation's face buttons: outlines, 3 wide, round ends and corners.
void Shape(const Brush &b, Glyph g, ImU32 col) {
    const float w = 3 * b.u;
    switch (g) {
    case Glyph::South:
        b.Line(-8, -8, 8, 8, 3, col);
        b.Line(-8, 8, 8, -8, 3, col);
        break;
    case Glyph::East: b.dl->AddCircle(b.c, 9.5f * b.u, col, Segments(9.5f * b.u), w); break;
    case Glyph::West: b.dl->AddRect(b.At(-8.5f, -8.5f), b.At(8.5f, 8.5f), col, 1.2f * b.u, 0, w); break;
    default: {
        const ImVec2 p[3] = {b.At(0, -10.5f), b.At(10.5f, 7.5f), b.At(-10.5f, 7.5f)};
        b.dl->AddPolyline(p, 3, col, ImDrawFlags_Closed, w);
        for (const ImVec2 &q : p) b.dl->AddCircleFilled(q, w / 2, col, 12);
        break;
    }
    }
}

// One Joy-Con's four buttons, the one meant filled.
void Diamond(const Brush &b, Glyph g) {
    const struct {
        Glyph glyph;
        float x, y;
    } at[4] = {{Glyph::South, 0, 1}, {Glyph::East, 1, 0}, {Glyph::West, -1, 0}, {Glyph::North, 0, -1}};
    const float d = 12.6f, r = 6.6f * b.u;
    for (const auto &o : at) {
        if (o.glyph == g) b.dl->AddCircleFilled(b.At(o.x * d, o.y * d), r, b.fill, Segments(r));
        else b.dl->AddCircle(b.At(o.x * d, o.y * d), r - 1.1f * b.u, b.fill, Segments(r), 2.2f * b.u);
    }
}

void StickGlyph(const Brush &b, const char *letter, bool pressed) {
    b.dl->AddCircle(b.c, b.size / 2 - 1.5f * b.u, b.fill, Segments(b.size / 2), 3 * b.u);
    b.dl->AddCircleFilled(b.c, b.size / 2 - 6.5f * b.u, b.fill, Segments(b.size / 2));
    if (!pressed) {
        b.Letter(letter, 22, b.ink);
        return;
    }
    b.Letter(letter, 18, b.ink, -3.5f); // pressed: an arrow head pointing down under the letter
    b.Arrow(2, 12.5f, 7.5f, 4.6f, b.ink);
}

} // namespace

float ButtonGlyphWidth(PadFamily family, Glyph glyph, float size, const GlyphStyle &style) {
    if (glyph == Glyph::None || glyph == Glyph::Count) return 0;
    if (IsMouse(glyph)) return size;
    const float u = size / 42;
    if (family == PadFamily::Keyboard) {
        const char *label = KeyLabel(glyph, style);
        Brush b;
        b.u = u, b.st = &style;
        return *label ? std::max(size, b.TextWidth(label, 22) + 26 * u) : size;
    }
    if (glyph == Glyph::Touchpad) return Pill(size);
    if (glyph == Glyph::L3 || glyph == Glyph::R3 || glyph == Glyph::LStick || glyph == Glyph::RStick) return size;
    const char *letters = Lettering(family, glyph);
    return letters && letters[1] ? Pill(size) : size; // a pill for two letters, a disc for one
}

float DrawButtonGlyph(ImDrawList *dl, PadFamily family, Glyph glyph, ImVec2 center, float size, const Theme &theme, const GlyphStyle &style) {
    const float w = ButtonGlyphWidth(family, glyph, size, style);
    if (!dl || w <= 0 || size <= 0) return w;
    Brush b;
    b.dl = dl, b.c = center, b.size = size, b.u = size / 42, b.st = &style;
    b.fill = style.fill ? style.fill : Col(theme.pal.glyph, style.alpha);
    b.ink = style.ink ? style.ink : Col(theme.pal.on_glyph, style.alpha);

    if (IsMouse(glyph)) {
        MouseGlyph(b, glyph);
        return w;
    }
    if (family == PadFamily::Keyboard) {
        KeyCap(b, w, KeyLabel(glyph, style), Direction(glyph));
        return w;
    }
    const bool ps = IsPlayStation(family), sw = IsSwitch(family);
    const int dir = Direction(glyph);
    switch (glyph) {
    case Glyph::South: case Glyph::East: case Glyph::West: case Glyph::North: {
        if (IsJoyCon(family)) {
            Diamond(b, glyph);
            break;
        }
        b.Base(w);
        const uint32_t usual = style.colour ? FaceColour(family, glyph, Light(b.fill)) : 0;
        const ImU32 col = usual ? Col(usual, style.alpha) : b.ink;
        if (ps) Shape(b, glyph, col);
        else b.Letter(Lettering(family, glyph), 26, col);
        break;
    }
    case Glyph::L1: case Glyph::R1: case Glyph::L2: case Glyph::R2: case Glyph::SL: case Glyph::SR: {
        const char *t = Lettering(family, glyph);
        b.Base(w);
        b.Letter(t, t[1] ? 22 : 26, b.ink);
        break;
    }
    case Glyph::LStick: case Glyph::RStick: StickGlyph(b, Lettering(family, glyph), false); break;
    case Glyph::L3: case Glyph::R3:
        if (sw) {
            StickGlyph(b, Lettering(family, glyph), true);
        } else {
            b.Base(w);
            b.Letter(Lettering(family, glyph), 22, b.ink);
        }
        break;
    case Glyph::Up: case Glyph::Down: case Glyph::Left: case Glyph::Right:
        b.Base(w);
        b.Arrow(dir, 10, -7, 10, b.ink);
        break;
    case Glyph::DpadUp: case Glyph::DpadDown: case Glyph::DpadLeft: case Glyph::DpadRight: case Glyph::Dpad:
        dl->AddRectFilled(b.At(-20, -7), b.At(20, 7), b.fill, 3 * b.u);
        dl->AddRectFilled(b.At(-7, -20), b.At(7, 20), b.fill, 3 * b.u);
        if (dir >= 0) { // the arm meant, in the ink
            const float s[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
            const float ax = s[dir][0], ay = s[dir][1], mx = ax * 12.5f, my = ay * 12.5f, hx = ax != 0 ? 5.0f : 4.2f, hy = ay != 0 ? 5.0f : 4.2f;
            dl->AddRectFilled(b.At(mx - hx, my - hy), b.At(mx + hx, my + hy), b.ink, 1.6f * b.u);
        }
        break;
    case Glyph::Start:
        b.Base(w);
        if (sw) { // plus (a left Joy-Con has only its minus)
            b.Line(-9, 0, 9, 0, 3.6f, b.ink);
            if (family != PadFamily::JoyConLeft) b.Line(0, -9, 0, 9, 3.6f, b.ink);
        } else if (family == PadFamily::Xbox360 || family == PadFamily::PS3) { // Start: a small head in a ring (not a direction)
            dl->AddCircle(center, 13.5f * b.u, b.ink, Segments(13.5f * b.u), 2.4f * b.u);
            b.Arrow(1, 7.5f, -4, 6.5f, b.ink);
        } else { // Menu, Options: three lines
            b.Bars(3, 9, 7, 3.2f);
        }
        break;
    case Glyph::Select:
        b.Base(w);
        if (sw) { // minus (a right Joy-Con has only its plus)
            b.Line(-9, 0, 9, 0, 3.6f, b.ink);
            if (family == PadFamily::JoyConRight) b.Line(0, -9, 0, 9, 3.6f, b.ink);
        } else if (family == PadFamily::Xbox360) { // Back
            dl->AddCircle(center, 13.5f * b.u, b.ink, Segments(13.5f * b.u), 2.4f * b.u);
            b.Arrow(3, 7.5f, -4, 6.5f, b.ink);
        } else if (family == PadFamily::PS3) { // Select: a flat bar
            dl->AddRectFilled(b.At(-9, -5), b.At(9, 5), b.ink, 1.5f * b.u);
        } else if (ps) { // Share, Create: the small button with rays over it
            b.Capsule(4, 5, 7.5f);
            b.Line(-7.5f, -6.5f, -10.5f, -10.5f, 2.4f, b.ink);
            b.Line(0, -8, 0, -13, 2.4f, b.ink);
            b.Line(7.5f, -6.5f, 10.5f, -10.5f, 2.4f, b.ink);
        } else { // View: two windows, one over the other
            dl->AddRect(b.At(-4, -10), b.At(9, 1), b.ink, 2 * b.u, 0, 2.6f * b.u);
            dl->AddRectFilled(b.At(-9, -3), b.At(4, 8), b.fill, 2 * b.u);
            dl->AddRect(b.At(-9, -3), b.At(4, 8), b.ink, 2 * b.u, 0, 2.6f * b.u);
        }
        break;
    case Glyph::Home: // a house on a disc: no maker's mark
        b.Base(w);
        DrawIcon(dl, "home", b.At(-13, -13.5f), 26 * b.u, b.ink, 2.4f);
        break;
    case Glyph::Capture:
        b.Base(w);
        if (sw) { // a square with a dot
            dl->AddRect(b.At(-9, -9), b.At(9, 9), b.ink, 3 * b.u, 0, 2.6f * b.u);
            dl->AddCircleFilled(b.c, 4.2f * b.u, b.ink, 16);
        } else { // share: an arrow out of a tray
            b.Line(-8.5f, 3, -8.5f, 9.5f, 2.8f, b.ink);
            b.Line(-8.5f, 9.5f, 8.5f, 9.5f, 2.8f, b.ink);
            b.Line(8.5f, 9.5f, 8.5f, 3, 2.8f, b.ink);
            b.Line(0, 4, 0, -10, 2.8f, b.ink);
            b.Line(-5, -5, 0, -10, 2.8f, b.ink);
            b.Line(5, -5, 0, -10, 2.8f, b.ink);
        }
        break;
    case Glyph::Touchpad: // its plate, and a touch on it
        dl->AddRectFilled(ImVec2(center.x - w / 2, center.y - 15 * b.u), ImVec2(center.x + w / 2, center.y + 15 * b.u), b.fill, 8 * b.u);
        dl->AddCircle(center, 7 * b.u, b.ink, 24, 2.2f * b.u);
        dl->AddCircleFilled(center, 2.4f * b.u, b.ink, 12);
        break;
    default: break;
    }
    return w;
}

} // namespace kit
