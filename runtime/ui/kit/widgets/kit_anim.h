// The UI kit's motion helpers: easings, a timed tween and the scroll spring. No clock of their own: every function
// takes the time (the host passes `now_ms` with each frame's input, so a test drives it).
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/cards.h EaseOut / EaseIn and page.cpp Glide,
// Knob, commit 77bbef6; after launcher/src/Mkwmp.App/Input/ScrollMotion.cs), released under MIT in this repo by its
// author.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kit {

inline float Clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float EaseOutCubic(float t) { const float u = 1 - Clamp01(t); return 1 - u * u * u; }
inline float EaseInCubic(float t) { t = Clamp01(t); return t * t * t; }
inline float EaseInOutCubic(float t) {
    t = Clamp01(t);
    return t < 0.5f ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3.0f) / 2;
}
inline float Smooth(float t) { t = Clamp01(t); return t * t * (3 - 2 * t); }

// 0..1: how far a `duration_ms` animation started at `since` is at `now`.
inline float Progress(uint64_t now, uint64_t since, float duration_ms) {
    if (duration_ms <= 0 || now >= since + static_cast<uint64_t>(duration_ms)) return 1;
    return now <= since ? 0 : static_cast<float>(now - since) / duration_ms;
}

// A value that goes to its target in a fixed time, linearly, from wherever it is (a switch's knob, a tile's pop).
struct Tween {
    float target = 0, from = 0;
    uint64_t at = 0; // 0: never set (the first target is taken at once)

    float Value(uint64_t now, float duration_ms) const { return at ? Lerp(from, target, Progress(now, at, duration_ms)) : target; }
    float To(float to, uint64_t now, float duration_ms) {
        if (!at) {
            target = from = to;
            at = now ? now : 1;
        } else if (to != target) {
            from = Value(now, duration_ms);
            target = to;
            at = now ? now : 1;
        }
        return Value(now, duration_ms);
    }
};

// One axis of a scroll viewer: a critically damped spring to the target, solved exactly for the frame; the ends
// (0 and `max`) are walls. The velocity never jumps.
struct Spring {
    float pos = 0, target = 0, vel = 0;
};

inline void Glide(Spring &sc, float dt, float max, float glide_time = 0.045f) {
    max = std::max(0.0f, max);
    dt = std::clamp(dt, 0.0f, 0.1f);
    sc.target = std::clamp(sc.target, 0.0f, max);
    sc.pos = std::clamp(sc.pos, 0.0f, max);
    const float w = 1 / glide_time, a = sc.pos - sc.target, b = sc.vel + w * a, e = std::exp(-w * dt);
    sc.pos = sc.target + (a + b * dt) * e;
    sc.vel = (b - w * (a + b * dt)) * e;
    if (sc.pos <= 0 || sc.pos >= max) {
        sc.pos = std::clamp(sc.pos, 0.0f, max);
        sc.vel = 0;
        if (sc.target <= 0 || sc.target >= max) sc.pos = sc.target;
    }
    if (std::fabs(sc.target - sc.pos) <= 0.25f && std::fabs(sc.vel) <= 6) {
        sc.pos = sc.target;
        sc.vel = 0;
    }
}

} // namespace kit
