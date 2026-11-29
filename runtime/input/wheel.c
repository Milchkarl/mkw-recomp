// Racing wheels as gamepads (#488). SDL knows many wheels by vendor and product (SDL_IsJoystickWheel, the MOZA R3 and
// R5 among them) but on purpose guesses no gamepad mapping for them (SDL_gamepad.c, SDL_CreateMappingForHIDAPIGamepad),
// and the game and the launcher only open gamepads: a DirectInput wheel without a mapping was invisible. Each wheel
// without one gets a mapping by position: the wheel axis is the left stick's x, the first buttons are A, B, X, Y,
// shoulders, Minus and Plus, the first hat the D-pad. The pedals stay unmapped: their axis and rest position differ
// from model to model, so a guess could hold the accelerator down. A gamecontrollerdb.txt in the game folder (SDL's
// format, one line per device) maps them and overrides this.
//
// A wheel is then read as a wheel (MKW_WHEEL, wheel_read): the steering axis as an angle over the steering lock, the
// pedals once the menu's calibration (Controls, Wheel) has stored each one's axis and its rest and full values, the
// clutch and the paddles to the actions they are set to. Every curve is in wheel_math.h; force feedback in wheel_ffb.c.
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "cfg.h"
#include "host.h"
#include "input.h"
#include "platform/platform.h"
#include "wheel.h"
#include "wheel_math.h"

enum { TRIED_MAX = 16 };

// Wheels already handled: one whose mapping failed is not opened again at every rescan (once a second).
static SDL_JoystickID tried[TRIED_MAX];
static int ntried;

void input_wheel_hint(void) {
    char path[CFG_GAME_DIR_MAX + 32];
    snprintf(path, sizeof path, "%s/gamecontrollerdb.txt", cfg_game_dir());
    if (!plat_file_exists(path)) return;
    SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG_FILE, path);
    rt_log("input: gamepad mappings from %s", path);
}

static int was_tried(SDL_JoystickID id) {
    for (int i = 0; i < ntried; i++)
        if (tried[i] == id) return 1;
    return 0;
}

// The mapping of a wheel with these counts, by position; 0 when it has no axis to steer with.
static int wheel_mapping(char *out, size_t cap, const char *guid, const char *name, int axes, int buttons, int hats) {
    static const char *const by_button[] = {"a", "b", "x", "y", "leftshoulder", "rightshoulder", "back", "start"};
    if (axes < 1) return 0;
    int len = snprintf(out, cap, "%s,", guid);
    for (const char *c = name; *c && len < (int)cap - 2; c++) out[len++] = *c == ',' ? ' ' : *c;   // ',' ends the field
    len += snprintf(out + len, cap - (size_t)len, ",leftx:a0,");
    for (int b = 0; b < buttons && b < (int)(sizeof by_button / sizeof *by_button); b++)
        len += snprintf(out + len, cap - (size_t)len, "%s:b%d,", by_button[b], b);
    if (hats > 0) snprintf(out + len, cap - (size_t)len, "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,");
    return 1;
}

void input_wheel_map(void) {
    int n = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&n);
    for (int i = 0; ids && i < n; i++) {
        SDL_JoystickID id = ids[i];
        if (SDL_GetJoystickTypeForID(id) != SDL_JOYSTICK_TYPE_WHEEL || SDL_IsGamepad(id) || was_tried(id)) continue;
        if (ntried < TRIED_MAX) tried[ntried++] = id;
        SDL_Joystick *j = SDL_OpenJoystick(id);
        if (!j) {
            rt_log("input: wheel %d cannot be opened (%s)", (int)id, SDL_GetError());
            continue;
        }
        int axes = SDL_GetNumJoystickAxes(j), buttons = SDL_GetNumJoystickButtons(j), hats = SDL_GetNumJoystickHats(j);
        const char *name = SDL_GetJoystickName(j);
        char guid[64], mapping[512];
        SDL_GUIDToString(SDL_GetJoystickGUID(j), guid, sizeof guid);
        int ok = wheel_mapping(mapping, sizeof mapping, guid, name ? name : "Wheel", axes, buttons, hats) &&
                 SDL_AddGamepadMapping(mapping) >= 0;
        rt_log("input: wheel \"%s\" (%d axes, %d buttons, %d hats) %s%s", name ? name : "?", axes, buttons, hats,
               ok ? "mapped as a gamepad: " : "not mapped: ", ok ? mapping : (axes < 1 ? "no axis" : SDL_GetError()));
        SDL_CloseJoystick(j);
    }
    SDL_free(ids);
}

// ---------------------------------------------------------------- the wheel as a wheel

// Switch button bits (input.h)
enum { SW_A = 0, SW_B = 1, SW_L = 6, SW_R = 7, SW_ZL = 8, SW_ZR = 9, SW_UP = 13, SW_DOWN = 15 };
// What the clutch pedal and the paddles can do (WHEEL_CLUTCH, WHEEL_PADDLE_*_ACTION), as the game's buttons
enum { ACT_NONE, ACT_DRIFT, ACT_ITEM, ACT_BRAKE, ACT_ACCEL };
static const char *const act_names[] = {"none", "drift", "item", "brake", "accelerate"};
static const int act_bit[] = {-1, SW_R, SW_L, SW_B, SW_A};

typedef struct { int axis, rest, full; } PedalCal;   // axis -1: not calibrated

// The settings in effect, read again when cfg_version changes (all live)
static struct {
    unsigned seen;
    int on, steer_axis, invert, pulse, clutch_act, paddle[2], paddle_act[2];
    int btn[WHEEL_BTN_COUNT];   // the raw button the calibration gave each of the game's buttons below, -1 the mapping's
    float range, lock, dz_in, dz_out, linearity, pedal_in, pedal_out, throttle_on, brake_on;
    PedalCal throttle, brake, clutch;
} W = {.seen = ~0u};

static int act_parse(const char *key) {
    const char *v = cfg_value(key);
    for (int i = 0; i < (int)(sizeof act_names / sizeof *act_names); i++)
        if (!SDL_strcasecmp(v, act_names[i])) return i;
    rt_log("input: %s = %s is not none, drift, item, brake or accelerate: none", key, v);
    return ACT_NONE;
}

static PedalCal pedal_cfg(const char *axis, const char *rest, const char *full) {
    PedalCal c = {cfg_int_in(axis, -1, WHEEL_AXES - 1), cfg_int_in(rest, -32768, 32767), cfg_int_in(full, -32768, 32767)};
    if (c.axis >= 0 && c.rest == c.full) c.axis = -1;   // an axis whose travel was never measured drives nothing
    return c;
}

static void settings(void) {
    if (W.seen == cfg_version()) return;
    W.seen = cfg_version();
    W.on = cfg_bool("MKW_WHEEL");
    W.range = (float)cfg_int_in("MKW_WHEEL_RANGE", 90, 2520);
    W.lock = (float)cfg_int_in("MKW_WHEEL_LOCK", 40, 1080);
    W.dz_in = (float)cfg_int_in("MKW_WHEEL_DZ_IN", 0, 30) / 100;
    W.dz_out = (float)cfg_int_in("MKW_WHEEL_DZ_OUT", 0, 30) / 100;
    W.linearity = (float)wheel_clamp((float)cfg_double("MKW_WHEEL_LINEARITY"), 0.3f, 3);
    W.steer_axis = cfg_int_in("MKW_WHEEL_STEER_AXIS", 0, WHEEL_AXES - 1);
    W.invert = cfg_bool("MKW_WHEEL_INVERT");
    W.throttle = pedal_cfg("MKW_WHEEL_THROTTLE_AXIS", "MKW_WHEEL_THROTTLE_REST", "MKW_WHEEL_THROTTLE_FULL");
    W.brake = pedal_cfg("MKW_WHEEL_BRAKE_AXIS", "MKW_WHEEL_BRAKE_REST", "MKW_WHEEL_BRAKE_FULL");
    W.clutch = pedal_cfg("MKW_WHEEL_CLUTCH_AXIS", "MKW_WHEEL_CLUTCH_REST", "MKW_WHEEL_CLUTCH_FULL");
    W.pedal_in = (float)cfg_int_in("MKW_WHEEL_PEDAL_DZ_IN", 0, 30) / 100;
    W.pedal_out = (float)cfg_int_in("MKW_WHEEL_PEDAL_DZ_OUT", 0, 30) / 100;
    W.throttle_on = (float)cfg_int_in("MKW_WHEEL_THROTTLE_ON", 5, 95) / 100;
    W.brake_on = (float)cfg_int_in("MKW_WHEEL_BRAKE_ON", 5, 95) / 100;
    W.pulse = cfg_bool("MKW_WHEEL_THROTTLE_PULSE");
    W.clutch_act = act_parse("MKW_WHEEL_CLUTCH");
    W.paddle[0] = cfg_int_in("MKW_WHEEL_PADDLE_LEFT", -1, 127), W.paddle[1] = cfg_int_in("MKW_WHEEL_PADDLE_RIGHT", -1, 127);
    W.paddle_act[0] = act_parse("MKW_WHEEL_PADDLE_LEFT_ACTION");
    W.paddle_act[1] = act_parse("MKW_WHEEL_PADDLE_RIGHT_ACTION");
    static const char *const btn_keys[WHEEL_BTN_COUNT] = {"MKW_WHEEL_BTN_A", "MKW_WHEEL_BTN_B", "MKW_WHEEL_BTN_PLUS"};
    for (int k = 0; k < WHEEL_BTN_COUNT; k++) W.btn[k] = cfg_int_in(btn_keys[k], -1, 127);
}

// The game's buttons the calibration can give a wheel button (the ones a wheel needs for the menus: the by-position
// mapping's guess is wrong on wheels whose first buttons are paddles or the PlayStation face buttons in another order)
static const int btn_bit[WHEEL_BTN_COUNT] = {0, 1, 10};   // A, B, Plus (input.h)

// The menu's calibration is running (wheel_calibrating): every raw button and the steering stay out of the game and
// the menu, or a paddle the by-position mapping made B closed the menu halfway (a T248's right paddle, 28/11/2026)
// The menu renews it every frame it draws the calibration; it lapses 250 ms after, so a menu closed halfway (F1, a
// paddle mapped to B) never leaves the wheel cut off from the game.
static volatile uint64_t calibrating_ns;
void wheel_calibrating(int on) { __atomic_store_n(&calibrating_ns, on ? kern_now_ns() : 0, __ATOMIC_RELAXED); }
static int calibrating_now(void) {
    uint64_t t = __atomic_load_n(&calibrating_ns, __ATOMIC_RELAXED);
    return t && kern_now_ns() - t < 250000000ull;
}

// A raw button the calibration gave a paddle or one of the game's buttons (all of them while it runs)
static int raw_claimed(int raw) {
    if (raw < 0) return 0;
    if (calibrating_now()) return 1;
    if (raw == W.paddle[0] || raw == W.paddle[1]) return 1;
    for (int k = 0; k < WHEEL_BTN_COUNT; k++)
        if (raw == W.btn[k]) return 1;
    return 0;
}

// The last read, for wheel_state (the menu, any thread) and the force feedback; slock guards it
static PlatMutex slock = PLAT_MUTEX_INIT;
static WheelState last;
static uint64_t last_ns;
static int last_drift;
static char ffb_name[64];      // the force feedback device's name when it is not the joystick's own (wheel_ffb.c)
static float throttle_state;   // wheel_throttle's memory (the poll of the wheel's player only)

int wheel_is(SDL_Gamepad *g) {
    settings();
    if (!W.on || !g) return 0;
    return SDL_GetJoystickTypeForID(SDL_GetGamepadID(g)) == SDL_JOYSTICK_TYPE_WHEEL;
}

// A gamepad button the mapping makes from a raw button the calibration took (a paddle or one of the game's buttons):
// the mapping's own use of it is dropped (input.c asks for each gamepad button), so the raw button does only what the
// calibration gave it, and a paddle that the by-position mapping made A no longer accelerates as well.
int wheel_claims_button(SDL_Gamepad *g, int button) {
    settings();
    int n = 0, hit = 0;
    SDL_GamepadBinding **b = SDL_GetGamepadBindings(g, &n);
    for (int i = 0; b && i < n && !hit; i++)
        if (b[i]->input_type == SDL_GAMEPAD_BINDTYPE_BUTTON && b[i]->output_type == SDL_GAMEPAD_BINDTYPE_BUTTON &&
            (int)b[i]->output.button == button && raw_claimed(b[i]->input.button))
            hit = 1;
    SDL_free(b);
    return hit;
}

static float pedal_read(SDL_Joystick *j, const PedalCal *c, int16_t *raw_out) {
    if (c->axis < 0) return -1;
    int raw = SDL_GetJoystickAxis(j, c->axis);
    if (raw_out) *raw_out = (int16_t)raw;
    return wheel_pedal(raw, c->rest, c->full, W.pedal_in, W.pedal_out);
}

void wheel_read(SDL_Gamepad *g, int player, uint64_t *buttons, int32_t sl[2]) {
    settings();
    SDL_Joystick *j = SDL_GetGamepadJoystick(g);
    if (!j) return;
    WheelState s = {.present = 1, .player = player};
    s.axes = SDL_GetNumJoystickAxes(j), s.buttons = SDL_GetNumJoystickButtons(j);
    for (int a = 0; a < s.axes && a < WHEEL_AXES; a++) s.raw[a] = SDL_GetJoystickAxis(j, a);
    for (int b = 0; b < s.buttons && b < 64; b++)
        if (SDL_GetJoystickButton(j, b)) s.raw_buttons |= 1ull << b;
    s.vendor = SDL_GetJoystickVendor(j), s.product = SDL_GetJoystickProduct(j);
    // a T248 (044f:b696, the driver's advanced mode) numbers its buttons 0 and 1 the paddles, 4 Cross, 5 Circle and
    // 7 Options (its owner's calibration, 29/11/2026): until calibrated those are A, B and +. SDL's positional guess
    // made the paddles A and B, and the face buttons did nothing in the menus. Other wheels: the calibration
    if (s.vendor == 0x044f && s.product == 0xb696) {
        static const int t248_btn[WHEEL_BTN_COUNT] = {4, 5, 7};
        for (int k = 0; k < WHEEL_BTN_COUNT; k++)
            if (W.btn[k] < 0) W.btn[k] = t248_btn[k];
        if (W.paddle[0] < 0 && W.paddle[1] < 0) W.paddle[0] = 0, W.paddle[1] = 1;
    }
    {   // every raw button pressed, for a report (a wheel's numbering is its maker's: this is how a profile is checked)
        static uint64_t was;
        static int logged;
        uint64_t down = s.raw_buttons & ~was;
        was = s.raw_buttons;
        for (int b = 0; down && b < 64 && logged < 400; b++)
            if (down >> b & 1) rt_log("input: wheel raw button %d pressed", b), logged++;
    }
    SDL_strlcpy(s.name, SDL_GetJoystickName(j) ? SDL_GetJoystickName(j) : "Wheel", sizeof s.name);

    int16_t raw = W.steer_axis < s.axes ? s.raw[W.steer_axis] : 0;
    if (W.invert) raw = (int16_t)(raw == -32768 ? 32767 : -raw);
    s.angle = wheel_angle(raw, W.range);
    s.steer = wheel_steer(s.angle, W.lock, W.dz_in, W.dz_out, W.linearity);
    sl[0] = (int32_t)(s.steer * 32767);
    sl[1] = 0;   // the wheel has no y; a mapping's guess at one (a pedal on axis 1) would hold the stick down

    uint64_t b = *buttons;
    int cal = calibrating_now();
    if (cal) sl[0] = 0;   // turning the wheel while pressing a pedal moved the menu's cursor
    s.throttle = pedal_read(j, &W.throttle, NULL);
    s.brake = pedal_read(j, &W.brake, NULL);
    s.clutch = pedal_read(j, &W.clutch, NULL);
    // the pulse steps once per 1/60 s of real time, not per read: the menu and the game both poll player 1's pad
    static uint64_t pulse_at;
    static int pulse_down;
    uint64_t now = kern_now_ns();
    if (s.throttle >= 0 && player >= 0 && (!W.pulse || now - pulse_at >= 16000000))
        pulse_down = wheel_throttle(s.throttle, W.throttle_on, W.pulse, &throttle_state), pulse_at = now;
    if (s.throttle >= 0 && (player >= 0 ? pulse_down : s.throttle > W.throttle_on)) b |= 1ull << SW_A;
    if (s.brake >= 0 && s.brake > W.brake_on) b |= 1ull << SW_B;
    if (s.clutch >= 0 && s.clutch > 0.5f && act_bit[W.clutch_act] >= 0) b |= 1ull << act_bit[W.clutch_act];
    for (int k = 0; k < 2; k++)
        if (W.paddle[k] >= 0 && W.paddle[k] < 64 && s.raw_buttons >> W.paddle[k] & 1 && act_bit[W.paddle_act[k]] >= 0)
            b |= 1ull << act_bit[W.paddle_act[k]];
    for (int k = 0; k < WHEEL_BTN_COUNT; k++)
        if (W.btn[k] >= 0 && W.btn[k] < 64 && s.raw_buttons >> W.btn[k] & 1) b |= 1ull << btn_bit[k];
    // aiming an item: a wheel has no stick y, and Mario Kart World throws an item back with the stick down (a banana,
    // a shell) and forward with it up; in a race the D-pad's up and down give it (the menus keep the D-pad as it is,
    // where the stick too would step the cursor twice)
    if (!cal && player >= 0 && race_scene_on()) {
        if (b >> SW_DOWN & 1) sl[1] = -32767;
        else if (b >> SW_UP & 1) sl[1] = 32767;
    }
    if (!cal) *buttons = b;   // calibrating: the pedals, paddles and buttons do nothing in the game or the menu

    if (player < 0) return;   // the host UI's read: the game's player keeps the state
    plat_mutex_lock(&slock);
    s.ffb = last.ffb;
    if (s.ffb && ffb_name[0]) SDL_strlcpy(s.name, ffb_name, sizeof s.name);   // the driver's name, not "44F B696"
    last = s, last_ns = now;
    last_drift = (b >> SW_R & 1 || b >> SW_ZR & 1) && s.steer * s.steer > 0.01f;
    plat_mutex_unlock(&slock);
}

void wheel_state(WheelState *out) {
    plat_mutex_lock(&slock);
    *out = last;
    if (last.present && kern_now_ns() - last_ns > 2000000000ull) out->present = 0;   // not polled for 2 s: gone
    plat_mutex_unlock(&slock);
}

// wheel_ffb.c: the drift button and the time of the last read, and whether the force feedback opened
int wheel_drifting(void) {
    plat_mutex_lock(&slock);
    int d = last_drift;
    plat_mutex_unlock(&slock);
    return d;
}

void wheel_set_ffb_name(const char *name) {
    plat_mutex_lock(&slock);
    SDL_strlcpy(ffb_name, name ? name : "", sizeof ffb_name);
    plat_mutex_unlock(&slock);
}

void wheel_set_ffb(int on) {
    plat_mutex_lock(&slock);
    last.ffb = on;
    plat_mutex_unlock(&slock);
}

int wheel_lock_degrees(void) {
    settings();
    return (int)W.lock;
}

void wheel_buttons_in_use(int out[5]) {
    plat_mutex_lock(&slock);
    out[0] = W.paddle[1], out[1] = W.paddle[0], out[2] = W.btn[WHEEL_BTN_A], out[3] = W.btn[WHEEL_BTN_B],
    out[4] = W.btn[WHEEL_BTN_PLUS];
    plat_mutex_unlock(&slock);
}
