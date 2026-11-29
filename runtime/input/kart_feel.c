// The kart's state for a racing wheel's road feel (wheel_ffb.c), from the game's own camera: Mario Kart World's chase
// camera follows each player's kart, so its motion is the kart's (with the camera's lag, a few frames, which the
// effects smooth anyway). No memory of the game's kart object is read: the camera block (vertex c4, the one the
// temporal upscalers read, vk_temporal.c) is the same on every game version.
//
// The replay thread hands over each frame's scene cameras (wheel_feel_camera: their inverse view, three rows of four
// floats, the camera's axes and position in the world) and the frame's end (wheel_feel_frame): in split screen one
// camera per player, drawn in player order at the same size, so the largest ones of a frame in the order they first
// appear are players 1, 2, ... (reflections, shadows and the minimap draw smaller). Copying them costs the replay
// thread 48 bytes per camera and only while wheel_feel_wanted(); the derivatives are made on the force feedback's
// thread (kart_feel_poll), which owns the history.
//
// What comes out (WheelFeel, wheel.h): speed against the highest speed seen lately (the world's units are the game's
// own; a decaying peak keeps 0..1 meaningful across classes, 50cc to 200cc), the yaw rate, a jolt (a landing from the
// air, or a hit: the speed cut short within a few frames) and air time (falling or gliding: the camera dropping for a while).
// MKW_WHEEL_FEEL_LOG=1 logs the raw values four times a second for tuning.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "input.h"
#include "platform/platform.h"
#include "wheel.h"
#include "wheel_math.h"

enum { CAMS_MAX = 16 };

// The replay thread's collection for the frame being recorded (MKW_REPLAY_PAR records on several threads: clock)
static PlatMutex clock_ = PLAT_MUTEX_INIT;
static struct { uintptr_t key; uint32_t area; float m[12]; } cams[CAMS_MAX];
static int ncams;

// Published per player at each frame's end; seq tells the poller a new one came
static struct { float m[12]; uint64_t at, seq; } pub[INPUT_MAX_PLAYERS];

int wheel_feel_wanted(void) { return wheel_owns_rumble_any(); }

void wheel_feel_camera(uintptr_t key, const float inv_view[12], uint32_t w, uint32_t h) {
    plat_mutex_lock(&clock_);
    int i = 0;
    while (i < ncams && cams[i].key != key) i++;
    if (i == ncams && ncams < CAMS_MAX) {
        cams[i].key = key, cams[i].area = w * h;
        memcpy(cams[i].m, inv_view, sizeof cams[i].m);
        ncams++;
    }
    plat_mutex_unlock(&clock_);
}

void wheel_feel_frame(void) {
    plat_mutex_lock(&clock_);
    uint32_t big = 0;
    for (int i = 0; i < ncams; i++)
        if (cams[i].area > big) big = cams[i].area;
    uint64_t now = kern_now_ns();
    int p = 0;
    for (int i = 0; i < ncams && p < INPUT_MAX_PLAYERS; i++)
        if (cams[i].area * 10ull >= big * 9ull) {   // the players' views: the frame's largest, within 10 %
            memcpy(pub[p].m, cams[i].m, sizeof pub[p].m);
            pub[p].at = now, pub[p].seq++;
            p++;
        }
    ncams = 0;
    plat_mutex_unlock(&clock_);
}

// The force feedback thread's history per player
typedef struct {
    uint64_t seq, at;
    float pos[3], yaw, vy, speed, yaw_rate, peak, jolt, fall_s, air_s;
    float recent[16];      // the smoothed speed over the last frames (ring), for a hit's sudden stop
    uint64_t recent_at[16];
    int have, n;
} Hist;
static Hist hist[INPUT_MAX_PLAYERS];

static float wrap_pi(float a) {
    while (a > (float)M_PI) a -= 2 * (float)M_PI;
    while (a < -(float)M_PI) a += 2 * (float)M_PI;
    return a;
}

int kart_feel_poll(int player, WheelFeel *out) {
    if (player < 0 || player >= INPUT_MAX_PLAYERS) return 0;
    float m[12];
    uint64_t seq, at;
    plat_mutex_lock(&clock_);
    seq = pub[player].seq, at = pub[player].at;
    memcpy(m, pub[player].m, sizeof m);
    plat_mutex_unlock(&clock_);
    Hist *h = &hist[player];
    uint64_t now = kern_now_ns();
    if (!at || now - at > 200000000ull) { h->have = 0; return 0; }   // no camera for 200 ms: a menu, a pause
    // only while the player drives (race_scene.c: from the countdown to the finish, free roam too): the title's
    // attract demo cuts between cameras, which read as jolts and turns, and rocked the wheel (a T248, 28/11/2026)
    if (!race_scene_on()) { h->have = 0; return 0; }
    // a matrix with a NaN or an infinity (a camera the game has not filled) would keep the speed NaN, and the clamps take
    // NaN as their top: full force (review of #966)
    for (int i = 0; i < 12; i++)
        if (!isfinite(m[i])) { h->have = 0; return 0; }
    if (seq != h->seq) {
        // the inverse view's rows: x, y, z of the camera's right, up and back axes, and its position, in column 3
        float pos[3] = {m[3], m[7], m[11]};
        float back_x = m[2], back_z = m[10];
        // the way the camera looks, about the world's up axis (+y); looking nearly straight up or down (riding a
        // wall, a vertical drop) the heading is noise: the last one holds
        float yaw = back_x * back_x + back_z * back_z > 0.09f || !h->have ? atan2f(-back_x, -back_z) : h->yaw;
        float dt = h->have ? (float)(at - h->at) * 1e-9f : 0;
        float dx = pos[0] - h->pos[0], dy = pos[1] - h->pos[1], dz = pos[2] - h->pos[2];
        float step = sqrtf(dx * dx + dz * dz);
        // a camera cut (respawn, replay angle, the next race) jumps: start again from here. Measured against the
        // speed now (twice it plus half the top speed, a boost's surge fits) and a turn over 1.5 rad in one frame: the
        // first test, four times the peak, let a respawn through as speed 90 against 25 and yaw 15 rad/s, and the
        // inflated peak then made every force weaker for a minute (a T248 in free roam, 29/11/2026)
        float ref0 = h->peak > 1 ? h->peak : 1;
        float reach = (h->speed * 2 + ref0 * 0.5f) * dt + 0.5f;
        if (!h->have || dt <= 0 || dt > 0.25f || (h->n > 8 && (step > reach || fabsf(dy) > reach)) ||
            fabsf(wrap_pi(yaw - h->yaw)) > 1.5f) {
            float peak = h->peak;   // the class's top speed outlives a cut (a respawn is not a slower course)
            memset(h, 0, sizeof *h);
            memcpy(h->pos, pos, sizeof h->pos);
            h->yaw = yaw, h->have = 1, h->seq = seq, h->at = at, h->peak = peak;
        } else {
            float speed = step / dt, vy = dy / dt;
            // the right-hand world turns counter-clockwise for a positive yaw seen from above: right is negative
            float yaw_rate = -wrap_pi(yaw - h->yaw) / dt;
            float ay = (vy - h->vy) / dt;
            h->speed += 0.35f * (speed - h->speed);
            h->yaw_rate += 0.3f * (yaw_rate - h->yaw_rate);
            h->n++;
            // the top speed lately: up over half a second (one fast frame is not a top speed), down over about a
            // minute (another class, a slower course)
            h->peak = h->speed > h->peak ? h->peak + (h->speed - h->peak) * wheel_clamp(dt / 0.5f, 0, 1)
                                         : h->peak * (1 - dt / 60);
            float ref = h->peak > 1e-3f ? h->peak : 1;
            // a landing: down from the air (a fifth of a second of it) or a fast fall, stopped the next frame; as hard
            // as the fall was fast. A downhill road falls at a sixth of the top speed too, and its camera's jitter
            // read as landings (51 of them in eight minutes of free roam, 29/11/2026)
            int falling = h->air_s > 0.2f || h->vy < -ref / 3;
            float jolt = falling && vy > h->vy * 0.3f ? wheel_clamp(-h->vy / (ref * 0.6f), 0.3f, 1) : 0;
            // a hit (a wall, a kart, an item): the speed down by 22 % of the top speed within 150 ms (30 % missed most
            // hits on a T248, 29/11/2026). The hardest braking loses less, a hit stops the kart at once; by time, not frames (30 fps, 120 fps)
            int slot = h->n % 16;
            float drop = 0;
            for (int i = 0; i < 16; i++)
                if (h->recent_at[i] && at - h->recent_at[i] <= 150000000ull && h->recent[i] - h->speed > drop * ref)
                    drop = (h->recent[i] - h->speed) / ref;
            h->recent[slot] = h->speed, h->recent_at[slot] = at;
            float hit = drop > 0.22f ? wheel_clamp(drop * 2, 0.4f, 1) : 0;
            if (hit > jolt) jolt = hit;
            h->jolt = jolt > h->jolt ? jolt : h->jolt * expf(-dt / 0.15f);   // a thud long enough to feel
            // in the air: the fall speeding up (gravity, not a slope, whose descent holds steady) for a fifth of a
            // second, or falling faster than a third of the top speed (a drop off a ramp); a slope gave 6 s of "air"
            h->fall_s = (ay < -1.5f * ref && vy < 0) || vy < -ref / 3 ? h->fall_s + dt : 0;
            h->air_s = h->fall_s;
            h->vy = vy;
            memcpy(h->pos, pos, sizeof h->pos);
            h->yaw = yaw, h->seq = seq, h->at = at;
            static int log_on = -1;
            static uint64_t log_at;
            if (log_on < 0) log_on = cfg_get("MKW_WHEEL_FEEL_LOG") && atoi(cfg_get("MKW_WHEEL_FEEL_LOG")) > 0;   // a diagnostic knob
            if (log_on && now - log_at > 250000000ull) {
                log_at = now;
                rt_log("wheel feel: player %d speed %.2f (peak %.2f) yaw %.3f rad/s vy %.2f ay %.1f jolt %.2f fall %.2f s",
                       player + 1, h->speed, h->peak, h->yaw_rate, vy, ay, h->jolt, h->fall_s);
            }
        }
    }
    float ref = h->peak > 1e-3f ? h->peak : 1;
    out->speed = wheel_clamp(h->speed / ref, 0, 1);
    out->yaw_rate = h->yaw_rate;
    out->vert_jolt = h->jolt;
    out->air = h->fall_s > 0.2f;
    return 1;
}
