// The UI kit's controllers: a picture of each common family (line drawing or solid, at any size) and the glyphs of
// their buttons, in the look of the hint bar (a disc in the glyph colour with the button's label in the ink colour).
// The drawings are this kit's own: generic shapes, no maker's logo or lettering, nothing copied from another project.
// The way a family and a layout are chosen follows MKWMP's launcher (github.com/anarqz/mkwmp,
// launcher/src/Mkwmp.App/Input/PadLayout.cs and Controls/Display.cs HintGlyph, commit 77bbef6, released under MIT in
// this repo by its author) and this repo's ui/glyphs/glyphs.c (MKW_BUTTON_ICONS, MKW_PAD_LAYOUT).
//
// Pure like the rest of the kit: no SDL here. A host maps SDL's gamepad type with PadFamilyFromSdlType (the numbers
// of SDL3's SDL_GamepadType are written out in kit_pads.cpp) and sets it on the Ui (kit.h SetPadFamily).
#pragma once

#include <cstdint>

#include "imgui.h"

#include "kit_input.h"
#include "kit_text.h"
#include "kit_theme.h"

namespace kit {

enum class PadFamily : uint8_t {
    Generic,     // an unknown controller: a plain pad, Xbox letters
    Xbox,        // Xbox One and Series
    Xbox360,     // its d-pad is a disc; Start and Back instead of Menu and View
    PS3,
    PS4,         // with the touchpad
    PS5,
    SwitchPro,
    JoyConLeft,  // one Joy-Con held sideways
    JoyConRight,
    JoyConPair,
    Keyboard,    // key caps and mouse buttons
    Count
};

// A short name ("Xbox 360", "Joy-Con (L)"...), for a list or a gallery; not translated.
const char *PadFamilyName(PadFamily family);

// The family of an SDL3 SDL_GamepadType, given as its number (the kit includes no SDL): 0 UNKNOWN and 1 STANDARD
// are Generic, 2 XBOX360, 3 XBOXONE, 4 PS3, 5 PS4, 6 PS5, 7 NINTENDO_SWITCH_PRO, 8 NINTENDO_SWITCH_JOYCON_LEFT,
// 9 NINTENDO_SWITCH_JOYCON_RIGHT, 10 NINTENDO_SWITCH_JOYCON_PAIR; 11 GAMECUBE, 12 STEAM and anything else are Generic.
PadFamily PadFamilyFromSdlType(int sdl_gamepad_type);

// Which face button accepts: the game's pad_layout (MKW_PAD_LAYOUT), as the launcher's FaceLayout.
enum class FaceLayout : uint8_t {
    SouthAccepts, // "xbox": the bottom button accepts, the right one goes back
    EastAccepts,  // "nintendo": the right button accepts, the bottom one goes back
};
// The layout pad_layout = auto gives a family: EastAccepts for the Switch ones (their right button is labelled A).
FaceLayout DefaultFaceLayout(PadFamily family);

// A button by where it is on the controller; each family labels it its own way.
enum class Glyph : uint8_t {
    None,
    South, East, West, North,                     // the face buttons
    L1, R1, L2, R2,                               // shoulders (LB RB, L1 R1, L R) and triggers (LT RT, L2 R2, ZL ZR)
    LStick, RStick,                               // a stick, moved
    L3, R3,                                       // a stick, pressed
    DpadUp, DpadDown, DpadLeft, DpadRight, Dpad,  // the d-pad with one arm marked; the whole d-pad
    Up, Down, Left, Right,                        // a direction, whatever gives it (d-pad or stick): the hint bar's arrows
    Start, Select,                                // the right and the left centre button: Menu / View, Options / Share or Create, + / -
    Home, Capture, Touchpad,
    SL, SR,                                       // a Joy-Con's rail buttons
    MouseLeft, MouseRight, MouseMiddle, Mouse,    // the same picture in every family
    Count
};

// The button that gives a role with a layout (the launcher's PadLayout.ToRole, the other way round): Accept is East
// with EastAccepts and South otherwise, Back the other of the two; X is North / West, Y is West / North; LB and RB
// are L1 and R1; the directions are Up .. Right.
Glyph GlyphFor(Pad role, FaceLayout layout);

struct GlyphStyle {
    const FontSet *fonts = nullptr; // the letters' (Nunito ExtraBold); none: lettered glyphs keep their shape, without the letter
    float unit = 0;                 // pixels per stage unit, to pick the font's bake; 0: the font set's own scale
    ImU32 fill = 0, ink = 0;        // the disc and what is on it; 0: the theme's glyph and on_glyph
    bool colour = false;            // Xbox letters and PlayStation shapes in their usual colours (else one ink, as the launcher)
    float alpha = 1;                // over the theme's colours and the usual ones (not over `fill` and `ink` given here)
    const char *label = nullptr;    // Keyboard: the key's name on the cap
};

// The width of a glyph `size` pixels high: `size` for a disc, 68 / 42 of it for a pill (two-letter shoulders, SL, SR,
// the touchpad), the text's for a key cap.
float ButtonGlyphWidth(PadFamily family, Glyph glyph, float size, const GlyphStyle &style = GlyphStyle());
// Draws it centred on `center`; returns its width. Glyph::None draws nothing.
float DrawButtonGlyph(ImDrawList *dl, PadFamily family, Glyph glyph, ImVec2 center, float size, const Theme &theme, const GlyphStyle &style = GlyphStyle());

struct PadPictureOptions {
    bool solid = false;     // the body filled and its buttons cut out of it (the hint bar's picture); else a line drawing
    uint32_t colour = 0;    // 0xAARRGGBB; 0: the theme's text (a line drawing) or glyph colour (solid)
    uint32_t ground = 0;    // what it is drawn on (a solid picture's cut-outs, the rim of the marks below); 0: the theme's background
    float stroke = 0;       // the line's width in pixels; 0: from the size
    float alpha = 1;
    bool connected = false; // a green dot at the bottom right
    int player = 0;         // 1..8: a numbered badge at the bottom left (with `fonts`; without, as many pips)
    float battery = -1;     // 0..1: a battery at the top right, in the good / warning / bad colour; below 0: none
    bool charging = false;  // ... with a bolt on it
    const FontSet *fonts = nullptr;
    float unit = 0;         // as GlyphStyle.unit
};

// The controller of a family in a square box of `size` pixels centred on `center`. Under 40 pixels it is drawn with
// less in it (the body, the sticks, the d-pad, the buttons), so that it still reads at 24.
void DrawPadPicture(ImDrawList *dl, PadFamily family, ImVec2 center, float size, const Theme &theme, const PadPictureOptions &options = PadPictureOptions());

} // namespace kit
