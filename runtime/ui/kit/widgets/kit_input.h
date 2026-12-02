// What a host feeds the UI kit each frame: the controller's buttons by role, the sticks, one pointer (mouse or
// touch) and typed keys. The kit knows no SDL and no window: the start screen and the in-game overlay fill this from
// their own events (which physical button is A or B, per controller layout, is the host's decision).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace kit {

// A controller button by what it does. Keyboard equivalents are the host's: arrows, Enter / Space (Accept),
// Esc / Backspace (Back), and whatever it maps to the others.
enum class Pad : uint8_t { Up, Down, Left, Right, Accept, Back, X, Y, LB, RB, Start, Select, Count };
constexpr uint32_t Bit(Pad b) { return 1u << static_cast<unsigned>(b); }

// What the player touched last: decides the hint glyphs, the hover fills and whether the focus follows the pointer.
enum class Hands : uint8_t { Gamepad, Keyboard, Mouse, Touch };

// A key for the on-screen keyboard's field, as a USB HID usage (a-z 4..29, 1-9 30..38, 0 39, Enter 40, Esc 41,
// Backspace 42, Space 44, - 45, keypad Enter 88, keypad 1-9 89..97, keypad 0 98).
struct KeyPress {
    uint32_t hid = 0;
    bool shift = false;
};

struct Input {
    uint64_t now_ms = 0; // the host's clock; the kit has none of its own
    float dt = 0;        // seconds since the last frame; 0: the kit takes it from now_ms

    // Buttons: `pressed` are those that went down since the last frame, `held` those down now. The kit repeats a
    // held direction itself (340 ms, then 95 ms easing to 48 ms).
    uint32_t pressed = 0, held = 0;
    bool from_keyboard = false; // the buttons above came from keys, not a controller
    bool pad_present = false;   // a controller is connected (the hint bar's dot)
    float stick_x = 0, stick_y = 0; // left stick, -1..1, up and right positive: moves the focus past 0.55
    float scroll_y = 0;             // right stick, -1..1, up positive: scrolls the pane in front

    // One pointer, in pixels of the target. Touch is a pointer too: a press that stays within the slop is a tap and
    // acts on release, a longer movement is a drag (it scrolls, and clicks nothing).
    bool pointer_valid = false; // the position is known (false: no mouse here, or the finger is up and gone)
    float pointer_x = 0, pointer_y = 0;
    bool pointer_down = false;                                // held now
    bool pointer_pressed = false, pointer_released = false;   // edges since the last frame (a tap inside one frame sets both)
    bool pointer_touch = false;                               // a finger, not a mouse: no hover
    bool pointer_back = false;                                // the mouse's back button
    float wheel = 0;                                          // notches, away from the user positive

    std::vector<KeyPress> keys; // typed on a physical keyboard, for the on-screen keyboard's field
};

} // namespace kit
