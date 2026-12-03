// Vulkan surface and swapchain, present blit, 60 Hz vsync thread, focus: the window-system-free half of the window
// (the other half: gfx_window_sdl.c, through gfx_wsys.h).
// Swapchain set-up ported from LAS Recomp, runtime/nvn/vulkan/device.c:254-330 (https://github.com/peiikai/LASRecomp @
// da35b83a9611d046a9a681aae668d7085954d37f, MIT, Copyright (c) 2026 Peiikai). Focus and vsync behaviour from
// MacNativeGames, games/totk/runtime/frontend.m:88-97, 175-176, 350-352 (https://github.com/ly05010419/MacNativeGames @
// b75be8cfa704df3701e86130c8ced268e79d6b11, MIT, Copyright (c) 2026 MacNativeGames contributors).
//
// Threads: the window thread (the back end's) owns the window and never runs guest code. The vsync thread signals the
// bound system events. Presents come from any host thread (the back end's present worker) and take g_pl; every queue
// submission takes the recursive queue lock (vk_queue_lock). The swapchain is rebuilt lazily: a resize only marks it
// dirty (gfx_window_mark_dirty), the next present (or gfx_window_resize) rebuilds it.
//
// The in-game menu (ui/menu/menu.h) draws over the game image in the present's command buffer, after the blit. The window's
// size and fullscreen state are the settings MKW_WINDOW_SIZE and MKW_FULLSCREEN, which the back end applies at start
// and whenever a cfg_set changes them (window_settings_live -> gfx_window_apply_settings).
#include "vk_reflex_frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include <math.h>
#include "flight.h"
#include "fs.h"
#include "gfx.h"
#include "gfx_wsys.h"
#include "hacks.h"
#include "host.h"
#include "nvn_api.h"
#include "plugin.h"
#include "ui/menu/menu.h"
#include "vk.h"
#include "platform/platform.h"

#define FRAMES (2 * VK_FG_MAX)   // slots made: frame generation blits VK_FG_MAX at once, and reusing a slot waits for
                                 // its fence (the present thread holding the replay's drain)
#define MAX_IMAGES 16
#define VSYNC_NS 1000000000ull

// ---- queue lock
// Taking it sends the parts waiting for the submit thread first (vk_sync.c, MKW_SUBMIT_THREAD): what the taker submits
// comes after them in queue order.
static PlatRMutex g_ql;
void vk_queue_lock(void) {
    plat_rmutex_lock(&g_ql);
    vk_sync_parts_flush();
}
void vk_queue_unlock(void) { plat_rmutex_unlock(&g_ql); }

// ---- window state shared with the back end
static VkSurfaceKHR g_surface;
static volatile int32_t g_dirty;               // the window was resized; swapchain stale
static volatile int32_t g_focused = 1;
static volatile int32_t g_focus_msgs;
static PlatRMutex g_start_lock;       // gfx_window_start / vsync start
static int g_started;

void gfx_window_mark_dirty(void) { plat_xchg32(&g_dirty, 1); }

// The window gained or lost the focus: the game hears it as nn::oe's focus state and a notification message, from
// its startup logo's end on (ov_system.c oe_set_focus).
void gfx_window_focus_changed(int in) {
    plat_xchg32(&g_focused, in);
    oe_set_focus(in);                          // pinned to 1 by MKW_ASSUME_FOCUS inside
    plat_inc32(&g_focus_msgs);
}

// A plugin's overlay covers the game (MkwPluginApi.focus_set(0, ..)), as the console's HOME menu does: the game hears
// out of focus until the hold ends and is suspended if it lets the console do that (ov_system.c oe_hold_focus), and
// the output is silent meanwhile (audio_mixer.c), with any MKW_BACKGROUND_MUTE.
// The pause key (core/hacks/pause.c) is a second hold of the same kind, one that always asks for the suspension, as an
// emulator's pause: the game hears HOME, waits in its present and the audio renderer stops (audren.c), unless the game
// asked to be only notified (online), when it runs on out of focus and silent, as behind the console's HOME menu. The
// two holds add up: the plugin's ending keeps a pause, and the other way round. hold_lock orders the two callers.
static volatile int32_t g_focus_hold, g_hold_suspend, g_paused;
static PlatMutex hold_lock = PLAT_MUTEX_INIT;
static int focus_hold_apply(void) {
    int out = g_focus_hold || g_paused, suspend = g_paused || (g_focus_hold && g_hold_suspend);
    return oe_hold_focus(out, suspend);
}
int gfx_window_focus_hold(int out, int suspend) {
    out = out != 0;
    plat_mutex_lock(&hold_lock);
    if (plat_xchg32(&g_focus_hold, out) != out)
        rt_log("gfx: a plugin %s", out ? "holds the game out of focus" : "gives the focus back to the window");
    plat_xchg32(&g_hold_suspend, suspend != 0);
    int r = focus_hold_apply();
    plat_mutex_unlock(&hold_lock);
    return r;
}
int gfx_window_pause(int on) {
    on = on != 0;
    plat_mutex_lock(&hold_lock);
    plat_xchg32(&g_paused, on);
    int r = focus_hold_apply();
    plat_mutex_unlock(&hold_lock);
    return r;
}
int gfx_window_paused(void) { return g_paused; }
int gfx_window_focus_held(void) { return g_focus_hold || g_paused; }

// The window was closed: the process ends with it, as in MNG, once a save Commit still running in the background is
// done. then: what comes after that end (main.c), the start screen again (the native overlay's Close game) or the
// game again (Restart game). Each line starts as the plain one does: the start screen's last-run notice knows a clean
// end by it (tools/prepare/lastrun.py).
enum { END_EXIT, END_TO_START, END_RESTART };
static _Noreturn void window_end(int then) {
    rt_log(then == END_TO_START  ? "gfx: window closed; exiting to the start screen (Close game)"
           : then == END_RESTART ? "gfx: window closed; exiting to start the game again (Restart game)"
                                 : "gfx: window closed; exiting");
    plugins_exit();   // the mods' goodbyes (a seat given back), before the saves finish
    fs_save_flush();
    vk_pipeline_save();
    prof_write();   // plat_exit runs no atexit handlers
    if (then == END_TO_START) rt_back_to_start();
    if (then == END_RESTART) rt_restart_game();
    plat_exit(0);
}
void gfx_window_closed(void) { window_end(END_EXIT); }
void gfx_window_closed_to_start(void) { window_end(END_TO_START); }
void gfx_window_closed_restart(void) { window_end(END_RESTART); }

// MKW_FULLSCREEN=1: borderless window over the monitor. MKW_WINDOW_SIZE=<w>x<h>: client area of the window (the
// swapchain follows the window; the game image is scaled to it).
int gfx_cfg_fullscreen(void) { return cfg_bool("MKW_FULLSCREEN"); }

void gfx_cfg_window_size(int *w, int *h) {
    int x = 0, y = 0;
    if (sscanf(cfg_value("MKW_WINDOW_SIZE"), "%dx%d", &x, &y) != 2 || x < 640 || y < 360 || x > 7680 || y > 4320)
        sscanf(cfg_meta("WINDOW_SIZE")->def, "%dx%d", &x, &y);   // unparsable or out of range: the default
    *w = x;
    *h = y;
}

// The refresh rate of the window's monitor, measured by the back end's window thread when the window opens, lands on
// another monitor or the display mode changes; logged when it changes.
static volatile int32_t g_rate_mhz;   // millihertz, 0 unknown

void gfx_window_set_refresh(double hz) {
    int32_t mhz = (int32_t)(hz * 1000 + 0.5);
    if (plat_xchg32(&g_rate_mhz, mhz) != mhz) rt_log("gfx: monitor refresh rate %.3f Hz", hz);
}

double vk_present_refresh_hz(void) { return __atomic_load_n(&g_rate_mhz, __ATOMIC_RELAXED) / 1000.0; }

// The length of a vsync tick in ns (the console's 60 Hz). The Switch's game is locked to its display; here the tick is
// locked to the host's display when its refresh is a whole multiple of about 60 Hz (within 0.5 %): 2 / 119.880 Hz
// (16.683 ms) on a TV at 119.88 Hz instead of 16.667. At exactly 60 the presents drifted across the TV's vblanks and
// every few seconds frames were shown for one refresh and the next for three: 44 frames held 25 ms in 45 s of race
// with frame generation off (PresentMon, dep-off, 15/11/2026). The game counts presents (game.c), so it runs 0.1 %
// slower in real time; sound has its own clock. Only with frame generation asked for (MKW_FRAMEGEN not off), whose
// made frames need the display's clock; without it the tick stays the console's 60 Hz as in main (PR 462 review,
// 16/11/2026: everyone's game ran 0.1 % slow on 59.94 Hz screens). MKW_VSYNC_LOCK=1 forces it, =0 never.
// ---- the vblank phase (VK_KHR_present_wait). With the tick locked to the display, the presents keep one phase against
// its vblanks for the whole session; at a phase near a vblank a game frame shown for one refresh and the next for
// three (or, with frame generation, two flips in one refresh and one dropped: 461 of 5231 in lock-dg, 15/11/2026)
// went on for good. A thread of its own waits for each game frame's present (vkWaitForPresentKHR on its id) and
// measures the time from vkQueuePresentKHR to the display; over 120 frames, a spread of half a refresh or more means
// the flips straddle a vblank, and the pacer moves its phase by half a refresh (gfx_pace_nudge_take, nvn_api_obj.c).
// Like the tick: only with frame generation asked for; MKW_PHASE_LOCK=1 (or nudge) forces it, =0 never. Never with
// MKW_VK_PRESENT=immediate, which has no vblank to keep a phase against (clock_has_vblanks; MKW_IMMEDIATE_AT_TIME=0
// keeps it there).
static struct {
    PlatMutex m;
    PlatCond cv;
    uint64_t id[64], t[64];
    VkSwapchainKHR sc[64];
    int head, n, busy, hold, started;
    double lat[120];
    int nl, cool;
    uint64_t moves;
    // the vblank clock: a display time (ns) and the refresh, kept from the presents' display times
    uint64_t vb;
    double vb_err;
    int vb_n;
} PW = {.m = PLAT_MUTEX_INIT, .cv = PLAT_COND_INIT};

// The clock needs display times that are vblanks. With MKW_VK_PRESENT=immediate the display takes each image as it
// comes (a tear): the present wait returned 0.42 ms after the present (p50), so the clock learned the flips' own times,
// half a refresh before its vblanks, and each present moved it 0.79 ms earlier at 60 Hz. The game's frame went out
// every 15.89 ms and one in 22 a refresh later, at 32.56 ms: 4.4 % of the race frames, and 94 % of the game's frames
// over 25 ms followed one (acq-169-60-1: frame generation auto at a fixed 60 fps on a 60 Hz display, so no made
// frames; 25/11/2026). In a window too, composed by the desktop: the wait returned 0.45-3.3 ms after the present (p50
// per 120 frames) and the clock's error was 3.5-7.7 ms, against whole refreshes and a half and 0.24-1.03 ms with FIFO
// in a window or full screen (lat-win-imm-1, lat-win-fifo-1, lat-fs-fifo-1: Windows 10, NVIDIA). Immediate has no
// vblank to keep a phase against: no clock there, and the flips go at their time, as without frame generation. In an
// A/B over 10.5 min of races (vbi-169-60-2) the screen's intervals over 25 ms went from 4.21 % to 0.13 %, lower in all
// 15 cycles, the GPU and the replay unchanged; with 2x at 30 fps over 6 min (vbi-169-30-1), from 1.76 % to 0.06 % of
// the flips, lower in all 7. A compositor that still shows immediate presents at its vblanks (Wayland without
// tearing) would give the clock vblanks: MKW_IMMEDIATE_AT_TIME=0 keeps it in immediate as before; "ab" switches it
// with the MKW_AB blocks.
static int clock_has_vblanks(void) {
    static int mode = -1;
    if (mode < 0) mode = rt_knob("IMMEDIATE_AT_TIME", "1");
    return !RT_KNOB_ON(mode) || strcmp(gfx_window_present_mode(), "immediate") != 0;
}

// The time to call vkQueuePresentKHR for a flip shown at the first vblank whose call time is not before t: half a
// refresh before that vblank, so the call's own jitter (the flip thread's wake-up, the queue) cannot move it into the
// next or the last refresh. 0 while the vblank clock is unknown (no present wait yet) or off (clock_has_vblanks).
uint64_t vk_present_flip_time(uint64_t t) {
    if (!clock_has_vblanks()) return 0;
    double hz = vk_present_refresh_hz();
    plat_mutex_lock(&PW.m);
    uint64_t vb = PW.vb_n >= 8 ? PW.vb : 0;
    plat_mutex_unlock(&PW.m);
    if (!vb || hz <= 0) return 0;
    double r = 1e9 / hz;
    double k = ceil(((double)t + r * 0.5 - (double)vb) / r);   // the first vblank at least half a refresh after t
    return (uint64_t)((double)vb + k * r - r * 0.5);
}
static volatile int64_t g_nudge;
uint64_t gfx_vsync_tick_ns(void);
int64_t gfx_pace_nudge_take(void) { return plat_xchg64(&g_nudge, 0); }

// A pacing switch of frame generation's (MKW_VSYNC_LOCK, MKW_PHASE_LOCK): "0" never, any other value always, unset
// while frame generation is asked for. Read live: the menu turns frame generation on and off.
static int fg_pacing(const char *key) {
    const char *v = cfg_get(key);
    return v && *v ? strcmp(v, "0") != 0 : vk_fg_wanted();
}

static int phase_lock_on(void) {
    if (!vk_ctx() || !vk_ctx()->has_present_wait || !fg_pacing("MKW_PHASE_LOCK")) return 0;
    if (clock_has_vblanks()) return 1;
    static int told;   // MKW_PHASE_LOCK=1 (or nudge) asked for it: say why not, once
    const char *v = told ? NULL : cfg_get("MKW_PHASE_LOCK");
    if (v && *v) {   // (not "0": fg_pacing)
        told = 1;
        rt_log("gfx: MKW_PHASE_LOCK=%s: no vblank phase with MKW_VK_PRESENT=immediate, the flips go at their time "
               "(MKW_IMMEDIATE_AT_TIME=0 keeps it)", v);
    }
    return 0;
}

uint64_t vk_present_game_id(uint64_t frame) { return phase_lock_on() ? frame : 0; }

static int pw_cmp(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static void pw_main(void *arg) {
    (void)arg;
    PFN_vkWaitForPresentKHR wait = (PFN_vkWaitForPresentKHR)vkGetDeviceProcAddr(vk_ctx()->device, "vkWaitForPresentKHR");
    if (!wait) return;
    plat_mutex_lock(&PW.m);
    for (;;) {
        while (!PW.n || PW.hold) plat_cond_wait(&PW.cv, &PW.m);
        int i = PW.head;
        uint64_t id = PW.id[i], t = PW.t[i];
        VkSwapchainKHR sc = PW.sc[i];
        PW.head = (PW.head + 1) % 64, PW.n--;
        PW.busy = 1;
        plat_mutex_unlock(&PW.m);
        VkResult r = wait(vk_ctx()->device, sc, id, 50000000ull);
        uint64_t now = kern_now_ns();
        plat_mutex_lock(&PW.m);
        PW.busy = 0;
        plat_cond_broadcast(&PW.cv);
        if (r != VK_SUCCESS) continue;
        {   // the vblank clock: each display time moves it a tenth of the way, wrapped to the nearest refresh
            double hz = vk_present_refresh_hz();
            if (hz > 0) {
                double rr = 1e9 / hz;
                if (!PW.vb) PW.vb = now;
                double e = (double)now - (double)PW.vb;
                e -= rr * floor(e / rr + 0.5);
                PW.vb = (uint64_t)((double)PW.vb + e * 0.1);
                PW.vb_err = PW.vb_err * 0.9 + fabs(e) * 0.1;
                PW.vb_n++;
            }
        }
        PW.lat[PW.nl++] = (double)(now - t) / 1e6;
        if (PW.nl < 120) continue;
        PW.nl = 0;
        double s[120];
        memcpy(s, PW.lat, sizeof s);
        qsort(s, 120, sizeof *s, pw_cmp);
        double hz = vk_present_refresh_hz(), refresh = hz > 0 ? 1000.0 / hz : 16.667;
        double spread = s[108] - s[12];   // p90 - p10
        // (moving the pacer's phase: MKW_PHASE_LOCK=nudge; frame generation places its flips on the vblank clock)
        static int nudge = -1;
        if (nudge < 0) nudge = cfg_get("MKW_PHASE_LOCK") && !strcmp(cfg_get("MKW_PHASE_LOCK"), "nudge");
        int move = !nudge ? 0 : PW.cool ? (PW.cool--, 0)
                 : spread > refresh * 0.45 && gfx_vsync_tick_ns() != VSYNC_NS / (uint64_t)frame_logic_hz();
        if (move) {
            plat_xchg64(&g_nudge, (int64_t)(refresh * 0.5e6));
            PW.cool = 2, PW.moves++;
        }
        if ((rt_trace & RT_TRACE_PRESENT) || move)
            rt_log("present: to the display p10 %.2f p50 %.2f p90 %.2f ms (a refresh %.2f), vblank clock error %.2f ms%s",
                   s[12], s[60], s[108], refresh, PW.vb_err / 1e6,
                   move ? ": the flips straddle a vblank, phase moved by half a refresh" : "");
    }
}

static void pw_note(uint64_t id, uint64_t t, VkSwapchainKHR sc) {   // g_pl held, after the present
    if (!id || !phase_lock_on()) return;
    plat_mutex_lock(&PW.m);
    if (!PW.started) {
        PW.started = 1;
        if (!plat_thread_spawn(pw_main, NULL, "present wait", 0)) PW.started = -1;
    }
    if (PW.n < 64 && !PW.hold) {
        int i = (PW.head + PW.n) % 64;
        PW.id[i] = id, PW.t[i] = t, PW.sc[i] = sc, PW.n++;
        plat_cond_broadcast(&PW.cv);
    }
    plat_mutex_unlock(&PW.m);
}

static void pw_hold(int on) {   // a swapchain goes: nothing waits on it (g_pl held)
    plat_mutex_lock(&PW.m);
    PW.hold = on;
    if (on) {
        PW.n = 0;
        while (PW.busy) plat_cond_wait(&PW.cv, &PW.m);
    }
    plat_cond_broadcast(&PW.cv);
    plat_mutex_unlock(&PW.m);
}

uint64_t gfx_vsync_tick_ns(void) {
    static uint64_t told;
    static unsigned seen = ~0u;
    static int on;
    unsigned v = cfg_version();
    if (v != seen) seen = v, on = fg_pacing("MKW_VSYNC_LOCK");
    // the tick is 1/MKW_LOGIC_HZ s (60 by default); locked, k display refreshes when the display runs at k times it
    double hz = vk_present_refresh_hz(), n = (double)frame_logic_hz();
    if (on && hz > 40.0) {
        double k = floor(hz / n + 0.5);
        if (k >= 1.0 && fabs(hz / k - n) < 0.3 * n / 60.0) {
            uint64_t t = (uint64_t)(1e9 * k / hz + 0.5);
            if (told != t) told = t, rt_log("gfx: vsync tick %.4f ms, locked to the display's %.3f Hz", t / 1e6, hz);
            return t;
        }
    }
    if (told) told = 0, rt_log("gfx: vsync tick back to %d Hz", frame_logic_hz());
    return VSYNC_NS / (uint64_t)frame_logic_hz();
}

// ---- swapchain and present state (g_pl)
static PlatRMutex g_pl;
static VkSwapchainKHR g_sc;
static VkFormat g_sc_fmt;
static int g_sc_hdr;   // HDR10 (gfx_hdr.c): the game's PQ picture; the menu, captures and thumbnails convert
static VkExtent2D g_sc_ext;
// The part of the swapchain image the window shows: all of it, except when the driver's surface is larger than the
// window (#140, ROG Ally on Windows at 1280x720 with a 1920x1080 panel: AMD's driver gave a 1920x1080 surface for the
// 1280x720 window and Windows showed its top-left 1280x720, so the picture fitted to 1920x1080 was cut off).
static VkExtent2D g_sc_vis;
static int g_scaler;                        // the last present: 0 the game image 1:1, 1 scaled by the blit, 2 by FSR
static uint32_t g_sc_n;
static VkImage g_sc_img[MAX_IMAGES];
static VkImageView g_sc_view[MAX_IMAGES];   // colour attachment views for the menu overlay
static VkSemaphore g_render_done[MAX_IMAGES];
static VkCommandPool g_pool;
static VkCommandBuffer g_cb[FRAMES];
static VkFence g_fence[FRAMES];
static VkSemaphore g_acquire[FRAMES];
static unsigned g_frame;
static int g_capture;
static VkBuffer g_cap_buf;
static VmaAllocation g_cap_alloc;
static uint8_t *g_cap_ptr;
static VkDeviceSize g_cap_size;
static int g_cap_w, g_cap_h, g_cap_valid;
// The swapchain images whose blit was submitted and whose present waits, oldest first: vk_present_flip presents the
// oldest. More than one only with frame generation (vk_present_blit_ahead).
static uint32_t g_flip_q[MAX_IMAGES];
static VkQueue g_flip_on[MAX_IMAGES];   // the queue each waiting present's blit went to: it is presented there
static int g_flip_n;
static VkQueue g_blit_q;   // vk_present_queue: the queue the next blits go to (frame generation's), 0 the game's
static float g_aspect;           // gfx_aspect_set: the ultrawide output's aspect (MKW_ASPECT), 0 at 16:9
void gfx_aspect_set(float a) { g_aspect = a; }
static int g_frames = 2;         // slots in use (create_swapchain): 2, FRAMES with frame generation
static int g_ahead = 1;          // presents that may wait at once: the swapchain's images past its minimum

// ---- MKW_FLIGHT thumbnails (flight.c; g_pl): each present also blits the swapchain image down into slot frame % g_th_n
// of a host-visible ring. A slot's tag names the frame it holds complete; recording a new frame clears the tag first,
// and the tag is set once the fence of that present has signalled.
#define TH_BYTES ((VkDeviceSize)FLIGHT_THUMB_W * FLIGHT_THUMB_H * 4)
static int g_th_n, g_th_failed;
static uint64_t g_th_frame;                // frame of the next vk_present_image call (vk_thumbs_frame)
static uint64_t *g_th_tag;                 // per ring slot
static uint64_t g_th_pending[FRAMES];      // per fence slot: the frame whose thumbnail its submission writes
static VkImage g_th_img;
static VmaAllocation g_th_img_alloc;
static VkFormat g_th_fmt;
static VkBuffer g_th_buf;
static VmaAllocation g_th_alloc;
static uint8_t *g_th_ptr;

// ---- vsync
static PlatMutex g_vs_lock = PLAT_MUTEX_INIT;
static uint64_t g_vs_ev[16];
static int g_vs_nev;
static volatile int32_t *g_vs_ctr[4];
static int g_vs_nctr;
static volatile int64_t g_ticks;
static int g_vs_started;

// The ticks go `turbo_speed` times faster while the turbo is on (core/hacks/turbo.c): each one is due one period after
// the previous one's due time, so the rate changes at once without a step.
static void vsync_main(void *arg) {
    (void)arg;
    plat_thread_priority(PLAT_PRIO_HIGHEST);
    uint64_t n = 0, due = kern_now_ns();
    for (;;) {
        due += gfx_vsync_tick_ns() / (uint64_t)turbo_speed();
        uint64_t now = kern_now_ns();
        if (now > due + 100000000ull) {                  // the process stalled: restart the schedule, no catch-up burst
            due = now;
        } else if (due > now) {
            plat_wait_ns(due - now);
        }
        n++;
        plat_xchg64(&g_ticks, (int64_t)n);
        uint64_t ev[16];
        volatile int32_t *ctr[4];
        int ne, nc;
        plat_mutex_lock_shared(&g_vs_lock);
        ne = g_vs_nev;
        nc = g_vs_nctr;
        memcpy(ev, g_vs_ev, sizeof ev);
        memcpy(ctr, g_vs_ctr, sizeof ctr);
        plat_mutex_unlock_shared(&g_vs_lock);
        for (int i = 0; i < nc; i++) plat_inc32(ctr[i]);
        for (int i = 0; i < ne; i++) kern_signal_system_event(ev[i]);
    }
    return;
}

static void vsync_ensure(void) {
    plat_rmutex_lock(&g_start_lock);
    if (!g_vs_started) {
        g_vs_started = 1;
        if (!plat_thread_spawn(vsync_main, NULL, "vsync", 0)) rt_fatal("gfx: cannot start the vsync thread");
    }
    plat_rmutex_unlock(&g_start_lock);
}

void gfx_vsync_bind(uint64_t system_event) {
    plat_mutex_lock(&g_vs_lock);
    int have = 0;
    for (int i = 0; i < g_vs_nev; i++) have |= g_vs_ev[i] == system_event;
    if (!have) {
        if (g_vs_nev == 16) rt_fatal("gfx: more than 16 vsync events");
        g_vs_ev[g_vs_nev++] = system_event;
    }
    plat_mutex_unlock(&g_vs_lock);
    vsync_ensure();
}

void gfx_vsync_bind_counter(volatile int32_t *counter) {
    plat_mutex_lock(&g_vs_lock);
    if (g_vs_nctr == 4) rt_fatal("gfx: more than 4 vsync counters");
    g_vs_ctr[g_vs_nctr++] = counter;
    plat_mutex_unlock(&g_vs_lock);
    vsync_ensure();
}

// ---- focus
int gfx_window_focused(void) { return g_focused; }
unsigned gfx_window_focus_messages(void) { return (unsigned)g_focus_msgs; }

// Present path (g_pl held): a settings change (cfg_version) reaches the window thread, which applies a changed size or
// fullscreen; a changed MKW_VK_PRESENT, or frame generation turned on or off (its spare images), rebuilds the
// swapchain at this present.
static void window_settings_live(void) {
    static unsigned seen;
    static int started, fg;
    static char present[16];   // the MKW_VK_PRESENT the swapchain was made with
    unsigned v = cfg_version();
    if (started && v == seen) return;
    seen = v;
    const char *e = cfg_value("MKW_VK_PRESENT");
    if (!started || strncmp(e, present, sizeof present - 1) || fg != vk_fg_wanted()) {
        snprintf(present, sizeof present, "%s", e);
        fg = vk_fg_wanted();
        if (started) plat_xchg32(&g_dirty, 1);
    }
    if (started) gfx_window_apply_settings();
    started = 1;
}

// ---- swapchain
static const char *g_present_got = "";   // the MKW_VK_PRESENT value of the mode the swapchain got; "" before one

static VkPresentModeKHR pick_present_mode(VkPhysicalDevice pd) {
    const char *e = cfg_value("MKW_VK_PRESENT");
    VkPresentModeKHR want = !strcmp(e, "mailbox") ? VK_PRESENT_MODE_MAILBOX_KHR
                          : !strcmp(e, "immediate") ? VK_PRESENT_MODE_IMMEDIATE_KHR : VK_PRESENT_MODE_FIFO_KHR;
    // With frame generation, mailbox becomes FIFO: its frames go out one a refresh on the vblank clock, and mailbox
    // threw away a made or a game frame whenever the next one overtook it before the vblank (571 of 5341 presents,
    // vb-dg; FIFO 35, those in moments Windows composed the window: fifo-vb1, 15/11/2026, 4K HDR10 at 119.88 Hz).
    // MKW_FG_MAILBOX=1 keeps mailbox.
    if (want == VK_PRESENT_MODE_MAILBOX_KHR && vk_fg_wanted() &&
        !(cfg_get("MKW_FG_MAILBOX") && !strcmp(cfg_get("MKW_FG_MAILBOX"), "1")))
        want = VK_PRESENT_MODE_FIFO_KHR;
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd, g_surface, &n, NULL);
    VkPresentModeKHR m[16];
    if (n > 16) n = 16;
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd, g_surface, &n, m);
    VkPresentModeKHR got = VK_PRESENT_MODE_FIFO_KHR;
    for (uint32_t i = 0; i < n; i++) if (m[i] == want) got = want;
    // Mailbox missing (several AMD drivers): relaxed FIFO, where a frame that misses its vblank is shown at once (a
    // tear) instead of waiting for the next one, which halves a 60 fps game near its budget (NX2navi's idea).
    for (uint32_t i = 0; got != want && want == VK_PRESENT_MODE_MAILBOX_KHR && i < n; i++)
        if (m[i] == VK_PRESENT_MODE_FIFO_RELAXED_KHR) got = m[i];
    const char *name = got == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : got == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate" : "fifo";
    __atomic_store_n(&g_present_got, name, __ATOMIC_RELEASE);
    static int logged = -1;   // the mode last logged: a change from the menu shows in the log
    if ((int)got != logged) {
        logged = (int)got;
        rt_log("gfx: present mode %s%s (MKW_VK_PRESENT=%s)", name, got == VK_PRESENT_MODE_FIFO_RELAXED_KHR ? " relaxed" : "", e);
        if (got != want) {   // why not the one asked for: frame generation, or the surface does not offer it
            char offered[128] = "";
            for (uint32_t i = 0; i < n; i++)
                snprintf(offered + strlen(offered), sizeof offered - strlen(offered), " %d", (int)m[i]);
            rt_log("gfx: present mode: asked for %s, frame generation %s, the surface offers VkPresentModeKHR%s",
                   e, vk_fg_wanted() ? "wanted" : "off", offered);
        }
    }
    return got;
}

const char *gfx_window_present_mode(void) { return __atomic_load_n(&g_present_got, __ATOMIC_ACQUIRE); }

// The swapchain's lock for the Reflex calls that name it (vk_reflex_frame.c): acquire and present hold it
void gfx_swapchain_lock(void) { plat_rmutex_lock(&g_pl); }
void gfx_swapchain_unlock(void) { plat_rmutex_unlock(&g_pl); }

// Queues the oldest present a blit left waiting (g_pl held), with present_id as its VkPresentIdKHR (Reflex's frame id,
// or the vblank phase's measure; 0 none). MKW_LATENCY (vk_latency.c, a diagnosis) numbers every present itself while
// it measures: present ids must grow on a swapchain, so its own replace ours then. Returns the id presented with, or 0.
static uint64_t flip_one_locked_id(uint64_t present_id) {
    if (!g_flip_n) return 0;
    uint32_t idx = g_flip_q[0];
    VkQueue q = g_flip_on[0] ? g_flip_on[0] : vk_ctx()->gfx_queue;
    g_flip_n--;
    memmove(g_flip_q, g_flip_q + 1, (size_t)g_flip_n * sizeof *g_flip_q);
    memmove(g_flip_on, g_flip_on + 1, (size_t)g_flip_n * sizeof *g_flip_on);
    if (!g_sc) return 0;
    uint64_t lat_id = vk_lat_next_id();
    if (lat_id) present_id = lat_id;
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1,
                           .pWaitSemaphores = &g_render_done[idx], .swapchainCount = 1, .pSwapchains = &g_sc,
                           .pImageIndices = &idx};
    VkPresentIdKHR pid = {.sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR, .swapchainCount = 1, .pPresentIds = &present_id};
    if (present_id && vk_ctx()->has_present_id) pi.pNext = &pid;   // Reflex (vk_reflex_frame.c), MKW_LATENCY
    uint64_t l0 = kern_now_ns();
    vk_queue_lock();
    uint64_t begin = kern_now_ns();
    VkResult r = vkQueuePresentKHR(q, &pi);
    uint64_t end = kern_now_ns();
    vk_queue_unlock();
    // The source-group trace in vk_backend.c cannot reveal uneven spacing between generated frames. These are host
    // queue-call timestamps, including every generated flip; display/scanout timing still requires a presentation trace.
    if (rt_trace & RT_TRACE_PRESENT) {
        static uint64_t last;
        rt_log("flip: start_ns %llu interval %.3f ms, queue %.3f ms, id %llu, result %d",
               (unsigned long long)begin, last ? (double)(begin - last) / 1e6 : 0., (double)(end - begin) / 1e6,
               (unsigned long long)present_id, (int)r);
        last = begin;
    }
    {   // MKW_TRACE=present: the time each present waited for the queue lock and spent in vkQueuePresentKHR (holding it)
        static double lw, pr, pm;
        static unsigned n;
        lw += (begin - l0) / 1e6, pr += (end - begin) / 1e6, n++;
        if ((end - begin) / 1e6 > pm) pm = (end - begin) / 1e6;
        if (n == 1200) {
            if (rt_trace & RT_TRACE_PRESENT)
                rt_log("present: vkQueuePresentKHR %.3f ms mean, %.3f max; queue lock waited %.3f ms mean", pr / n, pm, lw / n);
            lw = pr = pm = 0, n = 0;
        }
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) plat_xchg32(&g_dirty, 1);
    if (!lat_id && (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR)) pw_note(present_id, begin, g_sc);
    return present_id;
}
static uint64_t flip_one_locked(void) { return flip_one_locked_id(0); }

// Queues every waiting present (g_pl held). A swapchain rebuild and the next blit (not an ahead one) flush them first;
// the device release drops them.
static void flip_locked(void) {
    while (g_flip_n) flip_one_locked();
}

static void free_capture(void) {
    VkCtx *c = vk_ctx();
    if (g_cap_buf && c) vmaDestroyBuffer(c->vma, g_cap_buf, g_cap_alloc);
    g_cap_buf = VK_NULL_HANDLE;
    g_cap_ptr = NULL;
    g_cap_size = 0;
    g_cap_valid = 0;
}

// Returns 1 with a usable swapchain, 0 when the window has no area (minimised). Called with g_pl held.
static int create_swapchain(void) {
    flip_locked();   // the acquired image goes out before its swapchain is replaced
    VkCtx *c = vk_ctx();
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(c->phys, g_surface, &caps) != VK_SUCCESS) return 0;
    int cw = 0, ch = 0;
    wsys_client_size(&cw, &ch);
    VkExtent2D ext = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent
                                                            : (VkExtent2D){(uint32_t)cw, (uint32_t)ch};
    if (!ext.width || !ext.height) return 0;
    uint32_t nf = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(c->phys, g_surface, &nf, NULL);
    VkSurfaceFormatKHR fmts[64];
    if (nf > 64) nf = 64;
    vkGetPhysicalDeviceSurfaceFormatsKHR(c->phys, g_surface, &nf, fmts);
    if (!nf) return 0;
    // UNORM: the blit writes the bytes the game wrote (no sRGB encode); in HDR10 the game's own PQ picture.
    VkSurfaceFormatKHR sf = fmts[0];
    int found = gfx_hdr_pick(fmts, nf, &sf);
    for (uint32_t i = 0; i < nf && !found; i++)
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM && fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { sf = fmts[i]; found = 1; }
    for (uint32_t i = 0; i < nf && !found; i++)
        if (fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM && fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { sf = fmts[i]; found = 1; }
    // one image past the minimum; with frame generation one for each frame of a game frame, all acquired at once
    uint32_t count = caps.minImageCount + (vk_fg_wanted() ? VK_FG_MAX : 1);
    if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;
    if (count > 8) count = 8;
    g_ahead = count > caps.minImageCount ? (int)(count - caps.minImageCount) : 1;
    // Slots in use: 2 without frame generation, as before it existed, so the pacing of the present thread (its fence
    // waits) is unchanged where RADV hangs on it (#43, #50); the device is idle below, so no slot is in flight.
    g_frames = vk_fg_wanted() ? FRAMES : 2;
    static int warned;
    if (vk_fg_wanted() && g_ahead < 2 && !warned++)
        rt_log("gfx: frame generation is on but the swapchain allows no spare image (max %u): no frames are made",
               caps.maxImageCount);

    vk_queue_lock();
    vkDeviceWaitIdle(c->device);
    VkSwapchainKHR old = g_sc;
    VkSwapchainCreateInfoKHR ci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = g_surface, .minImageCount = count,
        .imageFormat = sf.format, .imageColorSpace = sf.colorSpace, .imageExtent = ext, .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,   // every surface supports it (the menu overlay draws into it)
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE, .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = pick_present_mode(c->phys), .clipped = VK_TRUE,
        .oldSwapchain = old};
    VkSwapchainLatencyCreateInfoNV lat;
    ci.pNext = vk_rfx_swapchain_pnext(&lat, ci.pNext);   // Reflex's low-latency mode allowed (vk_reflex_frame.c)
    vk_lat_swapchain(1, VK_NULL_HANDLE);   // MKW_LATENCY: no present wait on the swapchain this retires
    VkResult r = vkCreateSwapchainKHR(c->device, &ci, NULL, &g_sc);
    vk_lat_swapchain(0, r == VK_SUCCESS ? g_sc : old);
    if (r != VK_SUCCESS) {
        rt_log("gfx: vkCreateSwapchainKHR failed (%d)", (int)r);
        g_sc = old;
        vk_queue_unlock();
        return 0;
    }
    for (uint32_t i = 0; i < g_sc_n; i++) {
        vkDestroySemaphore(c->device, g_render_done[i], NULL);
        if (g_sc_view[i]) vkDestroyImageView(c->device, g_sc_view[i], NULL);
        g_sc_view[i] = VK_NULL_HANDLE;
    }
    if (old) pw_hold(1), vk_rfx_swapchain_destroying(old), vkDestroySwapchainKHR(c->device, old, NULL), pw_hold(0);
    vk_rfx_swapchain_created(g_sc);
    gfx_hdr_metadata(g_sc);
    g_sc_fmt = sf.format;
    g_sc_hdr = sf.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT;
    g_sc_ext = g_sc_vis = ext;
    if (cw > 0 && ch > 0 && ((uint32_t)cw < ext.width || (uint32_t)ch < ext.height)) {
        g_sc_vis = (VkExtent2D){(uint32_t)cw < ext.width ? (uint32_t)cw : ext.width,
                                (uint32_t)ch < ext.height ? (uint32_t)ch : ext.height};
        static int logged;
        if (!logged++)
            rt_log("gfx: the driver's surface is %ux%u for a %dx%d window: the picture goes in the window's part", ext.width,
                   ext.height, cw, ch);
    }
    g_sc_n = MAX_IMAGES;
    VkResult gr = vkGetSwapchainImagesKHR(c->device, g_sc, &g_sc_n, g_sc_img);
    if (gr != VK_SUCCESS && gr != VK_INCOMPLETE) rt_fatal("gfx: vkGetSwapchainImagesKHR failed (%d)", (int)gr);
    VkSemaphoreCreateInfo semi = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < g_sc_n; i++) {
        if (vkCreateSemaphore(c->device, &semi, NULL, &g_render_done[i]) != VK_SUCCESS)
            rt_fatal("gfx: no render-done semaphore for swapchain image %u", i);
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = g_sc_img[i],
                                    .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = sf.format,
                                    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        if (vkCreateImageView(c->device, &vi, NULL, &g_sc_view[i]) != VK_SUCCESS) g_sc_view[i] = VK_NULL_HANDLE;
    }
    free_capture();
    vk_queue_unlock();
    plat_xchg32(&g_dirty, 0);
    return 1;
}

static void sync_barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 s0,
                         VkAccessFlags2 a0, VkPipelineStageFlags2 s1, VkAccessFlags2 a1) {
    VkImageMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = s0, .srcAccessMask = a0,
                               .dstStageMask = s1, .dstAccessMask = a1, .oldLayout = from, .newLayout = to,
                               .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cb, &d);
}

static int ensure_capture_buffer(void) {
    VkCtx *c = vk_ctx();
    VkDeviceSize need = (VkDeviceSize)g_sc_ext.width * g_sc_ext.height * 4;
    if (g_cap_buf && g_cap_size == need) return 1;
    free_capture();
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = need, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                                  .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT};
    VmaAllocationInfo info;
    if (vmaCreateBuffer(c->vma, &bi, &ai, &g_cap_buf, &g_cap_alloc, &info) != VK_SUCCESS) { g_cap_buf = VK_NULL_HANDLE; return 0; }
    g_cap_ptr = info.pMappedData;
    g_cap_size = need;
    return g_cap_ptr != NULL;
}

void vk_thumbs_enable(int n) {
    plat_rmutex_lock(&g_pl);
    if (!g_th_n && n > 0 && (g_th_tag = calloc((size_t)n, sizeof *g_th_tag))) g_th_n = n;
    plat_rmutex_unlock(&g_pl);
}

void vk_thumbs_frame(uint64_t frame) {
    plat_rmutex_lock(&g_pl);
    g_th_frame = frame;
    plat_rmutex_unlock(&g_pl);
}

static void free_thumbs(void) {
    VkCtx *c = vk_ctx();
    if (g_th_img && c) vmaDestroyImage(c->vma, g_th_img, g_th_img_alloc);
    if (g_th_buf && c) vmaDestroyBuffer(c->vma, g_th_buf, g_th_alloc);
    g_th_img = VK_NULL_HANDLE, g_th_buf = VK_NULL_HANDLE, g_th_ptr = NULL;
    if (g_th_tag) memset(g_th_tag, 0, sizeof *g_th_tag * (size_t)g_th_n);
    memset(g_th_pending, 0, sizeof g_th_pending);
}

// The ring and the blit target in the swapchain's format; allocated on the first present, the image again when the
// swapchain format changes. A failure turns the thumbnails off for the session.
static int ensure_thumbs(void) {
    if (!g_th_n || g_th_failed || !g_th_frame) return 0;
    VkCtx *c = vk_ctx();
    if (!g_th_buf) {
        VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = TH_BYTES * (VkDeviceSize)g_th_n,
                                 .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                                      .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT};
        VmaAllocationInfo info;
        if (vmaCreateBuffer(c->vma, &bi, &ai, &g_th_buf, &g_th_alloc, &info) != VK_SUCCESS || !info.pMappedData) {
            if (g_th_buf) vmaDestroyBuffer(c->vma, g_th_buf, g_th_alloc);
            g_th_buf = VK_NULL_HANDLE;
            g_th_failed = 1;
            rt_log("gfx: flight thumbnails off: no host-visible ring of %llu MB", (unsigned long long)(bi.size >> 20));
            return 0;
        }
        g_th_ptr = info.pMappedData;
    }
    // an HDR10 swapchain blits into RGBA8: its PQ codes in 8 bits, turned into sRGB when read (vk_thumbs_read)
    VkFormat tf = g_sc_hdr ? VK_FORMAT_R8G8B8A8_UNORM : g_sc_fmt;
    if (g_th_img && g_th_fmt != tf) {
        vmaDestroyImage(c->vma, g_th_img, g_th_img_alloc);   // the previous present's fence was waited for: idle
        g_th_img = VK_NULL_HANDLE;
    }
    if (!g_th_img) {
        VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = tf,
                                .extent = {FLIGHT_THUMB_W, FLIGHT_THUMB_H, 1}, .mipLevels = 1, .arrayLayers = 1,
                                .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                                .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
        if (vmaCreateImage(c->vma, &ci, &ai, &g_th_img, &g_th_img_alloc, NULL) != VK_SUCCESS) {
            g_th_img = VK_NULL_HANDLE;
            g_th_failed = 1;
            rt_log("gfx: flight thumbnails off: no %ux%u image", FLIGHT_THUMB_W, FLIGHT_THUMB_H);
            return 0;
        }
        g_th_fmt = tf;
    }
    return 1;
}

// dst (TRANSFER_SRC, the swapchain image just written) -> thumbnail image -> ring slot of g_th_frame.
static void record_thumb(VkCommandBuffer cb, VkImage dst, unsigned fence_slot) {
    uint64_t f = g_th_frame;
    unsigned ring = (unsigned)(f % (uint64_t)g_th_n);
    g_th_tag[ring] = 0;   // under g_pl: vk_thumbs_read no longer hands this slot out
    sync_barrier(cb, g_th_img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkImageBlit region = {
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .srcOffsets = {{0, 0, 0}, {(int)g_sc_ext.width, (int)g_sc_ext.height, 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .dstOffsets = {{0, 0, 0}, {FLIGHT_THUMB_W, FLIGHT_THUMB_H, 1}}};
    vkCmdBlitImage(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_th_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
                   VK_FILTER_LINEAR);
    sync_barrier(cb, g_th_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                 VK_ACCESS_2_TRANSFER_READ_BIT);
    VkBufferImageCopy bc = {.bufferOffset = TH_BYTES * ring, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                            .imageExtent = {FLIGHT_THUMB_W, FLIGHT_THUMB_H, 1}};
    vkCmdCopyImageToBuffer(cb, g_th_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_th_buf, 1, &bc);
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                           .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
                           .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &d);
    g_th_pending[fence_slot] = f;
    g_th_frame = 0;
}

int vk_thumbs_read(uint64_t frame, uint8_t *rgba) {
    int ok = 0;
    plat_rmutex_lock(&g_pl);
    if (g_th_n && g_th_ptr && frame) {
        unsigned ring = (unsigned)(frame % (uint64_t)g_th_n);
        if (g_th_tag[ring] == frame) {
            VkCtx *c = vk_ctx();
            vmaInvalidateAllocation(c->vma, g_th_alloc, TH_BYTES * ring, TH_BYTES);
            memcpy(rgba, g_th_ptr + TH_BYTES * ring, TH_BYTES);
            ok = g_th_fmt == VK_FORMAT_B8G8R8A8_UNORM || g_th_fmt == VK_FORMAT_B8G8R8A8_SRGB ? 2 : g_sc_hdr ? 3 : 1;
        }
    }
    plat_rmutex_unlock(&g_pl);
    if (ok == 3) {   // 8-bit PQ codes: back to 10 bits, then to sRGB at paper white
        for (size_t i = 0; i < TH_BYTES; i += 4) {
            uint32_t v = (uint32_t)rgba[i] * 1023 / 255 | ((uint32_t)rgba[i + 1] * 1023 / 255) << 10 |
                         ((uint32_t)rgba[i + 2] * 1023 / 255) << 20;
            memcpy(rgba + i, &v, 4);
        }
        gfx_hdr_to_srgb8(rgba, rgba, TH_BYTES / 4, 0);
    }
    if (ok == 2)
        for (size_t i = 0; i < TH_BYTES; i += 4) {
            uint8_t t = rgba[i];
            rgba[i] = rgba[i + 2], rgba[i + 2] = t;
        }
    return ok != 0;
}

void vk_present_capture(int on) {
    plat_rmutex_lock(&g_pl);
    g_capture = on;
    if (!on) g_cap_valid = 0;
    plat_rmutex_unlock(&g_pl);
}

int vk_present_captured(const uint8_t **px, int *w, int *h, VkFormat *fmt) {
    plat_rmutex_lock(&g_pl);
    int ok = g_cap_valid;
    if (ok) { *px = g_cap_ptr; *w = g_cap_w; *h = g_cap_h; *fmt = g_sc_fmt; }
    plat_rmutex_unlock(&g_pl);
    return ok;
}

// ctl "screen PATH": the next present saves its swapchain image as the menu's test shots do
static char g_screen_path[512];
static volatile int32_t g_screen_on;
void vk_present_screen_shot(const char *path) {
    plat_rmutex_lock(&g_pl);
    snprintf(g_screen_path, sizeof g_screen_path, "%s", path);
    plat_rmutex_unlock(&g_pl);
    __atomic_store_n(&g_screen_on, 1, __ATOMIC_RELEASE);
}

// The captured swapchain image as RGBA with opaque alpha (sRGB also on an HDR display); the caller frees it.
static uint8_t *capture_rgba(void) {
    size_t n = (size_t)g_cap_w * (size_t)g_cap_h * 4;
    uint8_t *px = malloc(n);
    if (!px) return NULL;
    int bgra = g_sc_fmt == VK_FORMAT_B8G8R8A8_UNORM || g_sc_fmt == VK_FORMAT_B8G8R8A8_SRGB;
    if (g_sc_hdr) gfx_hdr_to_srgb8(g_cap_ptr, px, n / 4, g_sc_fmt == VK_FORMAT_A2R10G10B10_UNORM_PACK32);
    else for (size_t i = 0; i < n; i += 4) {
        px[i] = g_cap_ptr[i + (bgra ? 2 : 0)];
        px[i + 1] = g_cap_ptr[i + 1];
        px[i + 2] = g_cap_ptr[i + (bgra ? 0 : 2)];
        px[i + 3] = 255;
    }
    return px;
}

// The captured swapchain image as a PNG (the menu's test hook).
static void save_capture(const char *path) {
    uint8_t *px = capture_rgba();
    if (!px) return;
    rt_write_png(path, px, (uint32_t)g_cap_w, (uint32_t)g_cap_h);
    free(px);
    // MKW_SCREEN_RAW=1: the swapchain's own words too (<path>.raw, 32 bits a pixel; HDR10 PQ when in HDR), to measure
    // the nits of a picture the PNG clips at paper white
    if (g_sc_hdr && cfg_get("MKW_SCREEN_RAW") && *cfg_get("MKW_SCREEN_RAW") == '1') {
        char raw[600];
        snprintf(raw, sizeof raw, "%s.raw", path);
        plat_file_write(raw, g_cap_ptr, (size_t)g_cap_w * (size_t)g_cap_h * 4);
    }
    rt_log("gfx: swapchain shot %s (%dx%d)", path, g_cap_w, g_cap_h);
}

// The rectangle {x, y, w, h} of a dw x dh swapchain image the cw x ch picture goes into: the whole image with
// MKW_PICTURE_FIT=stretch, else the largest one of the picture's own aspect ratio, centred (a 16:9 picture on the Steam
// Deck's 1280x800 screen gets bars of 40 rows above and below; a wider window, bars at the sides).
void gfx_fit_rect(int cw, int ch, int dw, int dh, int out[4]) {
    out[0] = out[1] = 0, out[2] = dw, out[3] = dh;
    if (cw <= 0 || ch <= 0 || !strcmp(cfg_value("MKW_PICTURE_FIT"), "stretch")) return;
    if ((int64_t)dw * ch > (int64_t)dh * cw) out[2] = (int)(((int64_t)dh * cw + ch / 2) / ch);   // window wider: pillarbox
    else out[3] = (int)(((int64_t)dw * ch + cw / 2) / cw);                                        // taller: letterbox
    out[2] += out[2] & 1, out[3] += out[3] & 1;   // even sizes keep the bars equal
    if (out[2] > dw) out[2] = dw;
    if (out[3] > dh) out[3] = dh;
    out[0] = (dw - out[2]) / 2, out[1] = (dh - out[3]) / 2;
}

// defer: 0 present now, 1 leave the present waiting for vk_present_flip, 2 the same without queueing the presents
// already waiting first (vk_present_blit_ahead)
static void present_image(VkImage src, VkImageLayout layout, VkFormat fmt, int w, int h, const int crop[4], int defer) {
    int general = layout == VK_IMAGE_LAYOUT_GENERAL;
    gfx_window_start();
    VkCtx *c = vk_ctx();
    plat_rmutex_lock(&g_pl);
    if (defer != 2 || g_flip_n >= g_ahead) flip_locked();   // (no more acquired images than the swapchain spares)
    if (gfx_hdr_cfg_changed()) plat_xchg32(&g_dirty, 1);   // MKW_HDR switched in the menu: HDR10 or SDR from now on
    if (!g_sc || plat_cas32(&g_dirty, 0, 0)) {
        if (!wsys_minimized() && !create_swapchain() && !g_sc) goto out;
    }
    if (wsys_minimized() || !g_sc) goto out;
    if (!g_capture && turbo_drop_present(kern_now_ns())) goto out;   // turbo: the window shows at most 60 a second

    unsigned slot = g_frame % g_frames;
    if (vkWaitForFences(c->device, 1, &g_fence[slot], VK_TRUE, 5000000000ull) != VK_SUCCESS) {
        rt_log("gfx: present fence wait timed out");
        goto out;
    }
    // The blits change queue (frame generation's own, vk_present_queue) while a plugin's overlay has textures: an
    // upload recorded into one present is sampled by the next, and two queues keep no order between them, so the
    // presents in flight end first. Every slot's fence is signalled or submitted here (a reset is always submitted).
    static VkQueue last_q;
    VkQueue this_q = g_blit_q ? g_blit_q : c->gfx_queue;
    if (last_q && last_q != this_q && plugins_overlay_gpu())
        vkWaitForFences(c->device, (uint32_t)g_frames, g_fence, VK_TRUE, 5000000000ull);
    last_q = this_q;
    uint32_t idx = 0;
    uint64_t a0 = kern_now_ns();
    VkResult r = vkAcquireNextImageKHR(c->device, g_sc, 1000000000ull, g_acquire[slot], VK_NULL_HANDLE, &idx);
    {
        static double as, am;
        static unsigned an;
        double t = (kern_now_ns() - a0) / 1e6;
        as += t, an++;
        if (t > am) am = t;
        if (an == 1200) {
            if (rt_trace & RT_TRACE_PRESENT) rt_log("present: vkAcquireNextImageKHR %.3f ms mean, %.3f max", as / an, am);
            as = am = 0, an = 0;
        }
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        plat_xchg32(&g_dirty, 1);
        if (!create_swapchain()) goto out;
        r = vkAcquireNextImageKHR(c->device, g_sc, 1000000000ull, g_acquire[slot], VK_NULL_HANDLE, &idx);
    }
    static int acquire_fails;   // in a row: a timeout or a failure that keeps coming means the swapchain went bad
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {             // lost, not ready: skip the frame
        if (++acquire_fails == 3) {
            rt_log("gfx: three acquires failed in a row (%d): making the swapchain again", (int)r);
            plat_xchg32(&g_dirty, 1);
        }
        goto out;
    }
    acquire_fails = 0;
    if (r == VK_SUBOPTIMAL_KHR) plat_xchg32(&g_dirty, 1);
    vkResetFences(c->device, 1, &g_fence[slot]);
    if (g_th_pending[slot]) {   // that fence has signalled: the thumbnail its submission wrote is complete
        g_th_tag[g_th_pending[slot] % (uint64_t)g_th_n] = g_th_pending[slot];
        g_th_pending[slot] = 0;
    }

    int cx = 0, cy = 0, cw = w, ch = h;
    if (crop && crop[2] > 0 && crop[3] > 0) { cx = crop[0]; cy = crop[1]; cw = crop[2]; ch = crop[3]; }
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx + cw > w) cw = w - cx;
    if (cy + ch > h) ch = h - cy;
    // A full-screen movie (the cups') on an ultrawide output (MKW_ASPECT): its middle 16:9 between black bars, as the
    // console shows it; the 2D keeps the movie there (patches.c host_ui_proj)
    int movie = g_aspect && ov_movie_playing() && ch * 16 / 9 < cw;
    if (movie) cx += (cw - ch * 16 / 9) / 2, cw = ch * 16 / 9;
    // The picture's shape is MKW_ASPECT's, not the crop's: 1.8.0 draws the tall Window's picture (a camera of 1.600 in
    // a 16:9 buffer) at 2560x1440 and crops to it, where 1.0.0 scales it to the whole 1280x800 output itself
    int fit_w = g_aspect && !movie ? (int)(ch * g_aspect + 0.5f) : cw;
    window_settings_live();
    int to[4];   // where the picture goes in the swapchain image: {x, y, w, h}
    gfx_fit_rect(fit_w, ch, (int)g_sc_vis.width, (int)g_sc_vis.height, to);
    // The menu overlay: laid out before recording (its first frame starts the ImGui back end and uploads the font)
    const char *menu_shot = NULL;
    MenuTarget mt = {c->instance, c->phys, c->device, c->gfx_family, c->gfx_queue,
                     g_sc_hdr ? VK_FORMAT_R8G8B8A8_UNORM : g_sc_fmt, g_sc_ext.width,
                     g_sc_ext.height, cw, ch, g_scaler, {to[0], to[1], to[2], to[3]}, g_sc_hdr, c->vma};
    int overlay = src && g_sc_view[idx] &&
                  menu_overlay_frame(__atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED), &mt, &menu_shot);
    if (!menu_shot && __atomic_exchange_n(&g_screen_on, 0, __ATOMIC_ACQ_REL)) menu_shot = g_screen_path;
    int plugin_shot = plugins_frame_wanted();   // MkwPluginApi.frame_capture: this frame, as the player sees it
    int cap = src && (g_capture || menu_shot || plugin_shot) && ensure_capture_buffer();
    int thumb = src && g_th_n && ensure_thumbs();

    VkCommandBuffer cb = g_cb[slot];
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cb, &bi);
    // The plugins' overlay textures (plugin/plugin_overlay.cpp): pixels staged since the last present go into their
    // images here, before the overlay's pass samples them; with none pending, two loads
    plugins_overlay_record(cb, g_frame, (uint32_t)g_frames);
    VkImage dst = g_sc_img[idx];
    // #43 and #50 (RADV) hung on this thread's submission with every earlier mark finished: this one says whether the
    // GPU reached it and got through the swapchain image's transition and clear
    uint32_t prep = vk_crumb_op(cb, "present: swapchain image transition", g_sc_ext.width, g_sc_ext.height);
    sync_barrier(cb, dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, 0,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const int rect[4] = {cx, cy, cw, ch};
    if (!src || to[2] != (int)g_sc_ext.width || to[3] != (int)g_sc_ext.height) {   // black bars, or all black
        VkClearColorValue black = {.float32 = {0, 0, 0, 1}};
        VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
        sync_barrier(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                     VK_ACCESS_2_TRANSFER_WRITE_BIT);
    }
    vk_crumb_end(cb, VK_CRUMB_OP, prep);
    // FSR (MKW_UPSCALER) when the picture's rectangle is larger than the crop; else the bilinear blit
    uint32_t crumb = src ? vk_crumb_op(cb, "present scaling", (uint32_t)to[2], (uint32_t)to[3]) : 0;
    int fsr = src && general && vk_fsr_record(cb, slot, src, fmt, w, h, rect, dst, to[0], to[1], (uint32_t)to[2], (uint32_t)to[3]);
    g_scaler = fsr ? 2 : cw != to[2] || ch != to[3];
    if (src && !fsr) {
        if (general)   // a GENERAL source (vk_texture.c images): earlier submissions' writes become visible to the blit here
            sync_barrier(cb, src, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                         VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkImageBlit region = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .srcOffsets = {{cx, cy, 0}, {cx + cw, cy + ch, 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .dstOffsets = {{to[0], to[1], 0}, {to[0] + to[2], to[1] + to[3], 1}}};
        vkCmdBlitImage(cb, src, general ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
        if (general)   // later submissions that write the source wait for the blit's read
            sync_barrier(cb, src, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, 0,
                         VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0);
    }
    vk_crumb_end(cb, VK_CRUMB_OP, crumb);
    uint32_t tail = vk_crumb_op(cb, "present: overlay and hand-off to the display", g_sc_ext.width, g_sc_ext.height);
    // last: the image's layout, and the stage and access of its last write, as each step leaves it
    VkImageLayout last = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    VkPipelineStageFlags2 last_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    VkAccessFlags2 last_write = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    // A plugin's overlay shows the game's own picture in a box (MkwPluginApi.overlay_picture): the picture as it is
    // now in the swapchain image, before anything is drawn over it, blitted (scaled down) into the image this frame's
    // layout named. Only while such a drawing is shown, and never on an HDR10 swapchain (its picture is PQ).
    VkImage pic = VK_NULL_HANDLE;
    uint32_t pic_w = 0, pic_h = 0;
    if (src && plugins_overlay_picture_take(&pic, &pic_w, &pic_h)) {
        sync_barrier(cb, dst, last, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, last_stage, last_write,
                     VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        // (its last contents go: every pixel is written; earlier presents sampled it before this one in queue order)
        sync_barrier(cb, pic, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                     VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkImageBlit pic_region = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets = {{to[0], to[1], 0}, {to[0] + to[2], to[1] + to[3], 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .dstOffsets = {{0, 0, 0}, {(int)pic_w, (int)pic_h, 1}}};
        vkCmdBlitImage(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pic, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                       &pic_region, VK_FILTER_LINEAR);
        sync_barrier(cb, pic, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        last = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        last_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        last_write = 0;
    }
    // On an HDR10 swapchain the menu draws into an RGBA8 image cleared to 0, then goes onto the PQ picture at paper
    // white (vk_hdr_ui.c): its sRGB bytes straight into a PQ image would put its white at 10 000 nits
    VkImageView menu_view = overlay && g_sc_hdr ? vk_hdr_ui_target(cb, g_sc_ext.width, g_sc_ext.height) : VK_NULL_HANDLE;
    if (overlay && g_sc_hdr && !menu_view) overlay = 0;
    if (overlay) {
        sync_barrier(cb, dst, last, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, last_stage, last_write,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo ca = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                        .imageView = menu_view ? menu_view : g_sc_view[idx],
                                        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                        .loadOp = menu_view ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
                                        .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
        VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, g_sc_ext}, .layerCount = 1,
                              .colorAttachmentCount = 1, .pColorAttachments = &ca};
        vkCmdBeginRendering(cb, &ri);
        menu_overlay_draw(cb);
        vkCmdEndRendering(cb);
        if (menu_view) vk_hdr_ui_compose(cb, g_sc_view[idx], g_sc_fmt, g_sc_ext.width, g_sc_ext.height);
        last = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        last_stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        last_write = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    }
    if (cap) {
        sync_barrier(cb, dst, last, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, last_stage, last_write,
                     VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy bc = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                .imageExtent = {g_sc_ext.width, g_sc_ext.height, 1}};
        vkCmdCopyImageToBuffer(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_cap_buf, 1, &bc);
        last = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        last_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        last_write = 0;
    }
    if (thumb) {
        if (last != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)
            sync_barrier(cb, dst, last, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, last_stage, last_write,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        last = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        last_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        last_write = 0;
        record_thumb(cb, dst, slot);
    }
    vk_crumb_end(cb, VK_CRUMB_OP, tail);
    sync_barrier(cb, dst, last, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, last_stage, last_write, VK_PIPELINE_STAGE_2_NONE, 0);
    vkEndCommandBuffer(cb);

    VkSemaphoreSubmitInfo wait = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = g_acquire[slot],
                                  .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT};
    VkSemaphoreSubmitInfo sig = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = g_render_done[idx],
                                 .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
    VkCommandBufferSubmitInfo cbi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cb};
    VkSubmitInfo2 si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .waitSemaphoreInfoCount = 1, .pWaitSemaphoreInfos = &wait,
                        .commandBufferInfoCount = 1, .pCommandBufferInfos = &cbi, .signalSemaphoreInfoCount = 1,
                        .pSignalSemaphoreInfos = &sig};
    VkQueue bq = g_blit_q ? g_blit_q : c->gfx_queue;
    vk_queue_lock();
    r = vkQueueSubmit2(bq, 1, &si, g_fence[slot]);
    vk_queue_unlock();
    if (r == VK_SUCCESS) {
        g_flip_on[g_flip_n] = bq;
        g_flip_q[g_flip_n++] = idx;   // (at most g_ahead: flushed above)
        if (!defer) flip_locked();
    } else {
        // The fence was reset and the acquire semaphore is signaled: without a batch that waits on the one and
        // signals the other, this slot's next fence wait times out every time and the picture stays frozen
        // (NX2navi's idea). The image acquired goes unpresented, so the swapchain is made again.
        rt_log("gfx: present submit failed (%d)", (int)r);
        VkSubmitInfo2 empty = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .waitSemaphoreInfoCount = 1,
                               .pWaitSemaphoreInfos = &wait};
        vk_queue_lock();
        VkResult re = vkQueueSubmit2(bq, 1, &empty, g_fence[slot]);
        vk_queue_unlock();
        if (re != VK_SUCCESS) rt_log("gfx: the empty batch after it failed too (%d)", (int)re);
        plat_xchg32(&g_dirty, 1);
    }
    g_frame++;
    if (cap) {
        vkWaitForFences(c->device, 1, &g_fence[slot], VK_TRUE, 5000000000ull);
        vmaInvalidateAllocation(c->vma, g_cap_alloc, 0, VK_WHOLE_SIZE);
        g_cap_w = (int)g_sc_ext.width;
        g_cap_h = (int)g_sc_ext.height;
        g_cap_valid = 1;
        if (menu_shot) save_capture(menu_shot);
        if (plugin_shot) {
            uint8_t *px = capture_rgba();
            if (px) plugins_frame_captured(px, g_cap_w, g_cap_h);
            free(px);
        }
    }
out:
    plat_rmutex_unlock(&g_pl);
}

// The window at boot, black until the game's first image: a first frame that waits for its pipelines left players with
// no window at all, only mkw.exe in the Task Manager (issue #36). Not with MKW_GPU=null.
void gfx_window_early(void) {
    const char *gpu = cfg_get("MKW_GPU");
    if (gpu && !strcmp(gpu, "null")) return;
    present_image(VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED, VK_FORMAT_UNDEFINED, 0, 0, NULL, 0);
}

void vk_present_image(VkImage src, VkImageLayout layout, VkFormat fmt, int w, int h, const int crop[4]) {
    present_image(src, layout, fmt, w, h, crop, 0);
}

void vk_present_blit(VkImage src, VkImageLayout layout, VkFormat fmt, int w, int h, const int crop[4]) {
    present_image(src, layout, fmt, w, h, crop, 1);
}

void vk_present_blit_ahead(VkImage src, VkImageLayout layout, VkFormat fmt, int w, int h, const int crop[4]) {
    present_image(src, layout, fmt, w, h, crop, 2);
}

int vk_present_ahead_max(void) { return __atomic_load_n(&g_ahead, __ATOMIC_RELAXED); }

// The queue of the blits that follow (the present thread; VK_NULL_HANDLE: the game's). Frame generation's blits read
// only its own images, written on its queue: they go there, and their presents too, behind no game work.
void vk_present_queue(VkQueue q) { g_blit_q = q; }

uint64_t vk_present_flip(void) {
    plat_rmutex_lock(&g_pl);
    uint64_t id = flip_one_locked();
    plat_rmutex_unlock(&g_pl);
    return id;
}

uint64_t vk_present_flip_id(uint64_t present_id) {
    plat_rmutex_lock(&g_pl);
    uint64_t id = flip_one_locked_id(present_id);
    plat_rmutex_unlock(&g_pl);
    return id;
}

void gfx_window_resize(int cw, int chh) {
    gfx_window_start();
    wsys_resize(cw, chh);
    plat_rmutex_lock(&g_pl);
    create_swapchain();
    plat_rmutex_unlock(&g_pl);
}

// Called by vk_shutdown before the device goes away; the window and its thread stay.
void gfx_window_release_vk(void) {
    VkCtx *c = vk_ctx();
    plat_rmutex_lock(&g_pl);
    if (c && g_started) {
        vk_queue_lock();
        vkDeviceWaitIdle(c->device);
        vk_queue_unlock();
        g_flip_n = 0;   // their blits are done (device idle); the swapchain goes away unpresented
        menu_vk_release();
        vk_fsr_release();
        vk_hdr_ui_release();
        vk_fg_release();
        free_capture();
        free_thumbs();
        for (int i = 0; i < FRAMES; i++) {
            vkDestroySemaphore(c->device, g_acquire[i], NULL);
            vkDestroyFence(c->device, g_fence[i], NULL);
        }
        for (uint32_t i = 0; i < g_sc_n; i++) {
            vkDestroySemaphore(c->device, g_render_done[i], NULL);
            if (g_sc_view[i]) vkDestroyImageView(c->device, g_sc_view[i], NULL);
            g_sc_view[i] = VK_NULL_HANDLE;
        }
        if (g_pool) vkDestroyCommandPool(c->device, g_pool, NULL);
        vk_lat_swapchain(1, VK_NULL_HANDLE);
        // (hold released after: left on, the present-wait thread slept through every later swapchain; PR 462 review)
        if (g_sc) pw_hold(1), vk_rfx_swapchain_destroying(g_sc), vkDestroySwapchainKHR(c->device, g_sc, NULL), pw_hold(0);
        vk_lat_swapchain(0, VK_NULL_HANDLE);
        if (g_surface) vkDestroySurfaceKHR(c->instance, g_surface, NULL);
        g_sc = VK_NULL_HANDLE; g_surface = VK_NULL_HANDLE; g_pool = VK_NULL_HANDLE; g_sc_n = 0;
        g_started = 0;     // the window and its thread stay; the next gfx_window_start makes a new surface
    }
    plat_rmutex_unlock(&g_pl);
}

void gfx_window_start(void) {
    plat_rmutex_lock(&g_start_lock);
    if (!g_started) {
        if (!vk_init()) rt_fatal("gfx: %s", gfx_window_failed() ? gfx_window_failed() : "no usable Vulkan device (see the vk: lines above)");
        VkCtx *c = vk_ctx();
        static int opened;
        if (!opened && !(opened = wsys_open())) rt_fatal("gfx: window creation failed");
        g_surface = wsys_surface(c->instance);
        if (!g_surface) rt_fatal("gfx: no Vulkan surface for the window");

        VkCommandPoolCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                       .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = c->gfx_family};
        if (vkCreateCommandPool(c->device, &pci, NULL, &g_pool) != VK_SUCCESS) rt_fatal("gfx: no command pool for the frames");
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_pool,
                                          .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = FRAMES};
        if (vkAllocateCommandBuffers(c->device, &ai, g_cb) != VK_SUCCESS) rt_fatal("gfx: no command buffers for the frames");
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
        VkSemaphoreCreateInfo semi = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (int i = 0; i < FRAMES; i++) {
            if (vkCreateFence(c->device, &fi, NULL, &g_fence[i]) != VK_SUCCESS) rt_fatal("gfx: no fence for frame %d", i);
            if (vkCreateSemaphore(c->device, &semi, NULL, &g_acquire[i]) != VK_SUCCESS)
                rt_fatal("gfx: no acquire semaphore for frame %d", i);
        }
        g_frame = 0;
        g_started = 1;
        plat_rmutex_lock(&g_pl);
        create_swapchain();
        plat_rmutex_unlock(&g_pl);
        int cw = 0, ch = 0;
        wsys_client_size(&cw, &ch);
        rt_log("gfx: window %dx%d, swapchain %ux%u format %d", cw, ch, g_sc_ext.width, g_sc_ext.height, (int)g_sc_fmt);
    }
    plat_rmutex_unlock(&g_start_lock);
    vsync_ensure();
}
