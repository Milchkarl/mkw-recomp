// --probe-wheel: the racing wheel's maths (input/wheel_math.h) without a wheel: the steering curve (lock, dead zones,
// linearity, symmetry), pedal calibration in both directions, the accelerator's threshold and pulse (the share of
// frames pressed follows the travel), the soft lock's wall, the minimum force, the road's forces against speed, air
// and yaw, and the rumble bands' periods. Run: build/mkw --probe-wheel (exit status 1 on a failure).
#include <math.h>
#include <stdio.h>

#include "host.h"
#include "wheel_math.h"

static int fails;

static void near(const char *what, double got, double want, double tol) {
    int ok = fabs(got - want) <= tol;
    if (!ok) fails++;
    printf("%s wheel: %-52s %9.4f (want %.4f +- %.4f)\n", ok ? "ok  " : "FAIL", what, got, want, tol);
}

static void truth(const char *what, int cond) {
    if (!cond) fails++;
    printf("%s wheel: %s\n", cond ? "ok  " : "FAIL", what);
}

int probe_wheel(void) {
    // steering: a 900-degree wheel with a 270-degree lock
    near("full scale raw is half the range", wheel_angle(32767, 900), 450, 0.01);
    near("half the lock is half the steering", wheel_steer(67.5f, 270, 0, 0, 1), 0.5, 1e-4);
    near("the lock is full steering", wheel_steer(135, 270, 0, 0, 1), 1, 1e-4);
    near("past the lock stays at full", wheel_steer(400, 270, 0, 0, 1), 1, 1e-4);
    near("left is the mirror of right", wheel_steer(-67.5f, 270, 0, 0, 1), -0.5, 1e-4);
    near("inside the inner dead zone is centre", wheel_steer(5, 270, 0.1f, 0, 1), 0, 1e-4);
    near("the outer dead zone reaches full early", wheel_steer(135 * 0.9f, 270, 0, 0.1f, 1), 1, 1e-3);
    truth("linearity 2 is finer near the centre", wheel_steer(40, 270, 0, 0, 2) < wheel_steer(40, 270, 0, 0, 1));
    truth("linearity 0.5 is quicker off the centre", wheel_steer(40, 270, 0, 0, 0.5f) > wheel_steer(40, 270, 0, 0, 1));
    float prev = -2;
    int monotonic = 1;
    for (int a = -200; a <= 200; a++) {
        float s = wheel_steer((float)a, 270, 0.05f, 0.05f, 1.6f);
        if (s < prev) monotonic = 0;
        prev = s;
    }
    truth("the steering never turns back as the wheel turns", monotonic);

    // pedals: either direction of travel, dead zones at both ends
    near("a pedal at rest reads 0", wheel_pedal(-32768, -32768, 32767, 0.05f, 0.05f), 0, 1e-4);
    near("a pedal fully down reads 1", wheel_pedal(32767, -32768, 32767, 0.05f, 0.05f), 1, 1e-4);
    near("a reversed pedal halfway reads one half", wheel_pedal(0, 32767, -32767, 0, 0), 0.5, 1e-3);
    near("a pedal in its inner dead zone reads 0", wheel_pedal(-30000, -32768, 32767, 0.05f, 0.05f), 0, 1e-4);
    near("an uncalibrated pedal reads 0", wheel_pedal(12345, 0, 0, 0, 0), 0, 0);

    // the accelerator
    float st = 0;
    truth("below the threshold A stays up", !wheel_throttle(0.2f, 0.25f, 0, &st));
    truth("past the threshold A goes down", wheel_throttle(0.3f, 0.25f, 0, &st));
    truth("just under it A stays down (hysteresis)", wheel_throttle(0.23f, 0.25f, 0, &st));
    truth("well under it A comes up", !wheel_throttle(0.15f, 0.25f, 0, &st));
    for (int k = 1; k <= 9; k += 2) {
        float travel = k / 10.0f, mem = 0;
        int down = 0;
        for (int f = 0; f < 600; f++) down += wheel_throttle(travel, 0.25f, 1, &mem);
        char what[64];
        snprintf(what, sizeof what, "pulse at %d %% travel presses that share", k * 10);
        near(what, down / 600.0, travel, 0.01);
    }
    st = 0;
    truth("pulse at full travel holds A", wheel_throttle(1, 0.25f, 1, &st) && wheel_throttle(1, 0.25f, 1, &st));

    // forces
    near("inside the lock the soft lock is silent", wheel_soft_lock(130, 270), 0, 0);
    near("12 degrees past it pushes back fully", wheel_soft_lock(135 + 2 + 12, 270), -1, 1e-4);
    near("on the left it pushes right", wheel_soft_lock(-(135 + 2 + 5), 270), 0.5, 1e-4);
    near("the minimum force lifts a small force", wheel_min_force(0.01f, 0.1f), 0.1f + 0.9f * 0.01f, 1e-4);
    near("no force stays none", wheel_min_force(0, 0.1f), 0, 0);
    WheelRoad slow = {0, 0, 0, 0, 0}, fast = {1, 0, 0, 0, 0}, air = {1, 0, 0, 1, 0};
    WheelForces fs = wheel_road_forces(&slow, 0, 1, 1, 1, 1, 0.15f), ff = wheel_road_forces(&fast, 0, 1, 1, 1, 1, 0.15f);
    WheelForces fa = wheel_road_forces(&air, 0, 1, 1, 1, 1, 0.15f);
    truth("the centring is stronger at speed", ff.spring > fs.spring * 2);
    truth("the centring all but goes in the air", fa.spring < ff.spring * 0.2f);
    truth("the damper is heavier parked than at speed", fs.damper > ff.damper);
    WheelRoad right = {1, 1.5f, 0, 0, 0}, right_drift = {1, 1.5f, 0, 0, 1};
    WheelForces fr = wheel_road_forces(&right, 0.3f, 1, 1, 1, 1, 0.15f);
    WheelForces fd = wheel_road_forces(&right_drift, 0.3f, 1, 1, 1, 1, 0.15f);
    truth("a right turn's slide pulls the wheel left", fr.constant < 0);
    // a drift fought the player when it pulled harder (a T248): the same weight, and never past a quarter
    near("a drift pulls as a plain turn does", fd.constant, fr.constant, 1e-6);
    truth("the slide's pull stays under a quarter", fabsf(fr.constant) <= 0.25f);
    WheelRoad jolt = {0.5f, 0, 1, 0, 0};
    // a jolt must never push one way: near the centre the steering's sign flips, which rocked the wheel (T248)
    truth("a jolt pushes neither way, steering left", wheel_road_forces(&jolt, -0.01f, 1, 1, 1, 1, 0.15f).constant == 0);
    truth("a jolt pushes neither way, steering right", wheel_road_forces(&jolt, 0.01f, 1, 1, 1, 1, 0.15f).constant == 0);
    near("a hard landing is a full pulse", wheel_bump_pulse(1, 1), 1, 1e-4);
    // speed is felt where a race's speed moves: 85 % lighter than 100 %, a boost heavier still
    WheelRoad r85 = {0.85f, 0, 0, 0, 0}, r100 = {1, 0, 0, 0, 0}, r130 = {1.3f, 0, 0, 0, 0};
    float k85 = wheel_road_forces(&r85, 0, 1, 1, 1, 1, 0.15f).spring, k100 = wheel_road_forces(&r100, 0, 1, 1, 1, 1, 0.15f).spring;
    truth("85 % of the top speed is clearly lighter than 100 %", k85 < k100 * 0.8f);
    truth("a boost is heavier than the top speed", wheel_road_forces(&r130, 0, 1, 1, 1, 1, 0.15f).spring > k100);
    truth("the game's faintest rumble is felt", wheel_rumble_level(0.02f, 1) >= 0.3f);
    near("bumps at 0 % pulse nothing", wheel_bump_pulse(1, 0), 0, 0);

    // rumble bands
    truth("a low band has a longer period than a high one", wheel_rumble_period_ms(60) > wheel_rumble_period_ms(600));
    near("the game's lowest band plays at 12 Hz", wheel_rumble_period_ms(40), 83, 1);
    near("its highest at 80 Hz", wheel_rumble_period_ms(1250), 13, 1);

    printf("wheel: %s\n", fails ? "FAILED" : "passed");
    return fails ? 1 : 0;
}
