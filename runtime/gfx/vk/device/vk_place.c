// Where the frame's threads run (vk_replay_place, from the replay thread at each present): the replay thread's own
// core, the fast cores of a hybrid CPU, the recording chunks by L3, and the submit and present threads. Split from
// vk_backend.c (03/12/2026), which had grown past 1200 lines.
#include <stdint.h>

#include "host.h"
#include "vk.h"
#include "vk_exec.h"
#include "vk_rec.h"
#include "platform/platform.h"

// MKW_REPLAY_CORE (default 1 with 6 physical cores or more and SMT, else 0; "ab" switches it with the A/B blocks): the
// replay thread alone on the last physical core (one of its logical processors, the sibling left idle) and every other
// thread off that core. Hookshot measured the replay ~1.7x slower sharing a core with the game's threads; the
// replay's recording is on the race frame's critical path (frame-carrera). rc-ab1..4
// (6 cores with SMT, Radeon 660M, 08/11/2026): race frame -1.17 ms (means), -1.03 (medians) with the scene balanced.
// wrc1/wrc1i (i5-8400, 6 cores without SMT, GTX 1050 Ti): +4.8 ms, a whole core taken from the game's threads. Fewer
// cores were not measured. The core is the last of the fastest ones (plat_cpu_fast): the last core alone was an
// efficiency core on a hybrid CPU, processor 27 of an i7-14700F at 4.2 GHz against 5.4, and the race frame took
// +4.0 ms (means, +5.1 medians, scene balanced: rc1/rc1i, RX 6700 XT, 16/11/2026) against the replay thread left
// unpinned. The others are every processor but those of that core (plat_cpu_core_of): taking the lower-numbered ones
// assumed SMT siblings numbered together, which AMD's are not on Linux (0 and 16 on 16 cores), and left the game's
// threads half the processors there. A fast core is taken only when FAST_CORES_MIN fast processors are left besides
// it: on a CPU with 4 P-cores and 4 E-cores (12 processors) it left the game's threads and the recording chunks 3
// P-cores, and the game went from 30 fps in 0.1.12 (replay on the last E-core) to 18 (#497, RTX 3050 laptop, Linux);
// there the last physical core is kept, as before. Applied at each present, on the replay thread.
// On Windows the placement was not this until 01/12/2026 (win32.c plat_process_affinity: the process lost the core and
// the replay thread never had it), so wrc1's +4.8 ms is of a process on 5 of its 6 cores, not of this placement, and
// wants measuring again. As it was, on against off cost +0.49 ms a frame with four players (in-run A/B and inverted
// twins, twice, at a fixed 60: n1-o1, o1i, o2, o2i; Ryzen 7 3700X, 8 cores with SMT, RTX 2060 SUPER, 01/12/2026), and
// plat_cpu_cores counted a core less from then on: with 6 cores and SMT, MKW_WB_PAR's default went off (n1-6off, the
// process held to 12 processors). With the core the replay thread's: +0.01 ms with four players, the replay's own
// time -0.29 (n1-f1, f1i, f2, f2i), and +0.11 with one (n1-g1, g1i, g2, g2i): on that CPU the placement is worth
// nothing either way, and no longer costs.
// MKW_FAST_CORES (default 1 on Linux with a hybrid CPU and FAST_CORES_MIN fast processors to spare, else 0; "ab"): the
// frame's threads (the game's, the recording chunks, the recorder, the completion and shadow threads, the render
// thread) on the fastest cores only (plat_cpu_fast), the replay core aside; background work (pipeline builds,
// prewarming, video decoding: plat_thread_background) keeps every processor. On an i7-14700F (8 P-cores, 12 E-cores; RX
// 6700 XT, RADV with the clock held at peak by MKW_GPU_CLOCKS, game 1.8.0 at 1280x720, race at a fixed 60 fps, no GPU
// memory cap; fc-gc2 and its inverted twin, 17/11/2026) every window with it ran at the 16.67 ms cap, against 12 of 34
// over 17.5 ms without it; the slowest frame of a 60-frame window 20.0 ms against 26.7 (means), the replay thread's
// recording -1.6 ms, the frame -0.68 ms (means, scene balanced; -0.16 medians, most windows being at the cap both
// ways). Before the clock was held (fc-ab1/fc-ab2 and twins, 16/11) the frame was ~20 ms and took 3.9 ms less (medians;
// 6.3 means). By default only when at least FAST_CORES_MIN fast processors are left besides the replay core: 14 on that
// i7, but 2 on an i5-1235U (2 P-cores), 3 on Lunar Lake (4 P-cores without SMT), 6 on a Ryzen AI 9 HX 370 (4 Zen 5
// cores), where the game's ~95 threads and the recording would most likely lose more than the E-cores' slower clock
// costs them. 8 is a hypothesis, not a measurement: no CPU with few P-cores was tried. With the replay thread kept on
// a slow core for want of fast ones (#497) it stays off: 0.1.12's split, the one measured there. Off on Windows until measured
// there: its scheduler places threads by their activity, and the process's placement would also hold the background
// threads (plat_thread_background does nothing there).
#define FAST_CORES_MIN 8
// MKW_SUBMIT_APART (default 1; 0 the old placement; "ab" in the B blocks only): the threads "vk submit" and "vk present"
// with the frame's threads, not on the replay thread's processor. On Linux a thread starts on its creator's
// processors, and both are started by the replay thread after it has pinned itself (the first part to defer, the
// first present), so they shared its one processor: on an i7-14700F in a Grand Prix run, "vk replay", "vk submit" and
// "vk present" on processor 14, every other frame thread on 0-13 (aff2, 18/11/2026). Each submit then waits for the
// replay thread to give up its processor, so the replay thread sent more parts itself (vk_sync_parts_flush). In-run A/B
// and its inverted twin (sb-ab0, sb-ab1, 18/11/2026, Grand Prix, 60 s): a part waited 34-39 us from its deferral to
// its vkQueueSubmit2 together, 11-13 us apart; others than the submit thread sent 9.0-10.4 % of the parts together,
// 1.5-2.3 % apart. The frame the same (-0.00 ms, scene balanced): that machine holds the 60 fps cap with the replay
// thread at ~6.5 ms; a CPU the frame waits on (the 660M) was not measured. The present thread is not measured on its
// own. They are moved by handle, at each change and when one starts (the next frame: one frame on the replay's
// processor).
static void helpers_place(uint64_t mask) {
    PlatThread *h[2] = {vk_sync_submit_thread(), vk_present_thread()};
    for (int i = 0; i < 2; i++)
        if (h[i]) plat_thread_affinity(h[i], mask);
}

// MKW_CHAIN_FAST (default 0; 1; "ab"; Linux, a hybrid CPU whose fast cores are too few for MKW_FAST_CORES): only the
// frame's chain on the fast cores, the replay thread and
// the threads it waits on or hands to ("vk recorder", "guest main", "vk submit", "vk present", "vk completion"), and
// the rest of the process on the middle-speed cores, off the slowest ones (plat_cpu_slow: low-power E-cores) when 4
// or more are left without them. Without it, on a Core Ultra X7 358H (Panther Lake: 4 P-cores, 8 E, 4 LP-E; Arc B390,
// Mesa 26.3.1, game 1.8.0, 2-player VS race at 1080 and 30 fps; #1081, the player's A/B, 03/12/2026) Linux spread
// the chain evenly: about 25 % of its time on P, 50 % on E, 25 % on LP-E. The same placement by hand (taskset at the
// race's start) gave 28.3 and 28.1 fps against 24.5-26.6 in 5 runs without it, the game 0.94x against 0.81x of its
// speed, and ~4.1 cores of CPU against ~5.0; the whole process only off the LP-E cores, 27.2 and 24.9 (noise). That
// run kept the rest off the LP-E cores too; pinning the chain and keeping the rest off P were not measured apart.
// Off by default since the same player's in-run A/B (#1081, 03/12/2026, plain and inverted): +0.035x of game speed,
// noise; their gain came from the power profile ("performance" against "balanced": 28.2 -> 40.7 fps at 60), which
// plat_power_hold takes now.
// Threads a chain thread starts later inherit the fast cores, so the process is placed again every CHAIN_REFRESH
// presents (a walk of /proc/self/task and a call per thread).
#define CHAIN_REFRESH 300
static void chain_place(uint64_t mask) {
    PlatThread *h[5] = {vk_sync_submit_thread(), vk_present_thread(), vk_rec_thread(), vk_sync_completion_thread(),
                        kern_guest_main_thread()};
    for (int i = 0; i < 5; i++)
        if (h[i]) plat_thread_affinity(h[i], mask);
}

// MKW_REPLAY_L3 (default 1 on a CPU whose replay core's L3 cache holds 4 cores or more, with 4 or more outside it; 0;
// "ab"; with MKW_REPLAY_CORE): the recording on the cores that share the replay thread's L3, the rest of the process on
// the others. One chunk thread alone on each core of that L3 but the replay's, and one more on the replay core's other
// processor (MKW_REPLAY_L3_SIBLING, default 1; 0: none there): the chunk threads beyond those take no chunk. Without it
// the chunk threads run wherever the system puts them, among the game's threads: they share cores with them, and what
// they read (the submission's ops, the uniform snapshot) and write moves between the L3s (#600: 37-43k cycles a draw
// on the chunk threads outside the replay's L3, 25-31k inside it). Ryzen 7 3700X (two L3s of 4 cores), Windows, a
// Grand Prix at a fixed 60, in-run A/Bs and their inverted twins: four players -3.57 ms a frame (-3.60, -3.53: 44.7 ->
// 41.2; l3-s4-ab, l3-s4-abi), one player -1.48 (-1.35, -1.61: 20.3 -> 18.8; l3-gp-ab, l3-gp-abi; 02/12/2026); the
// chunk threads' work in a four-player frame 103 -> 58 ms (q6, q7: separate runs, 01/12/2026). Measured on that CPU
// only. With 3 cores to an L3 (a 6-core Zen to Zen 2) the game would keep 3 cores: the default asks for 4 on each
// side. Two chips of 6 or 8 cores (a 12- or 16-core Zen 3 or later) meet that, unmeasured.
void vk_replay_place(void) {
    static int mode = -1, fmode = 0, smode = 0, lmode = 0, lsib = 1, applied = 0, placed = 0, c = -1, nchunk = -1;
    static int cmode = 0, cplaced = 0, tick = 0;
    static uint64_t all, own, fast, first, l3, crest;
    if (mode < 0) {
        int cores = plat_cpu_cores(&all, &first);
        mode = rt_knob("REPLAY_CORE", cores >= 6 && __builtin_popcountll(all) > cores ? "1" : "0");
        fast = plat_cpu_fast() & all;
        if (mode && cores >= 2) {
            uint64_t ff = fast & first, pick = first;
            if (ff && ff != first) {   // a hybrid CPU: its fast cores, if enough are left for the frame's threads
                int spare = __builtin_popcountll(fast & ~plat_cpu_core_of(63 - __builtin_clzll(ff)));
                if (spare >= FAST_CORES_MIN) pick = ff;
                else rt_log("vk: replay core: only %d fast processors would be left besides a fast one, %d needed: the "
                            "last physical core instead (MKW_REPLAY_CORE)", spare, FAST_CORES_MIN);
            } else if (ff) {
                pick = ff;
            }
            c = 63 - __builtin_clzll(pick);
            own = 1ull << c;
            rt_log("vk: the replay thread alone on processor %d (the last of %d %s cores), the others off its core%s "
                   "(MKW_REPLAY_CORE)", c, __builtin_popcountll(pick), pick == first ? "physical" : "fastest",
                   mode == 2 ? " in the B blocks" : "");
            l3 = plat_cpu_l3_of(c) & all;
            int in = __builtin_popcountll(l3 & first), out = __builtin_popcountll(all & ~l3 & first);
            lmode = rt_knob("REPLAY_L3", l3 && l3 != all && in >= 4 && out >= 4 ? "1" : "0");
            if (lmode && (!l3 || l3 == all)) lmode = 0;   // one L3: nothing to keep apart
            lsib = rt_knob("REPLAY_L3_SIBLING", "1") != 0;
            if (lmode)
                rt_log("vk: the recording on the %d cores of the replay thread's L3 (%#llx), the rest of the process on "
                       "the other %d%s (MKW_REPLAY_L3)", in, (unsigned long long)l3, out, lmode == 2 ? ", in the B blocks" : "");
            smode = rt_knob("SUBMIT_APART", "1");
            rt_log("vk: vk submit and vk present %s (MKW_SUBMIT_APART)",
                   smode == 2 ? "with the frame's threads in the B blocks, on the replay's processor in the A blocks"
                   : smode ? "with the frame's threads, off the replay's processor" : "on the replay's processor");
        } else {
            mode = 0;
        }
        if (fast && fast != all) {
            int left = __builtin_popcountll(mode ? fast & ~plat_cpu_core_of(c) : fast);
#if defined(_WIN32)
            int def = 0;
#else
            int def = left >= FAST_CORES_MIN && (!mode || own & fast);   // the replay core fast: enough to spare
#endif
            fmode = rt_knob("FAST_CORES", def ? "1" : "0");
            if (fmode)
                rt_log("vk: the frame's threads on %d fast processors (%#llx, the replay core's aside), background "
                       "work on all %d (MKW_FAST_CORES%s)", left, (unsigned long long)fast,
                       __builtin_popcountll(all), fmode == 2 ? ", in the B blocks" : "");
            else if (left < FAST_CORES_MIN)
                rt_log("vk: the frame's threads on every processor: only %d fast ones besides the replay core, the "
                       "default needs %d (MKW_FAST_CORES=1 forces it)", left, FAST_CORES_MIN);
        }
        if (!mode && !fmode && fast && fast != all) {
            uint64_t slow = plat_cpu_slow() & all & ~fast;
            crest = all & ~fast & ~slow;
            if (__builtin_popcountll(crest) < 4) crest = all & ~fast;
            cmode = rt_knob("CHAIN_FAST", "0");
            if (cmode && !crest) cmode = 0;
            if (cmode)
                rt_log("vk: the frame's chain (replay, recorder, guest main, submit, present, completion) on the %d fast "
                       "processors (%#llx), the rest of the process on %d (%#llx)%s (MKW_CHAIN_FAST)",
                       __builtin_popcountll(fast), (unsigned long long)fast, __builtin_popcountll(crest),
                       (unsigned long long)crest, cmode == 2 ? ", in the B blocks" : "");
        }
    }
    int on = RT_KNOB_ON(mode), fon = fmode ? RT_KNOB_ON(fmode) : 0, son = smode ? RT_KNOB_ON(smode) : 0,
        lon = on && lmode && RT_KNOB_ON(lmode), con = cmode ? RT_KNOB_ON(cmode) : 0,
        state = on | fon << 1 | son << 2 | lon << 3 | con << 4,
        helpers = !!vk_sync_submit_thread() + !!vk_present_thread(), nt = vk_exec_par_threads(),
        chained = con ? helpers + !!vk_rec_thread() + !!vk_sync_completion_thread() + !!kern_guest_main_thread() : 0,
        refresh = con && ++tick % CHAIN_REFRESH == 0;
    if (state == applied && helpers == placed && nt == nchunk && chained == cplaced && !refresh) return;
    uint64_t base = fon ? fast : all, others = !on ? base : lon ? base & ~l3 : base & ~plat_cpu_core_of(c);
    if (con) others = crest;   // mode and fmode are off with it: no replay core, no L3 split
    if (state != applied || nt != nchunk) {
        uint64_t masks[17] = {0};
        int active = 0;
        if (nt > 16) nt = 16;
        if (lon) {
            uint64_t left = l3 & base & first & ~plat_cpu_core_of(c), sib = plat_cpu_core_of(c) & base & ~own;
            while (left && active < nt) {   // from the last core down, next to the replay's
                int p = 63 - __builtin_clzll(left);
                masks[++active] = 1ull << p, left &= ~(1ull << p);
            }
            if (lsib && sib && active < nt) masks[++active] = sib & -sib;
        }
        for (int t = active + 1; t <= nt; t++) masks[t] = others;
        vk_exec_par_place(masks, nt, lon ? active : 0);
        nchunk = nt;
    }
    if (state != applied || refresh) {
        plat_process_affinity(others);
        if (con) plat_thread_affinity(NULL, fast);
        else if (!plat_thread_affinity(NULL, on ? own : base) && on) {
            // The others are off the core by now: without the replay thread on it, it would be a core nobody uses.
            rt_log("vk: replay core: the replay thread could not be put on processor %d; every thread stays on the "
                   "frame's processors (MKW_REPLAY_CORE off)", c);
            mode = 0, on = 0, state &= ~1, others = base;
            plat_process_affinity(base), plat_thread_affinity(NULL, base);
        }
    }
    if (con) chain_place(fast);
    else if (mode) helpers_place(on && !son ? own : others);
    applied = state, placed = helpers, cplaced = chained;
}

