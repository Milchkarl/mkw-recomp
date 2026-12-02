// The start screen's input for the kit (shell_input.cpp): SDL's events and gamepads turned into one kit::Input a
// frame. The controller's buttons go by the game's own layout (MKW_PAD_LAYOUT, input/input_map.h: with "auto" a pad
// that labels its east button A confirms with it, as on the console), the keyboard by fixed keys, the mouse and one
// finger are the pointer (a tap acts on release, a drag scrolls: the kit's rule).
#pragma once

#include <SDL3/SDL.h>

#include "kit_input.h"
#include "kit_pads.h"

namespace shell {

class InputMap {
  public:
    // gamepads false: the keyboard, the mouse and a finger only, and no setting of SDL's touched. For the in-game
    // overlay (ui/overlay), whose controller is the game's own (input.h): it adds that pad's buttons to what Take gives.
    explicit InputMap(bool gamepads = true);
    ~InputMap();
    InputMap(const InputMap &) = delete;
    InputMap &operator=(const InputMap &) = delete;

    // An event of the window, its coordinates already the renderer's (SDL_ConvertEventToRenderCoordinates).
    void Event(const SDL_Event &e);
    // Gamepads came or went: the first eight are held open.
    void Pads();
    // The frame's input and a fresh start for the next. typing: the kit's on-screen keyboard is up, so letters,
    // digits, Space, Enter, Esc and Backspace are typed keys and not buttons.
    kit::Input Take(bool typing);
    SDL_Gamepad *Pad(int i) const { return i >= 0 && i < kPads ? pads_[i] : nullptr; }
    // The controller pressed last (else the first one open): its family for the glyphs and the pictures, and which
    // face button confirms on it (MKW_PAD_LAYOUT as Take reads it). Generic with no pad.
    kit::PadFamily Family() const;
    kit::FaceLayout Layout() const;

  private:
    enum { kPads = 8 };
    SDL_Gamepad *pads_[kPads] = {};
    bool east_a_[kPads] = {};
    bool nintendo_[kPads] = {}; // the pad confirms with its east button (Take)
    int last_pad_ = -1;         // the pad that pressed a button last
    uint32_t key_pressed_ = 0, key_held_ = 0; // buttons from keys
    uint32_t pad_held_ = 0;                   // buttons the pads held last frame
    std::vector<kit::KeyPress> keys_;
    bool typing_ = false;
    bool pointer_valid_ = false, pointer_down_ = false, pressed_ = false, released_ = false, touch_ = false, back_ = false;
    bool finger_gone_ = false; // the finger lifted: no position from the next frame on
    float x_ = 0, y_ = 0, wheel_ = 0;
    SDL_FingerID finger_ = 0;
    bool finger_down_ = false;
    uint64_t last_ms_ = 0;
};

} // namespace shell
