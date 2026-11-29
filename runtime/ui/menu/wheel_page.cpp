// The Controls tab's racing wheel rows (input/wheel.h), shown while a wheel is connected: what the wheel reads now,
// the calibration that finds each pedal's axis and travel and each paddle's button, then the steering, pedal and
// force feedback settings (the keys MKW_WHEEL_*, cfg.c).
//
// Calibration: the pedals drive nothing until it ran (#488: a guessed pedal axis could hold the accelerator down). Each
// step watches the raw axes against the rest position taken first (the steering axis and axes already given to a
// pedal left out); the axis that moved furthest is the pedal, its furthest value the full travel. A paddle is the
// first raw button pressed that was not held at rest. Next or Skip move on; the values are written at the end.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui/menu/option_rows.h"
#include "ui/menu/wheel_page.h"

extern "C" {
#include "cfg.h"
#include "ui/menu/menu.h"
#include "ui_text.h"
#include "wheel.h"
}

enum { CAL_IDLE, CAL_REST, CAL_THROTTLE, CAL_BRAKE, CAL_CLUTCH, CAL_PADDLE_R, CAL_PADDLE_L, CAL_BTN_A, CAL_BTN_B,
       CAL_BTN_PLUS, CAL_DONE };
enum { BUTTON_STEPS = CAL_BTN_PLUS - CAL_PADDLE_R + 1 };   // right paddle, left paddle, accept, back, pause

static struct {
    int step;
    int16_t rest[WHEEL_AXES];
    uint64_t rest_buttons;
    int16_t extreme[WHEEL_AXES];   // this step's value furthest from rest, per axis
    int axis[3], full[3];          // throttle, brake, clutch: axis (-1 none) and the full value
    int button[BUTTON_STEPS];      // each button step's raw button (-1 none)
} C = {CAL_IDLE, {0}, 0, {0}, {-1, -1, -1}, {0, 0, 0}, {-1, -1, -1, -1, -1}};

static void step_begin(int step, const WheelState *w) {
    C.step = step;
    for (int a = 0; a < WHEEL_AXES; a++) C.extreme[a] = a < w->axes ? w->raw[a] : 0;
}

static int axis_taken(int a) {
    if (a == cfg_int("MKW_WHEEL_STEER_AXIS")) return 1;
    for (int k = 0; k < 3; k++)
        if (C.axis[k] == a) return 1;
    return 0;
}

// The pedal step's best axis so far, -1 when none moved an eighth of its span; *travel its movement 0..1
static int pedal_best(const WheelState *w, float *travel) {
    int best = -1, most = 0;
    for (int a = 0; a < w->axes && a < WHEEL_AXES; a++) {
        if (axis_taken(a)) continue;
        if (abs(w->raw[a] - C.rest[a]) > abs(C.extreme[a] - C.rest[a])) C.extreme[a] = w->raw[a];
        int d = abs(C.extreme[a] - C.rest[a]);
        if (d > most) most = d, best = a;
    }
    *travel = most / 65535.0f;
    return most > 8192 ? best : -1;   // an eighth of the span: pedals whose driver reports half the range
}

static void set_int(const char *key, int v) {
    char s[16];
    snprintf(s, sizeof s, "%d", v);
    cfg_set(key, s);
}

static void calibration_save(void) {
    static const char *const keys[3][3] = {
        {"MKW_WHEEL_THROTTLE_AXIS", "MKW_WHEEL_THROTTLE_REST", "MKW_WHEEL_THROTTLE_FULL"},
        {"MKW_WHEEL_BRAKE_AXIS", "MKW_WHEEL_BRAKE_REST", "MKW_WHEEL_BRAKE_FULL"},
        {"MKW_WHEEL_CLUTCH_AXIS", "MKW_WHEEL_CLUTCH_REST", "MKW_WHEEL_CLUTCH_FULL"},
    };
    for (int k = 0; k < 3; k++) {
        int a = C.axis[k];
        set_int(keys[k][0], a);
        set_int(keys[k][1], a >= 0 ? C.rest[a] : 0);
        set_int(keys[k][2], a >= 0 ? C.full[k] : 0);
    }
    static const char *const bkeys[BUTTON_STEPS] = {"MKW_WHEEL_PADDLE_RIGHT", "MKW_WHEEL_PADDLE_LEFT", "MKW_WHEEL_BTN_A",
                                                    "MKW_WHEEL_BTN_B", "MKW_WHEEL_BTN_PLUS"};
    for (int k = 0; k < BUTTON_STEPS; k++) set_int(bkeys[k], C.button[k]);
    opt_save_soon();
}

static void calibration_rows(const WheelState *w) {
    wheel_calibrating(C.step != CAL_IDLE && C.step != CAL_DONE);   // renewed each frame drawn; lapses when not
    static const UiTextId prompts[] = {UI_MENU_WHEEL_CAL_REST,  UI_MENU_WHEEL_CAL_REST,     UI_MENU_WHEEL_CAL_THROTTLE,
                                       UI_MENU_WHEEL_CAL_BRAKE, UI_MENU_WHEEL_CAL_CLUTCH,   UI_MENU_WHEEL_CAL_PADDLE_R,
                                       UI_MENU_WHEEL_CAL_PADDLE_L, UI_MENU_WHEEL_CAL_BTN_A, UI_MENU_WHEEL_CAL_BTN_B,
                                       UI_MENU_WHEEL_CAL_BTN_PLUS, UI_MENU_WHEEL_CAL_DONE};
    if (C.step == CAL_IDLE || C.step == CAL_DONE) {
        if (C.step == CAL_DONE) opt_text(UI_MENU_WHEEL_CAL_DONE);
        if (opt_button("##wheel_cal", UI_MENU_WHEEL_CALIBRATE, UI_MENU_WHEEL_CALIBRATE_DESC)) {
            for (int k = 0; k < 3; k++) C.axis[k] = -1, C.full[k] = 0;
            for (int k = 0; k < BUTTON_STEPS; k++) C.button[k] = -1;
            step_begin(CAL_REST, w);
        }
        return;
    }
    opt_text(prompts[C.step]);
    char seen[96] = "";
    int pedal = C.step >= CAL_THROTTLE && C.step <= CAL_CLUTCH, k = C.step - CAL_THROTTLE, ready = 1;
    if (pedal) {
        float travel;
        int a = pedal_best(w, &travel);
        if (a >= 0) snprintf(seen, sizeof seen, menu_text(UI_MENU_WHEEL_CAL_AXIS), a, travel * 100);
        ready = a >= 0;
        // pressed over a quarter of the axis span and let up again (back within an eighth): done by itself
        int released = a >= 0 && travel > 0.25f && abs(w->raw[a] - C.rest[a]) < 8192;
        if (ready && (released || opt_button("##wheel_next", UI_MENU_WHEEL_NEXT, UI_MENU_WHEEL_CALIBRATE_DESC, seen))) {
            C.axis[k] = a, C.full[k] = C.extreme[a];
            step_begin(C.step + 1, w);
        }
    } else if (C.step >= CAL_PADDLE_R && C.step <= CAL_BTN_PLUS) {
        // the first button pressed that was not held at rest and no earlier step took
        int k = C.step - CAL_PADDLE_R, b = -1;
        uint64_t fresh = w->raw_buttons & ~C.rest_buttons;
        for (int i = 0; i < 64 && b < 0; i++) {
            int taken = 0;
            for (int j = 0; j < k; j++) taken |= C.button[j] == i;
            if (fresh >> i & 1 && !taken) b = i;
        }
        if (b >= 0) C.button[k] = b;
        if (C.button[k] >= 0) snprintf(seen, sizeof seen, menu_text(UI_MENU_WHEEL_CAL_BUTTON), C.button[k]);
        // pressed and let go: the step is done by itself
        int released = C.button[k] >= 0 && !(w->raw_buttons >> C.button[k] & 1);
        if (C.button[k] >= 0 &&
            (released || opt_button("##wheel_next", UI_MENU_WHEEL_NEXT, UI_MENU_WHEEL_CALIBRATE_DESC, seen))) {
            if (C.step == CAL_BTN_PLUS) calibration_save();
            step_begin(C.step + 1, w);
        }
    } else if (opt_button("##wheel_next", UI_MENU_WHEEL_NEXT, UI_MENU_WHEEL_CALIBRATE_DESC)) {   // the rest position
        for (int a = 0; a < WHEEL_AXES; a++) C.rest[a] = a < w->axes ? w->raw[a] : 0;
        C.rest_buttons = w->raw_buttons;
        step_begin(CAL_THROTTLE, w);
    }
    if (!ready) opt_text(UI_MENU_WHEEL_CAL_NONE);
    if (C.step >= CAL_THROTTLE) {   // any step may be skipped (a wheel without pedals still gets its buttons)
        if (opt_button("##wheel_skip", UI_MENU_WHEEL_SKIP, UI_MENU_WHEEL_CALIBRATE_DESC)) {
            if (C.step >= CAL_PADDLE_R) C.button[C.step - CAL_PADDLE_R] = -1;
            if (C.step == CAL_BTN_PLUS) calibration_save();
            step_begin(C.step + 1, w);
        }
    }
    if (opt_button("##wheel_cancel", UI_MENU_WHEEL_CANCEL, UI_MENU_WHEEL_CALIBRATE_DESC)) C.step = CAL_IDLE;
}

static const char *pedal_text(float v, char *out, size_t n) {
    if (v < 0) snprintf(out, n, "%s", menu_text(UI_MENU_WHEEL_NOT_SET));
    else snprintf(out, n, "%.0f %%", v * 100);
    return out;
}

void wheel_rows(void) {
    WheelState w;
    wheel_state(&w);
    if (!w.present) {
        if (C.step != CAL_IDLE && C.step != CAL_DONE) C.step = CAL_IDLE;   // unplugged halfway: start again later
        return;
    }
    opt_group(UI_MENU_WHEEL);
    char label[128], value[96];
    snprintf(value, sizeof value, menu_text(UI_MENU_WHEEL_LIVE), w.angle, w.steer * 100);
    snprintf(label, sizeof label, "%s (%s)", w.name, menu_text(w.ffb ? UI_MENU_WHEEL_FFB_YES : UI_MENU_WHEEL_FFB_NO));
    opt_info("##wheel_dev", label, value, UI_MENU_WHEEL_DEVICE_DESC);
    if (!w.ffb && cfg_bool("MKW_WHEEL_FFB_ON")) opt_text(UI_MENU_WHEEL_NO_FFB, true);   // the steering would have no weight
    char t[32], b[32], c[32], pedals[128];
    snprintf(pedals, sizeof pedals, menu_text(UI_MENU_WHEEL_PEDALS_LIVE), pedal_text(w.throttle, t, sizeof t),
             pedal_text(w.brake, b, sizeof b), pedal_text(w.clutch, c, sizeof c));
    opt_info("##wheel_pedals", menu_text(UI_MENU_WHEEL_PEDALS), pedals, UI_MENU_WHEEL_DEVICE_DESC);
    // while calibrating, the raw buttons held and the axes, so a player sees each one's number as the steps take them
    if (C.step != CAL_IDLE && C.step != CAL_DONE) {
        char held[160] = "";
        for (int i = 0; i < 64; i++)
            if (w.raw_buttons >> i & 1) {
                char n[8];
                snprintf(n, sizeof n, held[0] ? ", %d" : "%d", i);
                strncat(held, n, sizeof held - strlen(held) - 1);
            }
        opt_info("##wheel_buttons", menu_text(UI_MENU_WHEEL_BUTTONS_HELD), held[0] ? held : "-",
                 UI_MENU_WHEEL_BUTTONS_HELD_DESC);
        char axes[192] = "";
        for (int a = 0; a < w.axes && a < WHEEL_AXES; a++) {
            char n[24];
            snprintf(n, sizeof n, a ? "  %d: %d" : "%d: %d", a, w.raw[a]);
            strncat(axes, n, sizeof axes - strlen(axes) - 1);
        }
        opt_info("##wheel_axes", menu_text(UI_MENU_WHEEL_AXES), axes, UI_MENU_WHEEL_AXES_DESC);
    }
    // what each control does now (the calibration's buttons, else the maker's defaults: wheel_buttons_in_use)
    char uses[320], p[4][16];
    int map[5];
    wheel_buttons_in_use(map);
    for (int k = 0; k < 4; k++) {
        if (map[k] >= 0) snprintf(p[k], sizeof p[k], "%d", map[k]);
        else snprintf(p[k], sizeof p[k], "-");
    }
    snprintf(uses, sizeof uses, menu_text(UI_MENU_WHEEL_USES), p[0], p[1], p[2], p[3]);
    opt_text(uses);
    opt_toggle("MKW_WHEEL", UI_MENU_WHEEL_ON, UI_MENU_WHEEL_ON_DESC);
    calibration_rows(&w);

    // what a player tunes; the finer keys (outer dead zones, the steering axis, the pedals' dead zones, damper,
    // friction, minimum force, the air's share) stay in mkw.ini (cfg.c), where their defaults suit every wheel tried
    opt_group(UI_MENU_WHEEL_STEERING);
    opt_slider("MKW_WHEEL_RANGE", UI_MENU_WHEEL_RANGE, 90, 2520, UI_MENU_WHEEL_RANGE_DESC, 10, "%.0f\xc2\xb0");
    opt_slider("MKW_WHEEL_LOCK", UI_MENU_WHEEL_LOCK, 40, 1080, UI_MENU_WHEEL_LOCK_DESC, 10, "%.0f\xc2\xb0");
    opt_slider("MKW_WHEEL_DZ_IN", UI_MENU_WHEEL_DZ_IN, 0, 30, UI_MENU_WHEEL_DZ_IN_DESC, 1, "%.0f %%");
    opt_slider("MKW_WHEEL_LINEARITY", UI_MENU_WHEEL_LINEARITY, 0.3f, 3, UI_MENU_WHEEL_LINEARITY_DESC, 0.05f, "%.2f");
    opt_toggle("MKW_WHEEL_INVERT", UI_MENU_WHEEL_INVERT, UI_MENU_WHEEL_INVERT_DESC);

    opt_group(UI_MENU_WHEEL_PEDALS);
    opt_slider("MKW_WHEEL_THROTTLE_ON", UI_MENU_WHEEL_THROTTLE_ON, 5, 95, UI_MENU_WHEEL_THROTTLE_ON_DESC, 5, "%.0f %%");
    opt_toggle("MKW_WHEEL_THROTTLE_PULSE", UI_MENU_WHEEL_THROTTLE_PULSE, UI_MENU_WHEEL_THROTTLE_PULSE_DESC);
    opt_slider("MKW_WHEEL_BRAKE_ON", UI_MENU_WHEEL_BRAKE_ON, 5, 95, UI_MENU_WHEEL_BRAKE_ON_DESC, 5, "%.0f %%");
    // cfg.c's order: none, drift, item, brake, accelerate
    static const UiTextId acts[] = {UI_MENU_WHEEL_ACT_NONE, UI_MENU_WHEEL_ACT_DRIFT, UI_MENU_WHEEL_ACT_ITEM,
                                    UI_MENU_WHEEL_ACT_BRAKE, UI_MENU_WHEEL_ACT_ACCEL};
    opt_choice("MKW_WHEEL_PADDLE_RIGHT_ACTION", UI_MENU_WHEEL_PADDLE_RIGHT, acts, 5, UI_MENU_WHEEL_PADDLE_DESC);
    opt_choice("MKW_WHEEL_PADDLE_LEFT_ACTION", UI_MENU_WHEEL_PADDLE_LEFT, acts, 5, UI_MENU_WHEEL_PADDLE_DESC);
    if (w.clutch >= 0) opt_choice("MKW_WHEEL_CLUTCH", UI_MENU_WHEEL_CLUTCH, acts, 5, UI_MENU_WHEEL_CLUTCH_DESC);

    opt_group(UI_MENU_WHEEL_FFB_GROUP);
    opt_toggle("MKW_WHEEL_FFB_ON", UI_MENU_WHEEL_FFB_ON, UI_MENU_WHEEL_FFB_ON_DESC);
    if (!cfg_bool("MKW_WHEEL_FFB_ON")) return;
    opt_slider("MKW_WHEEL_FFB", UI_MENU_WHEEL_FFB, 0, 200, UI_MENU_WHEEL_FFB_DESC, 5, "%.0f %%");
    opt_slider("MKW_WHEEL_FFB_SPRING", UI_MENU_WHEEL_FFB_SPRING, 0, 200, UI_MENU_WHEEL_FFB_SPRING_DESC, 5, "%.0f %%");
    opt_slider("MKW_WHEEL_FFB_ROAD", UI_MENU_WHEEL_FFB_ROAD, 0, 200, UI_MENU_WHEEL_FFB_ROAD_DESC, 5, "%.0f %%");
    opt_slider("MKW_WHEEL_FFB_BUMPS", UI_MENU_WHEEL_FFB_BUMPS, 0, 200, UI_MENU_WHEEL_FFB_BUMPS_DESC, 5, "%.0f %%");
    opt_slider("MKW_WHEEL_FFB_RUMBLE", UI_MENU_WHEEL_FFB_RUMBLE, 0, 200, UI_MENU_WHEEL_FFB_RUMBLE_DESC, 5, "%.0f %%");
    opt_slider("MKW_WHEEL_FFB_SOFTLOCK", UI_MENU_WHEEL_FFB_SOFTLOCK, 0, 200, UI_MENU_WHEEL_FFB_SOFTLOCK_DESC, 5, "%.0f %%");
    opt_toggle("MKW_WHEEL_FFB_INVERT", UI_MENU_WHEEL_FFB_INVERT, UI_MENU_WHEEL_FFB_INVERT_DESC);
}
