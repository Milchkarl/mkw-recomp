// Racing wheel maths (wheel.c, wheel_ffb.c): steering and pedal curves, the force feedback mix. Pure and header-only,
// so --probe-wheel (runtime/probes/wheel_probe.c) checks it without a wheel.
#pragma once
#include <math.h>
#include <stdint.h>

static inline float wheel_clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }   // NaN -> hi

// A raw SDL axis (-32768..32767) to the wheel's angle in degrees from centre, for a wheel whose driver reports range
// degrees lock to lock (the Thrustmaster and Logitech control panels' "rotation"; the axis spans it whole).
static inline float wheel_angle(int16_t raw, float range) { return (float)raw / 32767.0f * range * 0.5f; }

// The steering the game gets, -1..1, from the angle: lock degrees lock to lock give full lock (a Forza "steering
// lock": past it the stick stays at full), dz_in and dz_out the inner and outer dead zones as fractions of half the
// lock (Forza's "steering axis dead zone inside / outside"), linearity the exponent of the curve between them (1
// straight, above 1 finer near the centre, below 1 quicker off it; Forza's "steering linearity").
static inline float wheel_steer(float angle, float lock, float dz_in, float dz_out, float linearity) {
    float half = lock > 1 ? lock * 0.5f : 0.5f;
    float x = angle / half, a = fabsf(x);
    float hi = 1 - wheel_clamp(dz_out, 0, 0.9f), lo = wheel_clamp(dz_in, 0, hi - 0.01f);
    a = wheel_clamp((a - lo) / (hi - lo), 0, 1);
    if (linearity > 0 && linearity != 1) a = powf(a, linearity);
    return x < 0 ? -a : a;
}

// A pedal's travel 0..1 from its raw axis, between the rest and full values calibrated for it (either order: some
// pedals read -32768 at rest, some 32767), with inner and outer dead zones as fractions of the travel.
static inline float wheel_pedal(int raw, int rest, int full, float dz_in, float dz_out) {
    if (rest == full) return 0;
    float t = (float)(raw - rest) / (float)(full - rest);
    float hi = 1 - wheel_clamp(dz_out, 0, 0.9f), lo = wheel_clamp(dz_in, 0, hi - 0.01f);
    return wheel_clamp((t - lo) / (hi - lo), 0, 1);
}

// The accelerator as the game's A button, which is digital in Mario Kart. Plain: down above on, up again below
// on - 0.05 (a hysteresis, so a foot resting near the threshold does not chatter). Pulse (WHEEL_THROTTLE_PULSE=1):
// part throttle presses A that share of the game's frames, spread evenly (an error accumulator, as a sigma-delta
// modulator), so half travel holds roughly half the acceleration; full travel holds it down. *state is the caller's
// memory (0 at start). Returns 1 for A down this frame.
static inline int wheel_throttle(float travel, float on, int pulse, float *state) {
    if (!pulse) {
        int down = *state > 0.5f ? travel > on - 0.05f : travel > on;
        *state = down ? 1.0f : 0.0f;
        return down;
    }
    if (travel <= 0.02f) { *state = 0; return 0; }
    if (travel >= 0.98f) { *state = 0; return 1; }
    *state += travel;
    if (*state >= 1) { *state -= 1; return 1; }
    return 0;
}

// Force feedback. Forces are -1..1 of the wheel's peak torque, positive turning it clockwise (to the right), as SDL's
// constant force with a direction of +x.

// Minimum force (Forza's "FFB min force"): belt and gear wheels have a dead band where small forces only rattle; any
// force above zero starts at min.
static inline float wheel_min_force(float f, float min) {
    float a = fabsf(f);
    if (a < 1e-4f) return 0;
    a = min + (1 - min) * wheel_clamp(a, 0, 1);
    return f < 0 ? -a : a;
}

// The soft lock: past half the steering lock (plus a 2-degree margin, so full lock itself stays free) a wall pushes back,
// rising over 10 degrees to full strength; a wheel set to a wider range then stops where the game's steering does.
static inline float wheel_soft_lock(float angle, float lock) {
    float over = fabsf(angle) - (lock * 0.5f + 2);
    if (over <= 0) return 0;
    float f = wheel_clamp(over / 10, 0, 1);
    return angle > 0 ? -f : f;
}

// What the road says through the wheel, from the kart's state (wheel_feel, kart_feel.c) and the steering:
//   centring: the self-aligning pull back to centre, stronger with speed (load sensitivity), almost gone in the air
//   or gliding (air is what stays of it there);
//   lateral: the slide's pull, the cornering load against the steering (yaw rate times speed), capped at a quarter;
//   bump: a landing's jolt, played as a short pulse on the heavy rumble (wheel_bump_pulse), never as a push.
typedef struct {
    float speed;       // 0..1 of the kart's top speed
    float yaw_rate;    // rad/s, positive to the right (clockwise seen from above)
    float vert_jolt;   // 0..1: this frame's vertical jolt
    int air;           // airborne or gliding
    int drift;         // the drift button held while turning
} WheelRoad;

typedef struct { float spring, damper, constant; } WheelForces;

// spring and damper are coefficients 0..1 for SDL's condition effects; constant is the sum of the road's constant forces,
// -1..1. Strengths are the menu's 0..2 (100 % = 1). steer is the game's steering, -1..1.
static inline WheelForces wheel_road_forces(const WheelRoad *r, float steer, float s_spring, float s_damper, float s_road,
                                            float s_bump, float air_keep) {
    WheelForces f;
    float load = r->air ? wheel_clamp(air_keep, 0, 1) : 1;
    float speed = wheel_clamp(r->speed, 0, 1);
    // the weight follows the speed where a kart's speed moves: between 60 % of the top speed and a boost's 130 %. A race
    // holds 85-100 % nearly all the time, and a weight spread over 0-100 % felt the same from start to finish (a T248,
    // 29/11/2026); now a slow corner is light, full speed firm and a boost heavier
    float weight = wheel_clamp((r->speed - 0.6f) / 0.4f, 0, 1.75f);
    // standing still a kart's wheel turns easily; at speed the trail pulls it straight (Forza's "center spring scale"
    // and "load sensitivity" together)
    f.spring = wheel_clamp(s_spring * (0.15f + 0.6f * weight) * load * 0.6f, 0, 1);
    // the damper keeps a strong spring from oscillating; light at speed, heavier parked (Forza's "wheel damper scale")
    f.damper = wheel_clamp(s_damper * (0.35f - 0.2f * speed) * (r->air ? 0.5f : 1), 0, 1);
    float lat = r->air ? 0 : wheel_clamp(r->yaw_rate * 0.35f, -1, 1) * speed;
    // the slide pulls the wheel toward the turn's outside, against the steering: weight to steer against, never more
    // than a hand holds easily. A drift is a kart's tightest turn, steered into and held there, so it gets the same
    // weight, not more: a heavier pull and a nudge into the corner made a T248 fight the player through a drift
    // (29/11/2026)
    (void)steer;
    float slide = wheel_clamp(-lat * 0.3f, -0.25f, 0.25f);
    // a jolt is not a push one way: as a constant force it followed the steering's sign, which flips around the
    // centre, and rocked the wheel left and right (a T248, 28/11/2026); it plays as a short pulse (wheel_bump_pulse)
    (void)s_bump;
    f.constant = wheel_clamp(slide * s_road, -1, 1);
    return f;
}

// A landing's jolt 0..1 as the heavy rumble's strength: a short thud at 25 Hz (WHEEL_BUMP_PERIOD_MS), scaled by the
// menu's bumps strength 0..2; the louder of it and the game's own heavy band plays.
#define WHEEL_BUMP_PERIOD_MS 40
static inline float wheel_bump_pulse(float jolt, float s_bump) { return wheel_clamp(jolt * 1.2f * s_bump, 0, 1); }

// The game's rumble band 0..1 as a periodic effect's magnitude: a wheel's motor turns a weak sine into nothing (the
// game's 0.3 at 45 % played under 15 % and a T248 did not render it, 29/11/2026), so anything the game sends starts at
// a felt 25 % and the rest scales over it; scale is the menu's rumble strength 0..2.
static inline float wheel_rumble_level(float v, float scale) {
    // the game's values are small (0.02 at the start line, 0.3 for a hit): a square root lifts them as a pad's own
    // curve does (hid's 0.6), over a floor of 25 % that a wheel's motor turns into something felt
    if (v < 0.01f || scale <= 0) return 0;
    return wheel_clamp((0.25f + 0.75f * sqrtf(wheel_clamp(v, 0, 1))) * scale, 0, 1);
}

// The game's HD rumble as a wheel's periodic effect: a band's frequency (the game sends 40..1250 Hz; a belt or gear
// wheel renders 10..80 Hz cleanly) to the period in ms SDL takes, log-mapped so the heavy band stays low and the light
// band high.
static inline uint16_t wheel_rumble_period_ms(float hz) {
    float f = hz > 1 ? hz : 160;
    float t = wheel_clamp((log2f(f) - log2f(40)) / (log2f(1250) - log2f(40)), 0, 1);   // 0..1 over the game's range
    float out = exp2f(log2f(12) + t * (log2f(80) - log2f(12)));                          // to 12..80 Hz
    return (uint16_t)wheel_clamp(1000 / out + 0.5f, 12, 84);
}
