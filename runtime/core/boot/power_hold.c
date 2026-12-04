// MKW_POWER_PROFILE (default on; off; "ab" holds it in the B blocks only, MKW_AB): on Linux the system's "performance"
// power profile held while the game runs, through power-profiles-daemon (plat_power_hold, linux_power.c). The daemon
// lets it go when the game ends, a crash included, and when the player picks another profile; the profile they had
// comes back by itself. Settings > Graphics, live: the thread reads the setting twice a second.
// Why: the frame's work is spread over many threads, each lightly loaded, and the default "balanced" profile keeps
// such cores at a low clock. #1081 (Core Ultra X7 358H, Panther Lake: 4 P + 8 E + 4 LP-E, Arc B390, Linux, 2-player
// race at 1080, game 1.8.0; the player's in-run A/B switching the profile every 15-20 s, 03/12/2026): 28.2 fps with
// "balanced" against 40.7 with "performance" at MKW_FPS=60, 26.4 against 29.5 at 30. Windows has no such hold; the
// process opts out of power throttling there (win32.c).
#include <stdint.h>

#include "host.h"
#include "platform/platform.h"

#ifndef _WIN32
// Held or released as the setting and, with "ab", the A/B blocks say; the daemon applies a change at once.
static void power_main(void *arg) {
    (void)arg;
    char why[256];
    int held = 0, changes = 0;
    for (;;) {
        int mode = rt_knob("POWER_PROFILE", "1"), want = RT_KNOB_ON(mode);
        if (want && !held) {
            if (!plat_power_hold("performance", "Mario Kart World recompilation running", "mkw-recomp", why,
                                 sizeof why)) {
                rt_log("power: the power profile left as it is: %s (MKW_POWER_PROFILE)", why);
                return;   // no daemon or no D-Bus: nothing to switch later either
            }
            held = 1;
            if (!changes++)
                rt_log("power: the \"performance\" power profile held while the game runs%s (%s; MKW_POWER_PROFILE)",
                       mode == 2 ? ", in the B blocks" : "", why);
        } else if (!want && held) {
            plat_power_release();
            held = 0;
            if (!changes++) rt_log("power: the power profile released (MKW_POWER_PROFILE)");
        }
        plat_sleep_ms(500);
    }
}

#endif

void power_hold_start(void) {
#ifndef _WIN32
    // the D-Bus call waits up to 2 s for the daemon: never on the boot path
    if (!plat_thread_spawn(power_main, NULL, "power", 0)) rt_log("power: no thread");
#endif
}
