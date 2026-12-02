// Racing wheel force feedback (MKW_WHEEL_FFB and the rows below it): SDL's haptic effects on the wheel a player
// steers with (wheel.c), from the road (wheel_feel: the kart's speed, yaw, jolts and air time, kart_feel.c), the
// steering (the soft lock at the game's steering lock) and the game's own vibration (wheel_vibration, ov_input.c).
//
// Effects, made once when the wheel opens and changed in place (SDL_UpdateHapticEffect), never stopped and restarted:
//   spring    the centring pull (Forza's "center spring scale"), its coefficient from the speed, lighter in the air;
//   damper    weight against fast turns (Forza's "wheel damper scale");
//   friction  a steady drag (a kart's tyres at rest);
//   constant  the road's sum: the slide's and the drift's pull, bumps and landings, the soft lock's wall;
//   sine x2   the game's heavy and light rumble bands, each at a period from its frequency (wheel_math.h).
// A wheel without one of them plays the rest; one without force feedback (or MKW_WHEEL_FFB=0) plays none.
//
// Its own thread at 125 Hz (8 ms: DirectInput wheels take updates at 100-1000 Hz; SDL_UpdateHapticEffect costs a USB
// report each, so only a value that changed by more than 1 % of its range is sent, plus a refresh every 250 ms). Only
// finding the wheel and opening or closing its haptic device take input.c's lock (input_wheel_locked: SDL opens a
// haptic device from the joystick the game's polls read); the effects are sent outside it, under dlock, so a slow
// driver's USB report never holds up the game's polls (review of #966). SDL takes no joystick lock to update an effect.
//
// A wheel must not stay under force when the game ends: plat_exit (the menu's Quit, the window's close, a crash: the
// crash handler ends there too) calls wheel_ffb_shutdown, which stops every effect. A process killed or frozen runs
// nothing, so the constant force and the rumble last 1 s from their last start (FX_LIFE_MS) and the thread starts
// them again every half second: a wheel whose game stopped lets go within a second by itself.
#include <math.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "cfg.h"
#include "host.h"
#include "input.h"
#include "platform/platform.h"
#include "wheel.h"
#include "wheel_math.h"

#define TICK_NS 8000000ull
#define STALE_FEEL_NS 200000000ull   // no road feel for 200 ms: a menu or a pause (the camera stopped)
#define STALE_VIB_NS 300000000ull
#define REFRESH_NS 250000000ull
#define FX_LIFE_MS 1000                // the constant force's and the rumble's length: they end by themselves
#define FX_RESTART_NS 500000000ull     // ... unless started again, every half second while the thread runs

enum { FX_SPRING, FX_DAMPER, FX_FRICTION, FX_CONSTANT, FX_HEAVY, FX_LIGHT, FX_COUNT };
static const char *const fx_names[FX_COUNT] = {"spring", "damper", "friction", "constant", "heavy rumble", "light rumble"};

// Fed from other threads (wheel_vibration, wheel_feel); flock guards them
static PlatMutex flock = PLAT_MUTEX_INIT;
// The haptic device (D): the thread's sends and wheel_ffb_shutdown, from whichever thread ends the process
static PlatMutex dlock = PLAT_MUTEX_INIT;
static volatile int32_t ended;   // wheel_ffb_shutdown ran: nothing is sent any more
static struct { float heavy, light, heavy_hz, light_hz; uint64_t at; } vib[INPUT_MAX_PLAYERS];
static struct { WheelFeel f; uint64_t at; } feel[INPUT_MAX_PLAYERS];
static volatile int32_t ffb_player = -1;   // the player whose wheel has force feedback open, -1 none (wheel_owns_rumble)

void wheel_vibration(int player, float heavy, float light, float heavy_hz, float light_hz) {
    if (player < 0 || player >= INPUT_MAX_PLAYERS) return;
    plat_mutex_lock(&flock);
    vib[player].heavy = heavy, vib[player].light = light, vib[player].heavy_hz = heavy_hz, vib[player].light_hz = light_hz;
    vib[player].at = kern_now_ns();
    plat_mutex_unlock(&flock);
}

void wheel_feel(int player, const WheelFeel *f) {
    if (player < 0 || player >= INPUT_MAX_PLAYERS || !f) return;
    plat_mutex_lock(&flock);
    feel[player].f = *f, feel[player].at = kern_now_ns();
    plat_mutex_unlock(&flock);
}

int wheel_owns_rumble(int player) { return player >= 0 && player == ffb_player; }
int wheel_owns_rumble_any(void) { return ffb_player >= 0; }

// The settings (live; strengths as the menu's 0..200 %)
static struct {
    unsigned seen;
    int on, invert;
    float master, spring, damper, friction, road, bumps, rumble, softlock, min, air;
} S = {.seen = ~0u};

static void settings(void) {
    if (S.seen == cfg_version()) return;
    S.seen = cfg_version();
    S.on = cfg_bool("MKW_WHEEL_FFB_ON");
    S.invert = cfg_bool("MKW_WHEEL_FFB_INVERT");
    S.master = (float)cfg_int_in("MKW_WHEEL_FFB", 0, 200) / 100;
    S.spring = (float)cfg_int_in("MKW_WHEEL_FFB_SPRING", 0, 200) / 100;
    S.damper = (float)cfg_int_in("MKW_WHEEL_FFB_DAMPER", 0, 200) / 100;
    S.friction = (float)cfg_int_in("MKW_WHEEL_FFB_FRICTION", 0, 200) / 100;
    S.road = (float)cfg_int_in("MKW_WHEEL_FFB_ROAD", 0, 200) / 100;
    S.bumps = (float)cfg_int_in("MKW_WHEEL_FFB_BUMPS", 0, 200) / 100;
    S.rumble = (float)cfg_int_in("MKW_WHEEL_FFB_RUMBLE", 0, 200) / 100;
    S.softlock = (float)cfg_int_in("MKW_WHEEL_FFB_SOFTLOCK", 0, 200) / 100;
    S.min = (float)cfg_int_in("MKW_WHEEL_FFB_MIN", 0, 30) / 100;
    S.air = (float)cfg_int_in("MKW_WHEEL_FFB_AIR", 0, 100) / 100;
}

// The open device and its effects (the thread's own; touched under input.c's lock only)
static struct {
    SDL_Haptic *h;
    SDL_JoystickID joy;
    int player, failed_joy;
    SDL_HapticEffectID id[FX_COUNT];
    SDL_HapticEffect fx[FX_COUNT];
    float sent[FX_COUNT];   // the value last sent (coefficient, level or magnitude, 0..1 or -1..1), to skip repeats
    uint16_t sent_period[FX_COUNT];
    uint64_t sent_at[FX_COUNT];
    uint64_t run_at[FX_COUNT];   // the last start of an effect that ends by itself (FX_LIFE_MS)
    // the constant force's sign: +1 a positive level turns the wheel right, -1 left, 0 not known yet (no constant force
    // then). SDL takes a direction as where a force comes from, and drivers read it either way: a wrong sign makes the
    // soft lock push past the lock and the slide pull into the turn (a T248 held a drift at full lock). The wheels
    // measured start with theirs (known_sign); dir_test confirms or finds it.
    int sign, known, test_tries;
    uint64_t test_at, test_next;
    float test_from;
} D = {.failed_joy = -1};

static void close_device(void) {
    if (!D.h) return;
    SDL_StopHapticEffects(D.h);
    SDL_CloseHaptic(D.h);
    rt_log("input: wheel force feedback closed");
    D.h = NULL, D.joy = 0, ffb_player = -1;
    wheel_set_ffb(0);
}

// The effects that push or shake (the constant force, the rumble) last FX_LIFE_MS and are started again; the
// conditions (spring, damper, friction) only answer the wheel's own movement and stay
static int ends_by_itself(int k) { return k == FX_CONSTANT || k == FX_HEAVY || k == FX_LIGHT; }

static void condition(SDL_HapticEffect *e, SDL_HapticEffectType type) {
    memset(e, 0, sizeof *e);
    e->type = type;
    e->condition.type = type;
    e->condition.length = SDL_HAPTIC_INFINITY;
    e->condition.direction.type = SDL_HAPTIC_CARTESIAN;
    e->condition.direction.dir[0] = 1;
    e->condition.right_sat[0] = e->condition.left_sat[0] = 0xffff;
}

static void make_effects(void) {
    SDL_HapticEffect *e = D.fx;
    condition(&e[FX_SPRING], SDL_HAPTIC_SPRING);
    condition(&e[FX_DAMPER], SDL_HAPTIC_DAMPER);
    condition(&e[FX_FRICTION], SDL_HAPTIC_FRICTION);
    memset(&e[FX_CONSTANT], 0, sizeof e[FX_CONSTANT]);
    e[FX_CONSTANT].type = SDL_HAPTIC_CONSTANT;
    e[FX_CONSTANT].constant.type = SDL_HAPTIC_CONSTANT;
    e[FX_CONSTANT].constant.length = FX_LIFE_MS;
    e[FX_CONSTANT].constant.direction.type = SDL_HAPTIC_CARTESIAN;
    e[FX_CONSTANT].constant.direction.dir[0] = 1;
    // the rumble as a square wave where the wheel has one: a geared or belted wheel smooths a sine of the game's small
    // values into nothing (a T248 played item boxes, mud and hits as almost nothing with a sine, 29/11/2026), and a
    // square's edges are what a pad's motor feels like
    uint16_t wave = SDL_GetHapticFeatures(D.h) & SDL_HAPTIC_SQUARE ? SDL_HAPTIC_SQUARE : SDL_HAPTIC_SINE;
    for (int k = FX_HEAVY; k <= FX_LIGHT; k++) {
        memset(&e[k], 0, sizeof e[k]);
        e[k].type = wave;
        e[k].periodic.type = wave;
        e[k].periodic.length = FX_LIFE_MS;
        e[k].periodic.direction.type = SDL_HAPTIC_CARTESIAN;
        e[k].periodic.direction.dir[0] = 1;
        e[k].periodic.period = k == FX_HEAVY ? 50 : 20;
    }
    char made[160] = "";
    for (int k = 0; k < FX_COUNT; k++) {
        D.id[k] = -1, D.sent[k] = 0, D.sent_period[k] = 0, D.sent_at[k] = 0, D.run_at[k] = 0;
        if (!SDL_HapticEffectSupported(D.h, &e[k])) continue;
        D.id[k] = SDL_CreateHapticEffect(D.h, &e[k]);
        if (D.id[k] < 0) {
            rt_log("input: wheel %s effect not created (%s)", fx_names[k], SDL_GetError());
            continue;
        }
        if (!SDL_RunHapticEffect(D.h, D.id[k], ends_by_itself(k) ? 1 : SDL_HAPTIC_INFINITY))
            rt_log("input: wheel %s effect does not run (%s)", fx_names[k], SDL_GetError());
        D.run_at[k] = kern_now_ns();
        SDL_strlcat(made, made[0] ? ", " : "", sizeof made), SDL_strlcat(made, fx_names[k], sizeof made);
    }
    rt_log("input: wheel force feedback effects: %s", made[0] ? made : "none");
}

// The force feedback device for joystick j. SDL_OpenHapticFromJoystick first; but a wheel's maker may give force feedback
// through another device than the one SDL reads its axes from (Thrustmaster's driver adds "Thrustmaster Wheel FFB",
// 044f:b65d, beside the wheel's own HID device; a generic name such as "44F B696" is the sign), so then every haptic
// device SDL lists is logged and the one of the same maker (by name), else the only one, is taken.
static SDL_Haptic *haptic_for(SDL_Joystick *j) {
    if (SDL_IsJoystickHaptic(j)) {
        SDL_Haptic *h = SDL_OpenHapticFromJoystick(j);
        if (h) return h;
        rt_log("input: wheel force feedback: SDL_OpenHapticFromJoystick failed (%s)", SDL_GetError());
    }
    int nj = 0;
    SDL_JoystickID *js = SDL_GetJoysticks(&nj);
    for (int i = 0; js && i < nj; i++)   // for a report: every controller SDL sees, so the wheel's other devices show
        rt_log("input: joystick %d: \"%s\" %04x:%04x type %d", i, SDL_GetJoystickNameForID(js[i]) ? SDL_GetJoystickNameForID(js[i]) : "?",
               SDL_GetJoystickVendorForID(js[i]), SDL_GetJoystickProductForID(js[i]), (int)SDL_GetJoystickTypeForID(js[i]));
    SDL_free(js);
    int n = 0, pick = -1, makers = 0;
    SDL_HapticID *ids = SDL_GetHaptics(&n);
    rt_log("input: %d haptic devices", n);
    uint16_t vendor = SDL_GetJoystickVendor(j);
    // the makers' names as their drivers spell them, by USB vendor id
    const char *maker = vendor == 0x044f ? "thrustmaster" : vendor == 0x046d ? "logitech" : vendor == 0x0eb7 ? "fanatec" :
                        vendor == 0x346e ? "moza" : vendor == 0x11ff ? "pxn" : NULL;
    for (int i = 0; ids && i < n; i++) {
        const char *name = SDL_GetHapticNameForID(ids[i]);
        rt_log("input: haptic device %d: \"%s\"", i, name ? name : "?");
        if (maker && name) {
            char low[128];
            SDL_strlcpy(low, name, sizeof low);
            for (char *c = low; *c; c++) *c = (char)SDL_tolower(*c);
            if (SDL_strstr(low, maker) && !makers++) pick = i;
        }
    }
    if (pick < 0 && n == 1) pick = 0;   // one force feedback device on the system: the wheel's
    SDL_Haptic *h = pick >= 0 ? SDL_OpenHaptic(ids[pick]) : NULL;
    if (pick >= 0 && !h) rt_log("input: haptic device %d does not open (%s)", pick, SDL_GetError());
    if (h) rt_log("input: wheel force feedback through haptic device %d \"%s\" (not the joystick SDL reads)", pick,
                  SDL_GetHapticName(h));
    SDL_free(ids);
    return h;
}

// The constant force's sign of the wheels measured with dir_test, so a failed test (the window not in front, a hand
// on the wheel) never falls back to a guess: a T248 took +1 after three failed tests online and held every drift at
// full lock (29/11/2026). 0: not measured yet.
static int known_sign(uint16_t vendor, uint16_t product) {
    if (vendor == 0x044f && product == 0xb696) return -1;   // Thrustmaster T248 (advanced mode), Thrustmaster's driver
    return 0;
}

static void open_device(SDL_Gamepad *g, int player) {
    SDL_Joystick *j = SDL_GetGamepadJoystick(g);
    SDL_JoystickID jid = SDL_GetJoystickID(j);
    if (D.h && D.joy == jid) { D.player = player, ffb_player = player; return; }
    close_device();
    if (jid == (SDL_JoystickID)D.failed_joy) return;   // logged once; not tried again until another wheel comes
    if (!(D.h = haptic_for(j))) {
        rt_log("input: wheel \"%s\" has no force feedback SDL can open (%s): is its maker's PC driver installed?",
               SDL_GetJoystickName(j), SDL_GetError());
        D.failed_joy = (int)jid;
        return;
    }
    D.joy = jid, D.player = player, ffb_player = player;
    D.known = D.sign = known_sign(SDL_GetJoystickVendor(j), SDL_GetJoystickProduct(j));
    D.test_tries = 0, D.test_at = 0, D.test_next = kern_now_ns() + 1500000000ull;   // after the wheel settles
    if (!D.sign)
        rt_log("input: wheel force direction not known for %04x:%04x: no steering forces (soft lock, slide) until the "
               "test in the menus finds it", SDL_GetJoystickVendor(j), SDL_GetJoystickProduct(j));
    uint32_t feat = SDL_GetHapticFeatures(D.h);
    // the driver's own centring spring (on by default in the Thrustmaster and Logitech panels) would fight ours
    if (feat & SDL_HAPTIC_AUTOCENTER) SDL_SetHapticAutocenter(D.h, 0);
    if (feat & SDL_HAPTIC_GAIN) SDL_SetHapticGain(D.h, 100);
    rt_log("input: wheel force feedback open on \"%s\" (player %d, features %#x, %d effects at once)", SDL_GetHapticName(D.h),
           player + 1, feat, SDL_GetMaxHapticEffectsPlaying(D.h));
    make_effects();
    wheel_set_ffb(1);
    wheel_set_ffb_name(SDL_GetHapticName(D.h));   // the menu shows the driver's name over a generic one (044f:b696)
}

// Sends effect k when its value moved by more than 1 % (or its period changed), and every REFRESH_NS regardless
static void send(int k, float v, uint16_t period, uint64_t now) {
    if (D.id[k] < 0) return;
    if (fabsf(v - D.sent[k]) < 0.01f && period == D.sent_period[k] && now - D.sent_at[k] < REFRESH_NS) return;
    SDL_HapticEffect *e = &D.fx[k];
    switch (k) {
    case FX_SPRING: case FX_DAMPER: case FX_FRICTION: {
        int16_t c = (int16_t)(wheel_clamp(v, 0, 1) * 32767);
        e->condition.right_coeff[0] = e->condition.left_coeff[0] = c;
        break;
    }
    case FX_CONSTANT:
        e->constant.level = (int16_t)(wheel_clamp(v, -1, 1) * 32767);
        break;
    default:
        e->periodic.magnitude = (int16_t)(wheel_clamp(v, 0, 1) * 32767);
        if (period) e->periodic.period = period;
        break;
    }
    if (!SDL_UpdateHapticEffect(D.h, D.id[k], e)) {
        static int warned;
        if (!warned++) rt_log("input: wheel %s update failed (%s)", fx_names[k], SDL_GetError());
    }
    D.sent[k] = v, D.sent_period[k] = period, D.sent_at[k] = now;
    // started again well before it ends (a start restarts the wave's phase: twice a second is not felt)
    if (ends_by_itself(k) && now - D.run_at[k] >= FX_RESTART_NS) {
        SDL_RunHapticEffect(D.h, D.id[k], 1);
        D.run_at[k] = now;
    }
}

// The constant force's direction, found by the wheel itself: away from a race, with the wheel near the centre and still,
// a light push (0.3) for 250 ms with every other force off, and the way the wheel turned gives the sign. A turn under
// 3 degrees (hands holding it, the window not in front so the angle is not read) says nothing: tried again 5 s later.
// A wheel whose sign is known (known_sign) keeps it after three such tries; one whose sign is not keeps trying in the
// menus, without steering forces meanwhile. Returns 1 while the test owns the forces.
#define DIR_PUSH 0.3f
#define DIR_PUSH_NS 250000000ull
static int dir_test(const WheelState *w, int racing, uint64_t now) {
    if (D.test_tries < 0 || (D.known && D.test_tries >= 3)) return 0;
    if (D.test_at) {   // running
        if (now - D.test_at < DIR_PUSH_NS) {
            send(FX_CONSTANT, DIR_PUSH, 0, now);
            return 1;
        }
        float moved = w->angle - D.test_from;
        D.test_at = 0, D.test_tries++;
        send(FX_CONSTANT, 0, 0, now);
        if (fabsf(moved) >= 3) {
            int was = D.known;
            D.sign = moved > 0 ? 1 : -1, D.test_tries = -1;
            rt_log("input: wheel force direction: a positive push turned it %.0f degrees %s, sign %+d%s", fabsf(moved),
                   moved > 0 ? "right" : "left", D.sign, was && was != D.sign ? " (not the measured one: a driver setting?)" : "");
        } else {
            rt_log("input: wheel force direction: the push turned it %.1f degrees (held, or the window not in front?), %s",
                   moved, !D.known ? (D.test_tries < 3 ? "no steering forces yet (MKW_WHEEL_FFB_INVERT picks one), "
                                      "trying again in 5 s" : "no steering forces yet (MKW_WHEEL_FFB_INVERT picks one), "
                                      "trying again in 30 s")
                   : D.test_tries < 3 ? "trying again in 5 s" : "keeping the measured sign");
            // an unknown wheel keeps trying, but after three misses only every 30 s: a push every 5 s in the menus
            // forever bothers a player who holds the wheel
            D.test_next = now + (D.test_tries < 3 ? 5000000000ull : 30000000000ull);
        }
        return 0;
    }
    if (racing || race_scene_on() || now < D.test_next || fabsf(w->angle) > 45) return 0;   // menus only, not a pause
    D.test_at = now, D.test_from = w->angle;
    send(FX_SPRING, 0, 0, now), send(FX_DAMPER, 0, 0, now), send(FX_FRICTION, 0, 0, now);
    send(FX_HEAVY, 0, 0, now), send(FX_LIGHT, 0, 0, now);
    send(FX_CONSTANT, DIR_PUSH, 0, now);
    return 1;
}

// Under input.c's lock, briefly: the wheel's haptic device opened (or kept: one comparison when it is the same wheel),
// and the player it steers for in *ctx; -1 without force feedback
static void find(SDL_Gamepad *g, int player, void *ctx) {
    int *out = ctx;
    *out = -1;
    settings();
    plat_mutex_lock(&dlock);
    if (!ended) {
        if (!S.on || S.master <= 0) close_device();
        else open_device(g, player);
        if (D.h) *out = player;
    }
    plat_mutex_unlock(&dlock);
}

// Outside input.c's lock, under dlock: the forces from the road, the steering and the game's vibration
static void drive(int player) {
    if (ended || !D.h) return;
    uint64_t now = kern_now_ns();
    WheelState w;
    wheel_state(&w);
    WheelFeel f = {0};
    float heavy = 0, light = 0, heavy_hz = 160, light_hz = 320;
    int racing;
    plat_mutex_lock(&flock);
    racing = feel[player].at && now - feel[player].at < STALE_FEEL_NS;   // a source that calls wheel_feel wins
    if (racing) f = feel[player].f;
    if (vib[player].at && now - vib[player].at < STALE_VIB_NS)
        heavy = vib[player].heavy, light = vib[player].light, heavy_hz = vib[player].heavy_hz, light_hz = vib[player].light_hz;
    plat_mutex_unlock(&flock);
    if (!racing) racing = kart_feel_poll(player, &f);   // else the game's chase camera (kart_feel.c)
    if (dir_test(&w, racing, now)) return;

    // The yaw's sign, checked against the player: steering right turns a kart right, so over a few seconds of
    // driving the steering times the yaw rate is positive. Negative means the camera's world turns the other way
    // (mirror mode draws the course flipped; a camera convention the code got wrong): the slide's pull would go into
    // the turn, so the yaw is flipped. The soft lock does not depend on it.
    static float corr;
    static int yaw_sign = 1;
    if (racing && !f.air && f.speed > 0.3f && fabsf(w.steer) > 0.1f && !wheel_drifting()) {   // a drift may counter-steer
        corr += (w.steer * f.yaw_rate * (float)yaw_sign - corr) * 0.003f;   // about 3 s at 125 Hz
        if (corr < -0.02f) {
            yaw_sign = -yaw_sign, corr = -corr;
            rt_log("input: wheel road feel: the kart turns against the steering, yaw sign now %+d (mirror mode?)", yaw_sign);
        }
    }
    f.yaw_rate *= (float)yaw_sign;

    // off the road (menus, a pause, no camera yet) the wheel holds a light centre, so it does not flop
    WheelRoad r = {racing ? f.speed : 0.25f, racing ? f.yaw_rate : 0, racing ? f.vert_jolt : 0, racing && f.air,
                   racing && wheel_drifting()};
    WheelForces fo = wheel_road_forces(&r, w.steer, S.spring, S.damper, S.road, S.bumps, S.air);
    float constant = fo.constant + wheel_soft_lock(w.angle, (float)wheel_lock_degrees()) * S.softlock;
    constant = wheel_min_force(wheel_clamp(constant, -1, 1) * S.master, S.min);
    // 0 while the direction is not known: no push that could go the wrong way, unless the menu's invert picks one
    // (a wheel whose test never succeeds would otherwise have no steering force at all)
    constant *= (float)(D.sign ? D.sign : S.invert ? 1 : 0);
    if (S.invert) constant = -constant;   // the menu's override, over the tested sign

    send(FX_SPRING, fo.spring * S.master, 0, now);
    send(FX_DAMPER, fo.damper * S.master, 0, now);
    send(FX_FRICTION, 0.08f * S.friction * S.master, 0, now);
    send(FX_CONSTANT, constant, 0, now);
    float bump = wheel_bump_pulse(r.vert_jolt, S.bumps) * S.master, game = wheel_rumble_level(heavy, S.rumble * S.master);
    if (bump > game) send(FX_HEAVY, bump, WHEEL_BUMP_PERIOD_MS, now);   // a landing's or a hit's thud
    else send(FX_HEAVY, game, wheel_rumble_period_ms(heavy_hz), now);
    send(FX_LIGHT, wheel_rumble_level(light, S.rumble * S.master * 0.7f), wheel_rumble_period_ms(light_hz), now);
}

static void no_op(SDL_Gamepad *g, int player, void *ctx) { (void)g, (void)player, (void)ctx; }

// Also before the start screen's SDL_Quit (launcher.cpp, #1004): after it the thread touches the device no more, so
// only SDL closes it.
void wheel_ffb_shutdown(void) {
    // the crash handler may come here from the thread that holds dlock (a crash inside a send): never wait on it
    // then, stop the effects anyway; a wheel left under force is worse than a call racing a dead thread
    int locked = plat_mutex_trylock(&dlock);
    if (!locked) {   // the thread is mid-send: give it 50 ms to finish, as long as a slow driver's report takes
        for (int i = 0; i < 50 && !(locked = plat_mutex_trylock(&dlock)); i++) plat_wait_ns(1000000ull);
    }
    ended = 1;
    if (D.h) {
        SDL_StopHapticEffects(D.h);   // not closed: SDL may already be shutting down; the process ends next
        rt_log("input: wheel force feedback stopped (the game ends)");
    }
    if (locked) plat_mutex_unlock(&dlock);
}

// Without a wheel (every player with a gamepad, MKW_WHEEL=0) the thread looks for one twice a second and SDL's haptic
// subsystem is not started here: at 125 Hz it took the input lock the game's polls take 125 times a second for
// nothing (review of #966). input.c starts haptic before the joystick scan when the settings ask for a wheel.
#define IDLE_NS 500000000ull
static void ffb_main(void *arg) {
    (void)arg;
    int haptic = 0, wheel = 0;
    uint64_t next = plat_now_ns();
    for (;;) {
        next += wheel ? TICK_NS : IDLE_NS;
        { uint64_t t = plat_now_ns(); if (next > t) plat_wait_ns(next - t); }
        if (!haptic && input_wheel_locked(no_op, NULL)) {
            if (!SDL_InitSubSystem(SDL_INIT_HAPTIC)) {
                rt_log("input: no force feedback (SDL haptic init: %s)", SDL_GetError());
                return;
            }
            haptic = 1;
        }
        int player = -1;
        wheel = haptic && input_wheel_locked(find, &player);
        plat_mutex_lock(&dlock);
        if (player >= 0) drive(player);
        // the wheel went away (unplugged, MKW_WHEEL=0); once ended, the device is SDL_Quit's to close (#1004)
        else if (D.h && !ended) close_device();
        plat_mutex_unlock(&dlock);
        if (ended) return;
        uint64_t now = plat_now_ns();
        if (now > next + 100 * TICK_NS) next = now;   // a long stall (sleep, debugger): no catch-up burst
    }
}

void wheel_ffb_start(void) {
    static int started;
    if (started++) return;
    if (!plat_thread_spawn(ffb_main, NULL, "wheel ffb", 0)) rt_log("input: cannot start the wheel force feedback thread");
}
