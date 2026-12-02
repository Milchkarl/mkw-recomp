// The start screen's input for the kit (shell_input.h).
#include "shell_input.h"

#include <algorithm>

extern "C" {
#include "cfg.h"
#include "input.h"
#include "input_map.h"
}

namespace shell {

namespace {

using kit::Bit;
using kit::Pad;

// A key as a button, 0 for none. The names shown for them are the kit's (kit::Strings.key_names).
uint32_t KeyButton(SDL_Scancode sc, bool typing) {
    switch (sc) {
    case SDL_SCANCODE_UP: return Bit(Pad::Up);
    case SDL_SCANCODE_DOWN: return Bit(Pad::Down);
    case SDL_SCANCODE_LEFT: return Bit(Pad::Left);
    case SDL_SCANCODE_RIGHT: return Bit(Pad::Right);
    default: break;
    }
    if (typing) return 0;
    switch (sc) {
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
    case SDL_SCANCODE_SPACE: return Bit(Pad::Accept);
    case SDL_SCANCODE_ESCAPE:
    case SDL_SCANCODE_BACKSPACE: return Bit(Pad::Back);
    case SDL_SCANCODE_X: return Bit(Pad::X);
    case SDL_SCANCODE_F: return Bit(Pad::Y);
    case SDL_SCANCODE_Q: return Bit(Pad::LB);
    case SDL_SCANCODE_E: return Bit(Pad::RB);
    case SDL_SCANCODE_F1: return Bit(Pad::Start);
    case SDL_SCANCODE_F2: return Bit(Pad::Select);
    default: return 0;
    }
}

float Axis(SDL_Gamepad *g, SDL_GamepadAxis axis) {
    const float v = static_cast<float>(SDL_GetGamepadAxis(g, axis)) / 32767.0f;
    return std::clamp(v, -1.0f, 1.0f);
}

} // namespace

InputMap::InputMap(bool gamepads) {
    if (!gamepads) return; // the in-game overlay: the game's own input has the controllers and SDL's settings
    // a finger is the pointer through its own events: SDL's copies of them as mouse events would press twice
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    Pads();
}

InputMap::~InputMap() {
    for (SDL_Gamepad *&g : pads_)
        if (g) SDL_CloseGamepad(g), g = nullptr;
}

void InputMap::Pads() {
    input_wheel_map(); // a wheel SDL has no mapping for, as a gamepad (#488)
    for (SDL_Gamepad *&g : pads_)
        if (g) SDL_CloseGamepad(g), g = nullptr;
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n && i < kPads; i++) {
        pads_[i] = SDL_OpenGamepad(ids[i]);
        east_a_[i] = pads_[i] && SDL_GetGamepadButtonLabel(pads_[i], SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_A;
    }
    SDL_free(ids);
}

void InputMap::Event(const SDL_Event &e) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
        if (typing_ && !e.key.repeat) {
            // the on-screen keyboard's field takes what a HID usage can say (kit_input.h KeyPress)
            const uint32_t hid = static_cast<uint32_t>(e.key.scancode);
            if ((hid >= 4 && hid <= 42) || hid == 44 || hid == 45 || (hid >= 88 && hid <= 98)) keys_.push_back({hid, (e.key.mod & SDL_KMOD_SHIFT) != 0});
        } else if (typing_ && e.key.scancode == SDL_SCANCODE_BACKSPACE) {
            keys_.push_back({42, false}); // held: it repeats
        }
        const uint32_t b = KeyButton(e.key.scancode, typing_);
        if (b && !e.key.repeat) key_pressed_ |= b; // the kit repeats a held direction itself
        key_held_ |= b;
        break;
    }
    case SDL_EVENT_KEY_UP: key_held_ &= ~KeyButton(e.key.scancode, false); break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: key_held_ = 0; break; // the key ups went to another window
    case SDL_EVENT_MOUSE_MOTION:
        if (finger_down_) break;
        x_ = e.motion.x, y_ = e.motion.y;
        pointer_valid_ = true, touch_ = false;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (finger_down_) break;
        const bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        x_ = e.button.x, y_ = e.button.y;
        pointer_valid_ = true, touch_ = false;
        if (e.button.button == SDL_BUTTON_LEFT) {
            if (down && !pointer_down_) pressed_ = true;
            if (!down && pointer_down_) released_ = true;
            pointer_down_ = down;
        } else if (e.button.button == SDL_BUTTON_X1 && down) {
            back_ = true;
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL: wheel_ += e.wheel.y; break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        if (!pointer_down_ && !touch_) pointer_valid_ = false;
        break;
    case SDL_EVENT_FINGER_DOWN:
        if (finger_down_) break; // one finger: the others are not the pointer
        finger_ = e.tfinger.fingerID, finger_down_ = true;
        x_ = e.tfinger.x, y_ = e.tfinger.y;
        pointer_valid_ = true, touch_ = true, finger_gone_ = false;
        if (!pointer_down_) pressed_ = true;
        pointer_down_ = true;
        break;
    case SDL_EVENT_FINGER_MOTION:
        if (finger_down_ && e.tfinger.fingerID == finger_) x_ = e.tfinger.x, y_ = e.tfinger.y;
        break;
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        if (!finger_down_ || e.tfinger.fingerID != finger_) break;
        x_ = e.tfinger.x, y_ = e.tfinger.y;
        finger_down_ = false;
        if (pointer_down_) released_ = true;
        pointer_down_ = false;
        finger_gone_ = true;
        break;
    default: break;
    }
}

kit::Input InputMap::Take(bool typing) {
    kit::Input in;
    in.now_ms = SDL_GetTicks();
    if (last_ms_ && in.now_ms > last_ms_) in.dt = std::min(0.1f, static_cast<float>(in.now_ms - last_ms_) / 1000.0f);
    last_ms_ = in.now_ms;

    // the controllers: every pad drives the start screen, each by its own labels
    uint32_t held = 0;
    float sx = 0, sy = 0, scroll = 0;
    const char *setting = cfg_value("MKW_PAD_LAYOUT");
    for (int i = 0; i < kPads; i++) {
        SDL_Gamepad *g = pads_[i];
        if (!g) continue;
        in.pad_present = true;
        const bool nintendo = input_pad_layout_pick(setting, east_a_[i]) == PAD_LAYOUT_NINTENDO;
        nintendo_[i] = nintendo;
        const uint32_t before = held;
        const auto on = [g](SDL_GamepadButton b) { return SDL_GetGamepadButton(g, b); };
        if (on(SDL_GAMEPAD_BUTTON_DPAD_UP)) held |= Bit(Pad::Up);
        if (on(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) held |= Bit(Pad::Down);
        if (on(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) held |= Bit(Pad::Left);
        if (on(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) held |= Bit(Pad::Right);
        if (on(nintendo ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH)) held |= Bit(Pad::Accept);
        if (on(nintendo ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST)) held |= Bit(Pad::Back);
        if (on(nintendo ? SDL_GAMEPAD_BUTTON_NORTH : SDL_GAMEPAD_BUTTON_WEST)) held |= Bit(Pad::X);
        if (on(nintendo ? SDL_GAMEPAD_BUTTON_WEST : SDL_GAMEPAD_BUTTON_NORTH)) held |= Bit(Pad::Y);
        if (on(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) held |= Bit(Pad::LB);
        if (on(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) held |= Bit(Pad::RB);
        if (on(SDL_GAMEPAD_BUTTON_START)) held |= Bit(Pad::Start);
        if (on(SDL_GAMEPAD_BUTTON_BACK)) held |= Bit(Pad::Select);
        if ((held & ~before) & ~pad_held_) last_pad_ = i; // a new press on this pad: the glyphs follow it
        const float lx = Axis(g, SDL_GAMEPAD_AXIS_LEFTX), ly = -Axis(g, SDL_GAMEPAD_AXIS_LEFTY), ry = -Axis(g, SDL_GAMEPAD_AXIS_RIGHTY);
        if (lx * lx + ly * ly > sx * sx + sy * sy) sx = lx, sy = ly;
        if (ry * ry > scroll * scroll) scroll = ry;
    }
    const uint32_t pad_pressed = held & ~pad_held_;
    pad_held_ = held;
    in.pressed = pad_pressed | key_pressed_;
    in.held = held | key_held_;
    in.from_keyboard = key_pressed_ != 0 && pad_pressed == 0;
    in.stick_x = sx, in.stick_y = sy;
    in.scroll_y = scroll * scroll > 0.04f ? scroll : 0; // a stick at rest is not at 0
    in.keys.swap(keys_);

    in.pointer_valid = pointer_valid_;
    in.pointer_x = x_, in.pointer_y = y_;
    in.pointer_down = pointer_down_;
    in.pointer_pressed = pressed_, in.pointer_released = released_;
    in.pointer_touch = touch_;
    in.pointer_back = back_;
    in.wheel = wheel_;

    key_pressed_ = 0;
    keys_.clear();
    pressed_ = released_ = back_ = false;
    wheel_ = 0;
    if (finger_gone_) pointer_valid_ = false, finger_gone_ = false; // this frame had its release; the finger is gone
    if (typing != typing_) key_held_ = 0;                            // a key held across the change is not a button
    typing_ = typing;
    return in;
}

kit::PadFamily InputMap::Family() const {
    int i = last_pad_ >= 0 && last_pad_ < kPads && pads_[last_pad_] ? last_pad_ : -1;
    for (int k = 0; i < 0 && k < kPads; k++)
        if (pads_[k]) i = k;
    return i < 0 ? kit::PadFamily::Generic : kit::PadFamilyFromSdlType(static_cast<int>(SDL_GetGamepadType(pads_[i])));
}

kit::FaceLayout InputMap::Layout() const {
    int i = last_pad_ >= 0 && last_pad_ < kPads && pads_[last_pad_] ? last_pad_ : -1;
    for (int k = 0; i < 0 && k < kPads; k++)
        if (pads_[k]) i = k;
    return i >= 0 && nintendo_[i] ? kit::FaceLayout::EastAccepts : kit::FaceLayout::SouthAccepts;
}

} // namespace shell
