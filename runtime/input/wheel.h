// Racing wheels (wheel.c, wheel_ffb.c): a wheel SDL knows (SDL_JOYSTICK_TYPE_WHEEL, or one SDL maps as a gamepad whose
// joystick says it is a wheel) steers with its angle, not as a stick; its pedals, once calibrated in the menu (Controls,
// Wheel), drive accelerate and brake; force feedback plays the road (wheel_feel) and the game's own rumble.
#pragma once
#include <stdint.h>

typedef struct SDL_Gamepad SDL_Gamepad;

// MKW_WHEEL is on and g is a wheel: input.c then reads it with wheel_read. Under input.c's lock.
int wheel_is(SDL_Gamepad *g);
// Player player's wheel to the game: the steering over the left stick's x, the pedals and the clutch as buttons (Switch
// bits, input.h) on top of what the gamepad mapping gave. Under input.c's lock, from the poll of that player.
void wheel_read(SDL_Gamepad *g, int player, uint64_t *buttons, int32_t sl[2]);
// 1 when the gamepad button (SDL_GamepadButton) is mapped from a raw button the calibration made a paddle: input.c drops
// the mapping's use of it, so the paddle does only what WHEEL_PADDLE_*_ACTION says. Under input.c's lock.
int wheel_claims_button(SDL_Gamepad *g, int button);

// The wheel as the menu and the force feedback see it. Any thread.
enum { WHEEL_AXES = 8 };
// The game's buttons the calibration asks a wheel button for (WHEEL_BTN_A, _B, _PLUS): accept, back, pause
enum { WHEEL_BTN_A, WHEEL_BTN_B, WHEEL_BTN_PLUS, WHEEL_BTN_COUNT };
typedef struct {
    int present, player;        // a wheel is open, and the player (0-7) it plays for
    float angle;                // degrees from centre (WHEEL_RANGE)
    float steer;                // what the game gets, -1..1
    float throttle, brake, clutch;   // travel 0..1 after calibration and dead zones; -1 for a pedal not calibrated
    int axes, buttons, ffb;     // counts, and whether force feedback opened
    int16_t raw[WHEEL_AXES];    // the joystick's raw axes, for the calibration
    uint64_t raw_buttons;       // its first 64 buttons
    uint16_t vendor, product;
    char name[64];
} WheelState;
void wheel_state(WheelState *out);
// For wheel_ffb.c: the drift button (R or ZR) held while steering at the last read; the steering lock in degrees;
// whether the force feedback is open (shown in the menu).
int wheel_drifting(void);
int wheel_lock_degrees(void);
// The raw buttons in use now (the calibration's, else the maker's defaults), for the menu: right paddle, left paddle,
// A, B, Plus; -1 none
void wheel_buttons_in_use(int out[5]);
void wheel_set_ffb(int on);
void wheel_set_ffb_name(const char *name);   // the force feedback device's name, shown in place of a generic joystick's
// The menu's calibration runs: the wheel's buttons, pedals and steering reach neither the game nor the menu
void wheel_calibrating(int on);

// The game's vibration for player (ov_input.c rumble_update): each motor's strength 0..1 and the strongest band's
// frequency in Hz feeding it. Plays on that player's wheel as periodic effects, not through SDL's gamepad rumble.
void wheel_vibration(int player, float heavy, float light, float heavy_hz, float light_hz);
// 1 when player's controller is a wheel with force feedback: ov_input.c then leaves SDL_RumbleGamepad alone (on a
// DirectInput wheel SDL would play its own periodic effect over ours).
int wheel_owns_rumble(int player);

// The kart's state for player, as the road feel reads it (kart_feel.c, from the game's camera): speed 0..1, yaw rate
// rad/s (right positive), the vertical jolt 0..1, airborne or gliding. Any thread; stale after 200 ms (menus, pauses).
typedef struct { float speed, yaw_rate, vert_jolt; int air; } WheelFeel;
void wheel_feel(int player, const WheelFeel *f);
// kart_feel.c, the road feel's own source when nothing calls wheel_feel: the game's chase camera. The replay thread
// (vk_temporal.c) hands each frame's scene cameras over while wheel_feel_wanted() (their inverse view, 3 rows of 4
// floats; key tells views apart, w x h is the pass) and marks the frame's end; the force feedback's thread reads the
// result for a player (1 while that player's camera is fresh).
int wheel_feel_wanted(void);
void wheel_feel_camera(uintptr_t key, const float inv_view[12], uint32_t w, uint32_t h);
void wheel_feel_frame(void);
int kart_feel_poll(int player, WheelFeel *out);
// Any player's wheel has force feedback open (wheel_feel_wanted)
int wheel_owns_rumble_any(void);

// Starts the force feedback thread once (input.c, with the gamepads); it idles while no wheel with force feedback is open.
void wheel_ffb_start(void);
// Before the process ends (plat_exit: Quit, the window's close, a crash) or SDL quits (the start screen's Play): every
// effect stopped, so no wheel is left under force, and the thread leaves the device alone from then on. Safe from any
// thread, once or more, with or without a wheel.
void wheel_ffb_shutdown(void);
// wheel_ffb.c's hook into input.c: runs fn with the open wheel's gamepad and player under input.c's lock; 0 when no
// wheel is open (fn not called).
int input_wheel_locked(void (*fn)(SDL_Gamepad *g, int player, void *ctx), void *ctx);
