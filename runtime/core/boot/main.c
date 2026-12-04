// mkw entry: reserves the guest address space, parses the command line and runs one mode.
//
//   mkw [--exefs DIR] [--romfs DIR|FILE.nup|FILE.nx] [--nup FILE] [--profile DIR] <mode>
//   mkw --unpack PACKAGE DEST [PREFIX...]   a .nup or .nx dump's files written out (sdk/fs/pack_unpack.c)
//     --selftest        layout, dispatch table and host-function registry; needs no game files
//     --replay DIR      a frame capture (MKW_CAPTURE, runtime/gfx/cap) replayed through the back end, no game
//     --probe-loader    load and relocate the modules, check them against the measured 1.2.1 values
//     --probe-kernel, --probe-audio, --probe-services, --probe-fs    host probes
//     --probe-gfx-abi   NVN object layouts against nvn.h's reserved sizes; needs no game files
//     --probe-nvn, --probe-nvn-tex, --probe-window, --probe-vkmem, --probe-vkexec    graphics probes
//     --probe-astc      the compute ASTC decoder against astc_decode_ldr; needs no game files
//     --probe-framegen  frame generation's passes on two pictures (MKW_FG_PROBE=DIR); needs no game files
//     --probe-oflow     hardware optical flow against a known synthetic translation; MKW_FG_NVOF=1
//     --probe-fsr-fg    real FSR generation on analytical geometry and shading motion, without game assets
//     --probe-wheel     the racing wheel's steering, pedal and force feedback maths (wheel_math.h); no wheel
//     --probe-gpu-clocks  whether the driver lowers the GPU clock in idle gaps (MKW_CLK_FILL, MKW_GPU_CLOCKS); no game files

//     --boot            run the game to the first NVN call
//     --seconds S       run the game (implies --boot's start-up) until the world clock (game time since the loaded
//                       save's first frame) passed S seconds, then exit 0 at that present
//     --shot PNG        with --seconds: save that frame; env MKW_GPU=null|vulkan selects the back end
//     (no mode)         run the game
//
// Also here: the runtime services the generated code calls besides rt_dispatch and rt_svc (rt_brk, rt_udf,
// rt_ticks, the function profiler hook), logging, SHA-256, and the crash reporter (a vectored exception handler that
// names the lifted function, the guest registers and the guest frame-pointer chain).
#if defined(__aarch64__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#endif
#include <SDL3/SDL_messagebox.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __linux__
#include <sys/prctl.h>
#endif
#include "cap.h"
#include "pack.h"
#include "cfg.h"
#include "fs.h"
#include "gamelib.h"
#include "hacks.h"
#include "host.h"
#include "players.h"
#include "platform/platform.h"
#include "plugin/ui_ext.h"
#include "sha256.h"
#include "ui/launcher/launcher.h"
#include "ui/shell/host/shell.h"

#define MAX_MODULES 16

// ---- logging, tracing, hashing
unsigned rt_trace;

// Log file. A game run whose stderr is not a file already (started from Explorer, a shortcut or a console) also
// writes its log to logs\mkw.log in the selected game folder, so a player has one to attach to a report; run_game.py and
// `2> file` keep their own file. RecompLauncher sends stderr to its own game-output file, but its manifest and the
// wiki point players at logs/mkw.log, so with RECOMPLAUNCHER=1 the file is written too (#971, #993: "mkw.log not
// exist" on Linux). Each start moves the earlier logs to mkw.1.log .. mkw.4.log. A file stops at 64 MiB
// (MKW_TRACE can write that much). Lines from before log_open wait in a static buffer: mem_init runs first so that
// nothing else lands in the guest address space, and an earlier open would put the CRT's heap there.
#define LOG_KEEP 5
#define LOG_CAP (64ull << 20)
enum { LOG_EARLY, LOG_FILE, LOG_OFF };
static int g_log_state;
static PlatAppend *g_log_file;
static char g_log_path[PLAT_PATH_MAX * 3];
static char g_log_early[32768];
static size_t g_log_early_n;
static uint64_t g_log_bytes;

void rt_log_raw(const char *p, size_t n) {
    fwrite(p, 1, n, stderr);
    int state = __atomic_load_n(&g_log_state, __ATOMIC_ACQUIRE);
    if (state == LOG_EARLY) {
        size_t at = __atomic_fetch_add(&g_log_early_n, n, __ATOMIC_RELAXED);
        if (at + n <= sizeof g_log_early) memcpy(g_log_early + at, p, n);
    } else if (state == LOG_FILE) {
        uint64_t at = __atomic_fetch_add(&g_log_bytes, n, __ATOMIC_RELAXED);
        if (at + n <= LOG_CAP) {
            plat_append_write(g_log_file, p, n);
        } else if (at <= LOG_CAP) {   // the first write past the cap says so, once
            static const char cut[] = "[host] log: the file reached 64 MiB, the rest of this run goes to stderr only\n";
            plat_append_write(g_log_file, cut, sizeof cut - 1);
        }
    }
}

void rt_vlogf(const char *fmt, va_list ap) {
    char buf[2048];
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    if (n > 0) rt_log_raw(buf, n < (int)sizeof buf ? (size_t)n : sizeof buf - 1);
}

void rt_logf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    rt_vlogf(fmt, ap);
    va_end(ap);
}

void rt_log(const char *fmt, ...) {
    char buf[2048];
    int n = snprintf(buf, sizeof buf, "[host] ");
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(buf + n, sizeof buf - n - 1, fmt, ap);
    va_end(ap);
    n = k < 0 ? n : n + k < (int)sizeof buf - 1 ? n + k : (int)sizeof buf - 2;
    buf[n++] = '\n';
    rt_log_raw(buf, n);
}

const char *rt_log_path(void) {
    return __atomic_load_n(&g_log_state, __ATOMIC_ACQUIRE) == LOG_FILE ? g_log_path : NULL;
}

// MKW_LOG_NAME: the log file's name without .log for a run that is not the player's, NULL for the player's mkw.log.
// Only letters, digits, '-' and '_' (a name, never a path), and never "mkw" or "mkw.N", which would clobber the rotation.
static const char *log_name_own(void) {
    const char *n = getenv("MKW_LOG_NAME");
    if (!n || !*n || strlen(n) > 32 || !strncmp(n, "mkw", 3)) return NULL;
    for (const char *p = n; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_'))
            return NULL;
    return n;
}

// Opens the log file for a game run or the start screen (game = 1) and writes the buffered lines to it; anything else
// drops them. Runs on the main thread before the boot starts other threads.
// Windows' record of the last crash of mkw.exe (win32_wer.c), on its own thread: a fast fail (0xC0000409) left the
// previous run's log without an error line (#927 #979 #1025 #1032), and the event log query may take a while
static void log_crash_record(void *arg) {
    (void)arg;
    char rec[320];
    if (plat_last_crash_record("mkw.exe", 72, rec, sizeof rec))
        rt_log("diag: Windows' newest crash record of mkw.exe in the last 3 days: %s", rec);
}

static void log_open(int game, const char *own) {
    char dir[PLAT_PATH_MAX * 3], from[PLAT_PATH_MAX * 3 + 16], to[PLAT_PATH_MAX * 3 + 16];
    char *cut = NULL;
    const char *rl = getenv("RECOMPLAUNCHER");
    int own_file = rl && !strcmp(rl, "1");   // RecompLauncher's game-output file is not the player's mkw.log
    if (game && (own_file || !plat_stderr_path(dir, sizeof dir)) && *cfg_game_dir()) {
        snprintf(dir, sizeof dir, "%s", cfg_game_dir());
        cut = dir + strlen(dir);
    }
    if (cut && (size_t)(cut - dir) + sizeof "/logs" <= sizeof dir) {
        strcpy(cut, "/logs");
        plat_file_mkdir_p(dir);
        // A run that is not the player's (the setup's warm-up, tools/prepare/prepare.py) names its own file and leaves
        // mkw.log and its rotation alone: else updating pushed the player's crash out of mkw.log, the file a report
        // attaches and the start screen reads (#437, 16/11/2026: the attached mkw.log was the 0.1.12 warm-up)
        if (own) {
            snprintf(g_log_path, sizeof g_log_path, "%s/%s.log", dir, own);
        } else {
            for (int i = LOG_KEEP - 1; i > 0; i--) {   // mkw.3.log -> mkw.4.log, ..., mkw.log -> mkw.1.log
                if (i > 1) snprintf(from, sizeof from, "%s/mkw.%d.log", dir, i - 1);
                else snprintf(from, sizeof from, "%s/mkw.log", dir);
                snprintf(to, sizeof to, "%s/mkw.%d.log", dir, i);
                if (plat_file_exists(from)) plat_file_replace(from, to);
            }
            snprintf(g_log_path, sizeof g_log_path, "%s/mkw.log", dir);
        }
        g_log_file = plat_append_open(g_log_path);
    }
    if (!g_log_file) {
        __atomic_store_n(&g_log_state, LOG_OFF, __ATOMIC_RELEASE);
        return;
    }
    size_t n = __atomic_load_n(&g_log_early_n, __ATOMIC_RELAXED);
    if (n > sizeof g_log_early) n = sizeof g_log_early;
    plat_append_write(g_log_file, g_log_early, n);
    g_log_bytes = n;
    __atomic_store_n(&g_log_state, LOG_FILE, __ATOMIC_RELEASE);
    // the port's version as git describe gave it at build time (tools/build/build.py port_version): "-dirty" or a
    // commit no release has tells a report from a build with local changes (#88 on 11/11/2026: a log line of a
    // transcoder that is in no commit)
    rt_log("log: %s (MKW Recomp %s)", g_log_path, rt_port_version);
    PlatThread *wer = plat_thread_new(log_crash_record, NULL, "crash record");
    if (wer) plat_thread_detach(wer);
    unsigned ssf = 0;   // Windows 0xC0000409/0xD exits: is hardware stack protection on (platform.h)
    int ss = plat_shadow_stack(&ssf);
    if (ss == 0)
        rt_log("host: hardware stack protection %s for this process (flags 0x%x: strict %u, context IP check %u)",
               ssf & 1 ? "ON" : "off", ssf, (ssf >> 4) & 1, (ssf >> 2) & 1);
    else if (ss > 0) rt_log("host: hardware stack protection unknown (GetProcessMitigationPolicy error %d)", ss);
}

// The log file is given up: what this process still logs goes to stderr only. For the start screen's process once it
// only waits for the processes it starts (play, below), so that the next start screen can open logs/launcher.log
// (Windows refuses a second writer). The mods' threads have stopped by then (ui_ext_host_end).
static void log_close(void) {
    if (__atomic_exchange_n(&g_log_state, LOG_OFF, __ATOMIC_ACQ_REL) != LOG_FILE) return;
    plat_append_close(g_log_file);
    g_log_file = NULL;
}

static void parse_trace(void) {
    const char *e = cfg_get("MKW_TRACE");   // no default: nothing is traced when unset
    if (!e) return;
    static const struct { const char *name; unsigned bit; } names[] = {
        {"svc", RT_TRACE_SVC}, {"host", RT_TRACE_HOSTCALL}, {"fs", RT_TRACE_FS},
        {"gfx", RT_TRACE_GFX}, {"perf", RT_TRACE_PERF}, {"sched", RT_TRACE_SCHED}, {"audio", RT_TRACE_AUDIO},
        {"present", RT_TRACE_PRESENT}, {"draw", RT_TRACE_DRAW}, {"all", ~0u}};
    for (const char *p = e; *p;) {
        size_t n = strcspn(p, ",");
        int known = 0;
        for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
            if (strlen(names[i].name) == n && !strncmp(p, names[i].name, n)) rt_trace |= names[i].bit, known = 1;
        if (!known && n) rt_log("MKW_TRACE: unknown item '%.*s' (svc, host, fs, gfx, perf, sched, audio, present, draw, all)", (int)n, p);
        p += n + (p[n] == ',');
    }
}

void rt_sha256(const void *p, size_t n, uint8_t out[32]) { sha256(p, n, out); }

// ---- configuration
static RtConfig cfg;
const RtConfig *rt_config(void) { return &cfg; }

// ---- runtime services the generated code calls (cpu.h)
// fnprof_hit: seqwatch.c (MKW_SEQ_WATCH, MKW_IMPORT_CENSUS)

// The guest's frame chain (x29) before a fatal stop at a guest instruction: the lr alone names only the last caller
// (1.8.0's first boot stopped in CentralHeap::Free with nothing about who freed).
static void guest_frames(const Cpu *c) {
    char d[128];
    uint64_t fp = c->x[29];
    for (int n = 0; n < 24 && fp && !(fp & 7) && plat_mem_readable(fp, 16); n++) {
        uint64_t next = LD64(fp), lr = LD64(fp + 8);
        rt_logf("  guest frame %2d: %s\n", n, ldr_describe(lr, d, sizeof d));
        if (next <= fp || next - fp > (64u << 20)) break;
        fp = next;
    }
}

void rt_brk(Cpu *c, uint32_t imm, uint64_t pc) {
    char at[128], lr[128];
    guest_frames(c);
    rt_fatal("brk #%#x at %s (lr %s)", imm, ldr_describe(pc, at, sizeof at), ldr_describe(c->x[30], lr, sizeof lr));
}

void rt_udf(Cpu *c, uint64_t pc) {
    char at[128], lr[128];
    for (int i = 0; i < 31; i++) rt_logf("  x%-2d %016llx%s", i, (unsigned long long)c->x[i], i % 4 == 3 ? "\n" : "");
    guest_frames(c);
    rt_fatal("undefined instruction at %s (lr %s)", ldr_describe(pc, at, sizeof at),
             ldr_describe(c->x[30], lr, sizeof lr));
}

#if defined(__x86_64__)
// The runtime and the game code are built for x86-64-v3 (tools/build/build.py ARCH_FLAGS), so on a CPU without AVX2,
// FMA or BMI2 (AMD FX, Intel before Haswell) the first such instruction kills the process before any log or window:
// issue #262 (FX-8320) only saw mkw.exe not open. This runs first of all constructors (101; the others, e.g.
// tick_scale_init's 128-bit multiply, may already use BMI2) and is itself built for the baseline x86-64.
// The -noavx2 package (build.py --cpu noavx2, x86-64-v2) asks only for SSE4.2.
#ifdef __AVX2__
#define CPU_OK() (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") && __builtin_cpu_supports("bmi2"))
#define CPU_MSG "This processor lacks AVX2, which this mkw-recomp package needs. Download the package whose name ends in " \
                "-noavx2 from https://github.com/adriadam10/mkw-recomp/releases/latest (more in " \
                "https://github.com/adriadam10/mkw-recomp/discussions/82)"
#else
#define CPU_OK() __builtin_cpu_supports("sse4.2")
#define CPU_MSG "This processor lacks SSE4.2, which even the -noavx2 package of mkw-recomp needs (an AMD Phenom or an " \
                "Intel Core 2 is too old)."
#endif
__attribute__((constructor(101), target("arch=x86-64"))) static void require_x86_64_v3(void) {
    __builtin_cpu_init();
    if (CPU_OK()) return;
    const char *msg = CPU_MSG;
    fprintf(stderr, "cpu: %s\n", msg);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "mkw-recomp", msg, NULL);
    _Exit(3);
}
#endif

// CNTPCT_EL0 at RT_TICK_HZ. The scale is set before main, so no thread reads it half written.
static PlatScale tick_scale;

__attribute__((constructor)) static void tick_scale_init(void) { tick_scale = plat_scale(RT_TICK_HZ, plat_counter_hz()); }

uint64_t rt_ticks_real(void) { return plat_scaled(tick_scale, plat_counter()); }

uint64_t rt_ticks(void) { return turbo_clock(rt_ticks_real()); }   // core/hacks/turbo.c: faster while the turbo is on

// ---- crash reporter
typedef struct { uintptr_t host; uint64_t guest; } FnRev;
static FnRev *fn_rev;
static uint64_t fn_rev_n;

static int by_host(const void *a, const void *b) {
    uintptr_t x = ((const FnRev *)a)->host, y = ((const FnRev *)b)->host;
    return x < y ? -1 : x > y;
}

// The lifted function that contains a host code address, by the nearest function start below it.
static uint64_t lifted_function(uintptr_t rip) {
    if (!fn_rev) {
        static RtModule mods[MAX_MODULES];
        int n = rt_linked_modules(mods, MAX_MODULES);
        uint64_t total = 0;
        for (int i = 0; i < n; i++) total += mods[i].count;
        fn_rev = malloc((total ? total : 1) * sizeof *fn_rev);
        if (!fn_rev) return 0;
        for (int i = 0; i < n; i++)
            for (uint64_t k = 0; k < mods[i].count; k++)
                fn_rev[fn_rev_n++] = (FnRev){(uintptr_t)mods[i].fns[k], mods[i].addrs[k]};
        qsort(fn_rev, fn_rev_n, sizeof *fn_rev, by_host);
    }
    uint64_t lo = 0, hi = fn_rev_n;
    while (lo < hi) {
        uint64_t mid = (lo + hi) / 2;
        if (fn_rev[mid].host <= rip) lo = mid + 1;
        else hi = mid;
    }
    return lo ? fn_rev[lo - 1].guest : 0;
}

static int readable(uint64_t a, uint64_t n) { return plat_mem_readable(a, n); }

static void crash_handler(const PlatCrash *x) {
    static volatile int32_t busy;
    if (plat_xchg32(&busy, 1)) plat_exit(71);
    char d[160];
    uintptr_t rip = x->rip;
    rt_logf("FATAL: %s (%#x) at host %p (%s+%#llx)", x->what, x->code, (void *)rip, x->module ? x->module : "mkw",
            (unsigned long long)x->offset);
    if (x->access >= 0)
        rt_logf(", %s address %#llx", x->access == 1 ? "writing" : x->access == 8 ? "executing" : "reading",
                (unsigned long long)x->addr);
    rt_log_raw("\n", 1);
    if (x->ret) {   // a wild jump: who made it, if it was a call
        uint64_t from = lifted_function(x->ret);
        rt_logf("  word at rsp %p%s%s\n", (void *)x->ret, from ? ", in lifted function " : "",
                from ? ldr_describe(from, d, sizeof d) : "");
    }
    // Only a fault in our own code is in a lifted function: one in another DLL's was given the nearest lifted function
    // below its address (#1019: ucrtbase.dll's memcpy read as "f_70000000c0 = main+0xc0")
    int own = !x->module || !strcmp(x->module, "mkw") || !strcmp(x->module, "mkwgame");
    uint64_t f = own ? lifted_function(rip) : 0;
    if (f) rt_logf("  in lifted function f_%llx = %s\n", (unsigned long long)f, ldr_describe(f, d, sizeof d));
    if (x->thread[0]) rt_logf("  thread \"%s\"\n", x->thread);
    if (x->host_stack[0]) rt_logf("  host stack: %s\n", x->host_stack);
    Cpu *c = kern_cpu();
    if (c) {
        for (int i = 0; i < 31; i++)
            rt_logf("  x%-2d %016llx%s", i, (unsigned long long)c->x[i], i % 4 == 3 ? "\n" : "");
        rt_logf("  sp  %016llx\n  pc  %016llx  lr %s\n", (unsigned long long)c->sp, (unsigned long long)c->pc,
                ldr_describe(c->x[30], d, sizeof d));
        uint64_t fp = c->x[29];
        for (int n = 0; n < 32 && fp && !(fp & 7) && readable(fp, 16); n++) {
            uint64_t next = LD64(fp), lr = LD64(fp + 8);
            rt_logf("  guest frame %2d: %s\n", n, ldr_describe(lr, d, sizeof d));
            if (next <= fp || next - fp > (64u << 20)) break;
            fp = next;
        }
    } else {
        rt_logf("  not on a guest thread\n");
    }
    fflush(stderr);
    plat_exit(71);
}

// ---- self-test: layout, dispatch table, host-function registry, without game files
static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("  FAIL: " __VA_ARGS__); putchar('\n'); } } while (0)

static double now_s(void) { return (double)plat_now_ns() / 1e9; }

static volatile int host_probe_hits;
static void host_probe(Cpu *c) { host_probe_hits++; c->x[0] = 42; }

static void check_cpu(void) {
#if defined(__aarch64__)
    // tools/build/build.py ARCH_FLAGS: ARMv8.2 with LSE atomics, FP16, RCpc, dot product and CRC32
    unsigned long hw = getauxval(AT_HWCAP);
    int ok = (hw & HWCAP_ATOMICS) && (hw & HWCAP_FPHP) && (hw & HWCAP_ASIMDHP) && (hw & HWCAP_LRCPC) &&
             (hw & HWCAP_ASIMDDP) && (hw & HWCAP_CRC32);
    printf("cpu: ARMv8.2 (LSE, FP16, RCpc, DotProd, CRC32) %s\n", ok ? "present" : "MISSING");
    CHECK(ok, "the lifted code is built for ARMv8.2 with LSE, FP16, RCpc, DotProd and CRC32");
#else
    __builtin_cpu_init();
    int ok = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") && __builtin_cpu_supports("bmi2");
    printf("cpu: x86-64-v3 (AVX2, FMA, BMI2) %s\n", ok ? "present" : "MISSING");
    CHECK(ok, "the lifted code is built for x86-64-v3");
#endif
}

// Layout: ascending, no overlap, below 2^39, and inside the window mem_init reserved.
static void check_layout(void) {
    const RtGameModule *lay = rt_game()->modules;
    int n = rt_game()->nmodules;
    printf("layout: %d modules\n", n);
    for (int i = 0; i < n; i++) {
        printf("  %-8s base %#llx  size %#10llx  end %#llx\n", lay[i].name, (unsigned long long)lay[i].base,
               (unsigned long long)lay[i].size, (unsigned long long)(lay[i].base + lay[i].size));
        CHECK(lay[i].size > 0, "%s has size 0", lay[i].name);
        CHECK(lay[i].base % 0x10000 == 0, "%s base is not 64 KiB aligned", lay[i].name);
        CHECK(lay[i].base + lay[i].size <= RT_KERNEL_BASE, "%s reaches into the kernel region", lay[i].name);
        if (i) {
            CHECK(lay[i].base > lay[i - 1].base, "%s base is not above %s", lay[i].name, lay[i - 1].name);
            CHECK(lay[i - 1].base + lay[i - 1].size <= lay[i].base, "%s overlaps %s", lay[i - 1].name, lay[i].name);
        }
        uint64_t end;
        int ours = plat_mem_state(lay[i].base, lay[i].base + 1, &end) == PLAT_MEM_RESERVED;
        CHECK(ours, "%s is not inside the reserved module window", lay[i].name);
    }
    const RtGuestLayout *g = mem_layout();
    printf("guest memory: aslr %#llx+%#llx stack %#llx heap %#llx alias %#llx+%#llx kernel %#llx host functions %#llx\n",
           (unsigned long long)g->aslr.base, (unsigned long long)g->aslr.size, (unsigned long long)g->stack.base,
           (unsigned long long)g->heap.base, (unsigned long long)g->alias.base, (unsigned long long)g->alias.size,
           (unsigned long long)g->kernel.base, (unsigned long long)g->hostfn.base);
    CHECK(g->alias.base + g->alias.size <= lay[0].base && g->heap.base + g->heap.size <= g->alias.base,
          "guest regions overlap");
}

// Every function start dispatches to its own function. The word after a start (unless that is a start too), a
// misaligned address and the word below the module dispatch to nothing.
static void check_modules(const RtModule *mods, int n) {
    uint64_t total = 0;
    for (int i = 0; i < n; i++) {
        const RtModule *m = &mods[i];
        const RtGameModule *l = NULL;
        for (int k = 0; k < rt_game()->nmodules; k++)
            if (!strcmp(rt_game()->modules[k].name, m->name)) l = &rt_game()->modules[k];
        CHECK(l && l->base == m->base && l->size == m->size, "%s: linked base/size differ from the layout", m->name);

        uint64_t bad = 0, bad_neg = 0;
        for (uint64_t k = 0; k < m->count; k++) {
            uint64_t a = m->addrs[k];
            if (rt_dispatch_lookup(a) != m->fns[k] && bad++ < 5)
                printf("  FAIL: %s_fn_addrs[%llu] %#llx does not dispatch to its function\n", m->name,
                       (unsigned long long)k, (unsigned long long)a);
            int next_is_start = k + 1 < m->count && m->addrs[k + 1] == a + 4;
            if ((!next_is_start && rt_dispatch_lookup(a + 4)) || rt_dispatch_lookup(a + 2)) bad_neg++;
        }
        if (rt_dispatch_lookup(m->base - 4)) bad_neg++;
        failures += bad > 0;
        CHECK(!bad_neg, "%s: %llu addresses that are not function starts dispatch to a function", m->name,
              (unsigned long long)bad_neg);
        uint64_t lo = m->count ? m->addrs[0] : 0, hi = m->count ? m->addrs[m->count - 1] : 0;
        printf("  %-8s %8llu functions, first %#llx, last %#llx: %s\n", m->name, (unsigned long long)m->count,
               (unsigned long long)lo, (unsigned long long)hi, bad || bad_neg ? "FAIL" : "ok");
        total += m->count;
    }
    printf("  total    %8llu functions\n", (unsigned long long)total);
}

static void bench(const RtModule *mods, int n) {
    uint64_t total = 0, sink = 0;
    double t0 = now_s();
    for (int i = 0; i < n; i++) {
        for (uint64_t k = 0; k < mods[i].count; k++) sink += (uintptr_t)rt_dispatch_lookup(mods[i].addrs[k]);
        total += mods[i].count;
    }
    double dt = now_s() - t0;
    __asm__ volatile("" ::"r"(sink));
    if (total) printf("lookup: %.1f ns per function start (address order)\n", dt * 1e9 / (double)total);
}

// Memory SVCs without modules: heap, physical memory in the alias region, a stack move, QueryMemory, GetInfo; and at
// each step what memory.c's books vouch for (mem_guest_readable, patches.c's UI hooks): never a moved stack's source,
// unmapped alias pages or host memory.
static void check_memory(void) {
    const RtGuestLayout *g = mem_layout();
    RtMemoryInfo q;
    uint64_t heap = 0, v = 0;
    int before = failures;
    CHECK(mem_set_heap_size(0x400000, &heap) == 0 && heap == g->heap.base, "SetHeapSize 4 MiB");
    memset((void *)(uintptr_t)heap, 0xAB, 0x400000);
    mem_query(heap + 0x1000, &q);
    CHECK(q.base == heap && q.size == 0x400000 && q.state == 5 && q.perm == 3, "QueryMemory on the heap");
    CHECK(mem_guest_readable(heap, 0x400000) && mem_guest_readable(heap + 0x3fffff, 0) &&
              !mem_guest_readable(heap + 0x3fff80, 0x100) && !mem_guest_readable(heap + 0x400000, 1),
          "the books (mem_guest_readable) do not end at the heap's size");
    CHECK(mem_set_heap_size(0x300000, &heap) != 0, "SetHeapSize accepts a size that is not a 2 MiB multiple");

    uint64_t a = g->alias.base + 0x100000;
    CHECK(mem_map_physical(a, 0x10000) == 0, "MapPhysicalMemory");
    ST64(a + 0x8000, 0x1234);
    CHECK(mem_map_physical(a - 0x4000, 0x20000) == 0 && LD64(a + 0x8000) == 0x1234,
          "MapPhysicalMemory over a mapped range lost its contents");
    mem_query(a, &q);
    CHECK(q.base == a - 0x4000 && q.size == 0x20000 && q.state == 5, "QueryMemory on mapped alias pages");
    CHECK(mem_guest_readable(a - 0x4000, 0x20000) && !mem_guest_readable(a - 0x4010, 0x20) &&
              !mem_guest_readable(a + 0x1c000 - 0x10, 0x20),
          "the books (mem_guest_readable) do not end at the mapped alias pages");
    mem_info(7, &v);
    CHECK(v == 0x400000 + 0x20000, "GetInfo 7 (used memory) %#llx", (unsigned long long)v);

    uint64_t stack = g->stack.base + 0x100000;
    ST64(a + 8, 0x99);
    CHECK(mem_map(stack, a, 0x4000) == 0 && LD64(stack + 8) == 0x99, "MapMemory alias -> stack did not copy");
    ST64(stack + 0x10, 0x5678);
    mem_query(stack, &q);
    CHECK(q.base == stack && q.size == 0x4000 && q.state == 0xB, "QueryMemory on a moved stack");
    mem_query(a, &q);
    CHECK(q.base == a && q.state == 5 && q.perm == 0, "QueryMemory on a moved stack's source");
    CHECK(!mem_guest_readable(a, 8) && !mem_guest_readable(a + 0x3ff0, 0x20) && mem_guest_readable(a + 0x4000, 0x100),
          "the books (mem_guest_readable) vouch for a moved stack's source");
    CHECK(mem_unmap_physical(a, 0x4000) != 0, "UnmapPhysicalMemory under a moved stack");
    CHECK(mem_unmap(stack, a, 0x4000) == 0 && LD64(a + 0x10) == 0x5678, "UnmapMemory did not copy the stack back");
    CHECK(mem_guest_readable(a, 0x4000), "the books (mem_guest_readable) left out a stack's source after UnmapMemory");

    CHECK(mem_unmap_physical(a - 0x4000, 0x20000) == 0, "UnmapPhysicalMemory");
    mem_query(a, &q);
    CHECK(q.state == 0 && q.base == g->alias.base && q.size == g->alias.size, "QueryMemory on the free alias region");
    CHECK(!mem_guest_readable(a, 1), "the books (mem_guest_readable) vouch for unmapped alias pages");
    CHECK(mem_map_physical(a, 0x1000) == 0 && LD64(a + 0x10) == 0 && mem_unmap_physical(a, 0x1000) == 0,
          "remapped physical memory is not zeroed");
    // More than the whole pool (MKW's 9.6 GiB; TotK's test mapped 4 GiB), inside the 64 GiB alias region.
    uint64_t over = (g->pool + 0x200000) & ~0x1fffffull;
    CHECK(mem_map_physical(g->alias.base, over) == 0x10801,
          "MapPhysicalMemory beyond the pool is not LimitReached");
    mem_query(RT_HOSTFN_BASE + 0x40, &q);
    CHECK(q.state == 0x10 && q.base == RT_HOSTFN_BASE, "QueryMemory on the host-function window");
    mem_query(g->alias.base + g->alias.size + 0x1000, &q);
    CHECK(q.state == 3 && q.base == g->alias.base + g->alias.size, "QueryMemory on host memory");
    CHECK(!mem_guest_readable(RT_HOSTFN_BASE + 0x40, 8) && !mem_guest_readable(g->alias.base + g->alias.size, 8) &&
              !mem_guest_readable(~0ull - 0x10, 0x100),
          "the books (mem_guest_readable) vouch for host memory");
    // The frame walks' check (plat_mem_readable): 16 bytes at a frame pointer just below 2^64, or a size that wraps
    // from memory that is there, are no memory.
    uint64_t own = (uint64_t)(uintptr_t)&v;
    CHECK(plat_mem_readable(own, 8) && !plat_mem_readable(0xfffffffffffffff8ull, 16) &&
              !plat_mem_readable(own, ~0ull) && !plat_mem_readable(own, 0 - own),
          "plat_mem_readable says yes to a range up to or past 2^64");
    CHECK(mem_set_heap_size(0, &heap) == 0, "SetHeapSize 0");
    CHECK(!mem_guest_readable(g->heap.base, 1), "the books (mem_guest_readable) vouch for a freed heap");
    printf("memory: heap, physical memory, stack move, QueryMemory, GetInfo, the books, readable ranges: %s\n",
           failures > before ? "FAIL" : "ok");
}

#ifdef _WIN32
// Windows' lazy commit (memory.c lazy_fault): threads that read the same reserved 2 MiB of the heap fault together and
// the first one commits it. A read whose hook looked only after that commit went to the crash handler, since no hook
// follows lazy_fault for reads: the first chunk crashed in each of 5 runs (8 threads). Each reader reads its own page a
// few µs after the round starts (0-19 µs, another stagger each round), so that some faults land while the first one's
// commit runs. One page of each chunk per reader is touched: 512 MiB of commit, a few MiB of RAM, given back after.
enum { RACE_CHUNKS = 256, RACE_MAX = 8 };
static uint64_t race_heap;
static int64_t race_round, race_done;

static void race_reader(void *arg) {
    int id = (int)(intptr_t)arg;
    for (int64_t r = 1; r <= RACE_CHUNKS; r++) {
        while (__atomic_load_n(&race_round, __ATOMIC_ACQUIRE) < r) plat_yield();
        uint64_t t0 = plat_now_ns(), d = (uint64_t)((id * 7 + r * 3) % 16) * 1250;
        while (plat_now_ns() - t0 < d) {}
        (void)*(volatile uint8_t *)(uintptr_t)(race_heap + ((uint64_t)(r - 1) << 21) + (uint64_t)id * 0x1000 + 0x40);
        __atomic_add_fetch(&race_done, 1, __ATOMIC_ACQ_REL);
    }
}

static void check_lazy_race(void) {
    int before = failures, fresh = 0, n = 0;
    uint32_t cpus = plat_cpu_count();
    int want = cpus > RACE_MAX ? RACE_MAX : cpus > 3 ? (int)cpus - 1 : 2;
    if (mem_set_heap_size((uint64_t)RACE_CHUNKS << 21, &race_heap) != 0) {
        CHECK(0, "SetHeapSize %d MiB for the lazy commit race", RACE_CHUNKS * 2);
        return;
    }
    PlatThread *t[RACE_MAX];
    while (n < want && (t[n] = plat_thread_new(race_reader, (void *)(intptr_t)n, "lazy race"))) n++;
    CHECK(n == want, "lazy commit race: %d of %d reader threads started", n, want);
    double t0 = now_s();
    for (int64_t r = 1; n && r <= RACE_CHUNKS; r++) {
        uint64_t end, c = race_heap + ((uint64_t)(r - 1) << 21);
        fresh += plat_mem_state(c, c + 0x1000, &end) == PLAT_MEM_RESERVED;   // 0 with MKW_LAZY_COMMIT=0
        __atomic_store_n(&race_round, r, __ATOMIC_RELEASE);
        while (__atomic_load_n(&race_done, __ATOMIC_ACQUIRE) < r * n) plat_yield();
    }
    for (int i = 0; i < n; i++) plat_thread_join(t[i]);
    CHECK(mem_set_heap_size(0, &race_heap) == 0, "SetHeapSize 0 after the lazy commit race");
    printf("lazy commit: %d threads read %d fresh 2 MiB chunks together (%d still reserved) in %.0f ms: %s\n", n,
           RACE_CHUNKS, fresh, (now_s() - t0) * 1e3, failures > before ? "FAIL" : "ok");
}
#endif

// Guest protections on the host's pages (platform.h plat_page_size): 4 KiB ranges that do not cover whole host pages
// (Linux on Apple silicon: 16 KiB; MKW_HOST_PAGE_KIB=16 runs the same paths on a 4 KiB kernel). As the module data
// permissions MKW sets at boot (0.1.18 died at subsdk0's +0xbe000 size 0x2000): no failure, the guest pages sharing a
// host page keep their access and bytes, and a decommitted guest page reads zero when committed again. In the alias
// region far above what check_memory maps; plat_* directly, so memory.c's books never see it.
static void check_host_pages(void) {
    const uint64_t hp = plat_page_size(), pg = 0x1000, x = mem_layout()->alias.base + (32ull << 30);
    volatile uint8_t *b = (volatile uint8_t *)(uintptr_t)x;
    uint64_t end;
    int before = failures;
    CHECK(plat_mem_commit(x, 4 * hp), "commit of 4 host pages");
    memset((void *)(uintptr_t)x, 0xAB, 4 * hp);
    // one guest page read-only inside host page 0: its neighbours stay writable (a write below faults if not)
    CHECK(plat_mem_protect(x + pg * (hp > pg), pg, PLAT_PROT_READ), "a read-only guest page inside a host page");
    CHECK(plat_mem_state(x + pg * (hp > pg), x + hp, &end) == PLAT_PROT_READ,
          "that guest page's state is not read-only");
    if (hp > pg) b[0] = 1, b[2 * pg] = 2;
    CHECK(plat_mem_loose_pages(x, hp) == (hp > pg), "host pages more accessible than asked: %llu",
          (unsigned long long)plat_mem_loose_pages(x, hp));
    // a whole host page read-only: nothing loose; read-write again after
    CHECK(plat_mem_protect(x + hp, hp, PLAT_PROT_READ) && plat_mem_loose_pages(x + hp, hp) == 0 &&
              plat_mem_readable(x + hp, hp) && plat_mem_protect(x + hp, hp, PLAT_PROT_RW),
          "a whole host page read-only and back");
    // subsdk0's case: 2 guest pages ending a host page, 4 KiB aligned only
    CHECK(plat_mem_protect(x + 3 * hp - 2 * pg, 2 * pg, PLAT_PROT_READ) &&
              plat_mem_protect(x + 3 * hp - 2 * pg, 2 * pg, PLAT_PROT_RW),
          "protecting guest pages that end a host page");
    b[2 * hp] = 3;
    // a decommitted guest page shares its host page with committed ones: they keep their bytes, it reads zero after
    CHECK(plat_mem_decommit(x + 3 * hp, pg) && plat_mem_state(x + 3 * hp, x + 4 * hp, &end) == PLAT_MEM_RESERVED,
          "decommit of one guest page");
    CHECK(hp == pg || b[3 * hp + pg] == 0xAB, "the decommit lost a neighbour's bytes");
    CHECK(plat_mem_commit(x + 3 * hp, pg) && b[3 * hp] == 0 && b[3 * hp + pg - 1] == 0,
          "a guest page decommitted inside a host page does not read zero when committed again");
    CHECK(b[0] == (hp > pg ? 1 : 0xAB) && b[2 * hp] == 3, "the protection changes lost bytes");
    CHECK(plat_mem_decommit(x, 4 * hp) && !plat_mem_readable(x, 1) && !plat_mem_readable(x + 4 * hp - 1, 1),
          "decommitted host pages stay readable");
    CHECK(plat_mem_commit(x, 4 * hp) && b[0] == 0 && b[2 * hp] == 0 && plat_mem_decommit(x, 4 * hp),
          "host pages decommitted whole do not read zero when committed again");
    printf("host pages: %llu KiB, guest protections and decommits per host page: %s\n", (unsigned long long)(hp >> 10),
           failures > before ? "FAIL" : "ok");
}

static int selftest(void) {
    static RtModule mods[MAX_MODULES];
    int n = rt_linked_modules(mods, MAX_MODULES);

    check_cpu();
    check_layout();
    uint64_t probe = hostfn_register("<selftest probe>", host_probe);

    double t0 = now_s();
    hostfn_seal();
    double dt = now_s() - t0;
    RtDispatchStats s = rt_dispatch_stats();
    printf("dispatch: %d modules linked, table covers %#llx-%#llx: %llu slots, %.1f MiB reserved, built in %.0f ms\n",
           n, (unsigned long long)s.lo, (unsigned long long)s.hi, (unsigned long long)s.slots,
           (double)s.table_bytes / (1 << 20), dt * 1e3);
    check_modules(mods, n);
    CHECK(s.functions > 0, "no functions linked");
    Cpu *c = plat_aligned_alloc(sizeof(Cpu), 64);
    memset(c, 0, sizeof *c);
    uint64_t r = rt_call(c, probe, 1, (uint64_t)7);
    CHECK(rt_dispatch_lookup(probe) && r == 42 && host_probe_hits == 1 && c->x[30] == 0,
          "a registered host function does not dispatch through rt_call");
    uint64_t unused = probe + 16;   // hostfn_seal registers the HOST_FUNCTION entries after the probe's own
    while (hostfn_name(unused)) unused += 16;
    CHECK(!rt_dispatch_lookup(unused), "an unregistered host-function address dispatches");
    CHECK(rt_dispatch_lookup(RT_RET_HOST), "the rt_call return sentinel is not registered");
    plat_aligned_free(c);
    bench(mods, n);

    void *k1 = mem_kernel_alloc(0x200, 16), *k2 = mem_kernel_alloc(0x2000, 0x1000);
    CHECK((uintptr_t)k1 - RT_KERNEL_BASE < RT_KERNEL_SIZE && !((uintptr_t)k2 & 0xFFF) && k1 != k2,
          "kernel-region allocation");
    mem_kernel_free(k1, 0x200);
    CHECK(mem_kernel_alloc(0x200, 16) == k1, "a freed kernel-region block is not reused");
    check_memory();
#ifdef _WIN32
    check_lazy_race();
#endif
    check_host_pages();

    float used, total, proc;
    plat_mem_info(&used, &total, &proc);
    if (proc >= 0) printf("process: working set %.0f MiB\n", proc);
    printf("selftest: %s (%d failures)\n", failures ? "FAILED" : "passed", failures);
    return failures ? 1 : 0;
}

static int usage(const char *argv0) {
    fprintf(stderr, "usage: %s [--exefs DIR] [--romfs DIR|FILE.nup|FILE.nx] [--nup FILE] [--profile DIR] [--mod NAME]... [--launcher | --play | --selftest | --probe-loader | --probe-plugin | "
                    "--probe-cfg | --probe-kernel | --probe-audio | --probe-services | --probe-fs | --probe-gfx-abi | "
                    "--probe-nvn | --probe-nvn-tex | --probe-window | --probe-vkmem | "
                    "--probe-vkexec | --probe-astc | --probe-framegen | --probe-gpu-clocks | --probe-fps | --probe-wheel | --probe-oflow | --probe-fsr-fg | --probe-merge | --probe-spill | --probe-share | --probe-discord | --probe-dsu | --probe-texpre | --texpre | --prewarm | --gpu-key | --boot |--seconds S [--shot PNG]]\n", argv0);
    return 2;
}

// Paths for a copied folder (tools/package_build.py). Per path: MKW_EXEFS, MKW_ROMFS, MKW_PROFILE_DIR, else the
// selected game folder (exefs, romfs, profile) if it exists, else the path baked in at build time. A relative
// value is relative to the selected game folder.
static char pp_exefs[PLAT_PATH_MAX * 2], pp_romfs[PLAT_PATH_MAX * 2], pp_profile[PLAT_PATH_MAX * 2];

static const char *portable_path(const char *dir, const char *var, const char *sub, const char *must, char *out, size_t cap,
                                 const char *fallback) {
    const char *e = cfg_get(var);
    if (e && *e) {
        int abs_path = e[0] == '\\' || e[0] == '/' || e[1] == ':';
        if (abs_path) snprintf(out, cap, "%s", e);
        else snprintf(out, cap, "%s/%s", dir, e);
        return out;
    }
    char probe[PLAT_PATH_MAX * 3];
    snprintf(out, cap, "%s/%s", dir, sub);
    if (!must) return plat_dir_exists(out) ? out : fallback;   // a folder of loose files
    snprintf(probe, sizeof probe, "%s/%s", out, must);
    return plat_file_exists(probe) ? out : fallback;
}

// The package or folder the last setup linked (setup-state.json's "romfs": "link PATH", tools/prepare/prepare.py), for
// a start whose mkw.ini lost its romfs line: #1038 (0.1.21 AppImage, a .nup linked) read "RomFS  not found" with an
// empty path from its second start on, the setup's record still naming the package. NULL when there is none.
// json.dumps writes non-ASCII as \uXXXX (surrogate pairs past the BMP): read back as UTF-8.
static unsigned json_hex4(const char *p) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char h = p[i];
        int d = h >= '0' && h <= '9'   ? h - '0'
                : h >= 'a' && h <= 'f' ? h - 'a' + 10
                : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                       : -1;
        if (d < 0) return 0x110000;
        v = v * 16 + (unsigned)d;
    }
    return v;
}

static const char *setup_linked_romfs(const char *dir, char *out, size_t cap) {
    char path[PLAT_PATH_MAX * 3];
    snprintf(path, sizeof path, "%s/setup-state.json", dir);
    uint64_t size = 0;
    char *data = (char *)plat_file_read(path, &size);
    if (!data) return NULL;
    char *text = realloc(data, (size_t)size + 1);
    if (!text) return free(data), NULL;
    text[size] = 0;
    static const char pat[] = "\"romfs\": \"link ";
    const char *p = strstr(text, pat);
    size_t n = 0;
    if (p)
        for (p += sizeof pat - 1; *p && *p != '"' && n + 5 < cap; p++) {
            if (*p == '\\' && p[1] == 'u') {
                unsigned u = json_hex4(p + 2);
                if (u >= 0xd800 && u < 0xdc00 && p[6] == '\\' && p[7] == 'u') {
                    unsigned lo = json_hex4(p + 8);
                    if (lo >= 0xdc00 && lo < 0xe000) u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00), p += 6;
                }
                if (u > 0x10ffff) break;
                p += 5;
                if (u < 0x80) out[n++] = (char)u;
                else if (u < 0x800) out[n++] = (char)(0xc0 | u >> 6), out[n++] = (char)(0x80 | (u & 63));
                else if (u < 0x10000)
                    out[n++] = (char)(0xe0 | u >> 12), out[n++] = (char)(0x80 | (u >> 6 & 63)),
                    out[n++] = (char)(0x80 | (u & 63));
                else
                    out[n++] = (char)(0xf0 | u >> 18), out[n++] = (char)(0x80 | (u >> 12 & 63)),
                    out[n++] = (char)(0x80 | (u >> 6 & 63)), out[n++] = (char)(0x80 | (u & 63));
                continue;
            }
            if (*p == '\\' && p[1]) p++;   // JSON's \\ and \"
            out[n++] = *p;
        }
    out[n] = 0;
    free(text);
    return n ? out : NULL;
}

static void portable_paths(RtConfig *c) {
    const char *exe = cfg_game_dir();
    c->exefs = portable_path(exe, "MKW_EXEFS", "exefs", "main.npdm", pp_exefs, sizeof pp_exefs, c->exefs);
    // The RomFS: a romfs/ folder of loose files in the selected game folder, as exefs/ (MKW_ROMFS, mkw.ini's romfs and
    // --romfs may also name a .nup package, romfs.c).
    c->romfs = portable_path(exe, "MKW_ROMFS", "romfs", NULL, pp_romfs, sizeof pp_romfs, c->romfs);
    // NULL too: the start screen's paths (run_launcher) set only the profile, and #1038's case crashed it there
    if ((!c->romfs || !*c->romfs) && setup_linked_romfs(exe, pp_romfs, sizeof pp_romfs)) {
        rt_log("cfg: mkw.ini names no romfs; the last setup linked %s, used and written back", pp_romfs);
        c->romfs = pp_romfs;
        cfg_set("MKW_ROMFS", pp_romfs);
        cfg_save();
    }
    c->profile = portable_path(exe, "MKW_PROFILE_DIR", "profile", ".", pp_profile, sizeof pp_profile, c->profile);
    if (!*c->profile) {   // the player's build bakes no path in: saves go to profile/ in the selected game folder
        snprintf(pp_profile, sizeof pp_profile, "%s/profile", exe);
        plat_file_mkdir_p(pp_profile);
        c->profile = pp_profile;
    }
    // RecompLauncher's game folder is <install>/recompdata since 0.1.19 (#830); the saves of 0.1.18 and older stayed in
    // <install>/profile (#1096): copied over while the new profile has no account (fs_host.c)
    const char *launcher_data = getenv("RECOMPLAUNCHER_DATA"), *profile_dir = cfg_get("MKW_PROFILE_DIR");
    char old[PLAT_PATH_MAX * 2];
    char *sep = launcher_data && *launcher_data && !(profile_dir && *profile_dir) && plat_exe_path(old, sizeof old)
                    ? plat_last_sep(old)
                    : NULL;
    if (sep && (size_t)(sep - old) + sizeof "/profile" <= sizeof old) {
        strcpy(sep, "/profile");
        if (strcmp(old, c->profile)) fs_host_migrate_profile(old, c->profile);
    }
}

// name is one of the comma-separated entries of list (spaces around an entry ignored, as plugins_load reads it)
static int mods_list_has(const char *list, const char *name) {
    size_t n = strlen(name);
    for (const char *s = list; *s;) {
        const char *end = strchr(s, ','), *next = end ? end + 1 : s + strlen(s);
        if (!end) end = next;
        while (s < end && (*s == ' ' || *s == '\t')) s++;
        while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
        if ((size_t)(end - s) == n && !memcmp(s, name, n)) return 1;
        s = next;
    }
    return 0;
}

// ---- Close game: from the game back to the start screen (the native overlay's question before Quit game, ui/overlay)
// The game is another process than the start screen, in a fresh address space (run_launcher), so going back is a
// process again:
//   Windows: the start screen's process waits for the game's (plat_run_again). The game ends with EXIT_TO_START; the
//            waiting process then runs the start screen in a new process (MKW_BACK_TO_START=wait), which ends with
//            EXIT_PLAY on Play, and the waiting process runs the game again. So one process waits for the whole
//            session, whoever started it (Steam, a console) sees one program, and its exit code is the last game's.
//   Linux:   the game replaced the start screen's process (execv); it replaces itself with the start screen
//            (MKW_BACK_TO_START=1), which on Play replaces itself with the game as ever.
// Only that exit code brings the start screen back: a crash, a fatal error and the window's close button end with
// another one and everything ends. MKW_FROM_START=1 tells the game that a start screen started it (not --play,
// MKW_NO_LAUNCHER=1 or another program's MKW_LAUNCHED), so that there is one to go back to.
#define ENV_FROM_START "MKW_FROM_START"
#define ENV_BACK_TO_START "MKW_BACK_TO_START"
#define ENV_RESTARTED_FROM "MKW_RESTARTED_FROM"   // Restart game on Windows: the pid of the game before (wait_restarted_from)
// Restart game (rt_restart_game) is the same kind of process again, with the game in place of the start screen: on
// Windows a game a start screen started ends with EXIT_RESTART and the waiting process runs the game again; any other
// game starts a new process with its own arguments, which waits for this one to end, and ends. On Linux the game
// replaces itself with the game.
enum { EXIT_TO_START = 0x6D6B7701, EXIT_PLAY = 0x6D6B7702, EXIT_RESTART = 0x6D6B7703 };   // "mkw", 1, 2 and 3: no exit
                                                                                          // code of a crash or rt_fatal

int rt_from_start_screen(void) {
    const char *e = getenv(ENV_FROM_START);
    return e && !strcmp(e, "1");
}

// The game's last call once its saves are finished and its mods said goodbye (gfx_present.c).
void rt_back_to_start(void) {
#ifdef _WIN32
    // the start screen's window is another process's: Windows lets it come to the front only when the one in front
    // (this one) allows it, as shell_host.cpp does for the game's window
    __declspec(dllimport) int __stdcall AllowSetForegroundWindow(unsigned long process_id);   // user32
    AllowSetForegroundWindow((unsigned long)-1);   // ASFW_ANY
    plat_exit(EXIT_TO_START);
#else
    plat_setenv("MKW_LAUNCHED", "");
    plat_setenv(ENV_FROM_START, "");
    plat_setenv("MKW_REEXEC", "");   // memory.c's count of this game's own restarts: the next game starts at none
    plat_setenv(ENV_BACK_TO_START, "1");
    plat_exec_fresh();
    plat_reexec();
#endif
}

void rt_restart_game(void) {
#ifdef _WIN32
    __declspec(dllimport) int __stdcall AllowSetForegroundWindow(unsigned long process_id);   // user32
    AllowSetForegroundWindow((unsigned long)-1);   // ASFW_ANY: the new game's window comes to the front
    if (rt_from_start_screen()) plat_exit(EXIT_RESTART);   // play() below runs it again
    // a new process of its own: it waits for this one to end (wait_restarted_from), which holds the profile's lock
    char pid[16];
    snprintf(pid, sizeof pid, "%u", (unsigned)plat_process_id());
    plat_setenv(ENV_RESTARTED_FROM, pid);
#else
    plat_setenv("MKW_REEXEC", "");   // memory.c's count of this game's own restarts: the next game starts at none
    plat_exec_fresh();
#endif
    if (plat_start_again() == 0) plat_exit(0);   // (Linux: not reached on success)
    const char *msg = "Restart game: the game could not be started again. Start it again yourself; your progress up "
                      "to the last save is kept.";
    rt_log("%s", msg);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "mkw-recomp", msg, NULL);
    plat_exit(70);
}

// A game Restart game started in a new process of its own (Windows): the game before it may not have ended yet, and
// until it has, it holds the profile's lock (boot.c lock_profile: "already running", 02/12/2026) and its GPU memory.
static void wait_restarted_from(void) {
    const char *from = getenv(ENV_RESTARTED_FROM);
    if (!from || !*from) return;
    const uint32_t pid = (uint32_t)strtoul(from, NULL, 10);
    plat_setenv(ENV_RESTARTED_FROM, "");
    if (pid) plat_wait_process(pid, 30000);
}

// Play: the game in a new process. On Windows this one waits for it and for every start screen and game after a
// Close game or a Restart game, and ends with the last one's exit code; on Linux the first plat_run_again does not
// come back.
static _Noreturn void play(void) {
    for (;;) {
        plat_setenv("MKW_LAUNCHED", "1");
        plat_setenv(ENV_FROM_START, "1");
        int code = plat_run_again();
        while (code == EXIT_RESTART) {
            rt_log("launcher: the game was restarted (Restart game): the game again, in a new process");
            code = plat_run_again();
        }
        if (code != EXIT_TO_START) plat_exit(code);
        rt_log("launcher: the game was closed (Close game): the start screen again, in a new process");
        log_close();   // the new start screen writes logs/launcher.log
        plat_setenv("MKW_LAUNCHED", "");
        plat_setenv(ENV_FROM_START, "");
        plat_setenv(ENV_BACK_TO_START, "wait");
        code = plat_run_again();
        plat_setenv(ENV_BACK_TO_START, "");
        if (code != EXIT_PLAY) plat_exit(code);
    }
}

// The start screen (ui/launcher/launcher.cpp) comes first in the player's build (no linked game code) on a plain start, and in
// build/mkw with --launcher. --play, MKW_NO_LAUNCHER=1 or any other mode skip it; Play runs the process again with
// MKW_LAUNCHED=1, so the game claims its address space in a fresh process (and on Windows the window's libraries are
// gone).
static int want_launcher(int argc, char **argv) {
    const char *done = getenv("MKW_LAUNCHED"), *off = getenv("MKW_NO_LAUNCHER");
    if ((done && *done) || (off && !strcmp(off, "1"))) return 0;
    // Close game (below): the start screen again, whatever Start screen in the General tab says now
    const char *back = getenv(ENV_BACK_TO_START);
    if (back && *back) return 1;
    int asked = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--launcher")) asked = 1;
        else if (!strcmp(argv[i], "--gb-install")) asked = 1, i++;   // GameBanana's 1-Click: the Mods page
        else if (!strcmp(argv[i], "--exefs") || !strcmp(argv[i], "--romfs") || !strcmp(argv[i], "--nup") ||
                 !strcmp(argv[i], "--profile"))
            i++;
        else return 0;   // --play, a mode, --seconds: straight in
    }
    if (asked || !rt_game_builtin()) return 1;
    // build/mkw on a plain start (a shortcut, the file manager) goes straight in, as the tools that run it expect; with
    // Start screen set to Always (MKW_START_SCREEN, General tab) it opens the start screen as the player's build does.
    // The tools keep their start with --play or MKW_NO_LAUNCHER=1 (tools/runner/launch.py sets it).
    cfg_init();
    return !strcmp(cfg_value("MKW_START_SCREEN"), "always");
}

static const char *launcher_romfs_arg;

// Called again by the launcher after setup updates ROMFS: importing and merging must see the path the next game
// process will read, with exactly the same precedence as startup. An explicit argv path survives setup.
void launcher_refresh_romfs(void) {
    const char *romfs = launcher_romfs_arg;
    if (!romfs)
        romfs = portable_path(cfg_game_dir(), "MKW_ROMFS", "romfs", NULL, pp_romfs, sizeof pp_romfs,
                              rt_default_romfs);
    launcher_set_romfs(romfs ? romfs : "");
    shell_set_romfs(romfs ? romfs : "");   // the native start screen (ui/shell) checks the same path
}

static int run_launcher(int argc, char **argv) {
    cfg_init();   // mkw.ini: the settings pages read and write it
    // logs/launcher.log, with the crash handler: a start screen that stopped before its window showed left nothing on
    // disk, as the game's mkw.log only opens in the game's own process (#634, 19/11/2026: "didnt find any log"). Its
    // own name leaves mkw.log for the last-run notice. Keep the default local so relaunches cannot inherit it.
    const char *log_name = log_name_own();
    log_open(1, log_name ? log_name : "launcher");
    plat_crash_hook(crash_handler);
    // the Mods page merges against the same romfs the game will boot: argv wins, else MKW_ROMFS / mkw.ini,
    // else the selected installation, else the baked-in default
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--romfs") || !strcmp(argv[i], "--nup")) launcher_romfs_arg = argv[i + 1];
    launcher_refresh_romfs();
    // the players (Profiles page) live in the profile folder the game will use: --profile, else MKW_PROFILE_DIR /
    // mkw.ini, else profile/ in the selected installation
    const char *profile = NULL;
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--profile")) profile = argv[i + 1];
    if (!profile) {
        RtConfig paths = {.profile = rt_default_profile};
        portable_paths(&paths);
        profile = paths.profile;
    }
    if (profile && *profile) launcher_set_profile(profile);
    // the same for exefs: an import checks a mod's build id against the game it will run with
    const char *exefs = NULL;
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--exefs")) exefs = argv[i + 1];
    if (!exefs)
        exefs = portable_path(cfg_game_dir(), "MKW_EXEFS", "exefs", "main.npdm", pp_exefs, sizeof pp_exefs,
                              rt_default_exefs);
    if (exefs) launcher_set_exefs(exefs), shell_set_exefs(exefs);
    // Which start screen: the classic one (MKW_UI=classic, the default, or mkw.ini's [ui] shell;
    // ui/launcher, as it was) or the native one (ui/shell: MKW_UI=native).
    int native = shell_native();
    // Close game brought the player here (above; "wait": the process that started this one runs the game on Play).
    // Out of the environment at once: it is not for what this start screen starts (the update's new program, its own
    // restart for another game folder).
    const char *back_env = getenv(ENV_BACK_TO_START);
    int back = back_env && *back_env ? (!strcmp(back_env, "wait") ? 2 : 1) : 0;
    if (back) {
        plat_setenv(ENV_BACK_TO_START, "");
        rt_log("launcher: back from the game (Close game)");
        shell_from_game();
    }
    // (a 1-Click link this session started with was installed or asked about before the game: not again)
    for (int i = 1; i + 1 < argc && !back; i++)
        if (!strcmp(argv[i], "--gb-install")) launcher_gb_install(argv[i + 1]), shell_start_page(shell_gb_install(argv[i + 1]) ? "get_mods" : "mods");
    // the enabled mods' home items and pages (plugin/mkw_ui.h): only the native start screen draws them, so the classic
    // one loads no mod's UI library, as before it existed
    if (native) shell_hooks(), ui_ext_launcher_start(profile);
    int r = native ? shell_run() : launcher_run();
    ui_ext_host_end();   // on Windows this process waits for the game's: the mods' threads stop here
    if (r != LAUNCHER_PLAY) return r == LAUNCHER_FAILED ? 70 : 0;   // 70 as rt_fatal's
    if (back == 2) return EXIT_PLAY;   // Windows: the process waiting for this one starts the game (play)
    play();
}

int main(int argc, char **argv) {
    // --unpack PACKAGE DEST [PREFIX...]: a packed dump's files written out (sdk/fs/pack_unpack.c), for the setup; first,
    // as the setup runs it before the game code exists (no address space, launcher or log file needed)
    if (argc >= 2 && !strcmp(argv[1], "--unpack")) return pack_unpack_main(argc - 2, argv + 2);
    // --verify PACKAGE: every file of a packed dump read back and its .zs files decompressed (sdk/fs/pack_verify.c)
    if (argc >= 2 && !strcmp(argv[1], "--verify")) return pack_verify_main(argc - 2, argv + 2);
    if (want_launcher(argc, argv)) return run_launcher(argc, argv);
    wait_restarted_from();   // before the address space, the profile's lock and the GPU are claimed
#ifdef __linux__
    // MKW_ALLOW_PTRACE=1: let a debugger attach (tools/run/stacks.py) under yama ptrace_scope 1, without root.
    const char *pt = getenv("MKW_ALLOW_PTRACE");
    if (pt && !strcmp(pt, "1")) prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY, 0, 0, 0);
#endif
    mem_init();   // first: claim the guest address space before anything else can land there; reads mkw.ini
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    plat_crash_hook(crash_handler);
    parse_trace();
    prof_start();
    // Timed guest waits (kernel.c block_inner) sleep in whole milliseconds; at the default 15.6 ms tick a 1 ms wait
    // costs a full tick. MKW_TIMER_1MS=0 keeps the default for comparison.
    if (cfg_bool("MKW_TIMER_1MS")) plat_timer_1ms();
    cfg = (RtConfig){.exefs = rt_default_exefs, .romfs = rt_default_romfs, .profile = rt_default_profile,
                     .gpu = cfg_get("MKW_GPU")};
    portable_paths(&cfg);   // command-line paths below still win
    if (cfg.gpu && strcmp(cfg.gpu, "null") && strcmp(cfg.gpu, "vulkan")) {
        rt_logf("MKW_GPU must be null or vulkan, not '%s'\n", cfg.gpu);
        return 2;
    }
    // --replay DIR [options]: a capture (runtime/gfx/cap) through the back end, without the game
    if (argc >= 2 && !strcmp(argv[1], "--replay")) {
        log_open(0, NULL);
        return cap_replay_main(argc - 2, argv + 2);
    }
    const char *mode = NULL;
    static char extra_mods[1024];   // --mod NAME, repeatable: added to the Mods page's enabled list for this run
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--mod")) {
            if (++i == argc || strchr(argv[i], ',')) return usage(argv[0]);
            size_t len = strlen(extra_mods);
            snprintf(extra_mods + len, sizeof extra_mods - len, "%s%s", len ? "," : "", argv[i]);
            continue;
        }
        // --romfs takes the loose romfs/ folder or a packed dump, .nup or .nx (romfs.c); --nup is the same
        const char **path = !strcmp(argv[i], "--exefs") ? &cfg.exefs
                          : !strcmp(argv[i], "--romfs") || !strcmp(argv[i], "--nup") ? &cfg.romfs
                          : !strcmp(argv[i], "--profile") ? &cfg.profile : NULL;
        if (path) {
            if (++i == argc) return usage(argv[0]);
            *path = argv[i];
        } else if (!strcmp(argv[i], "--play") || !strcmp(argv[i], "--launcher")) {   // want_launcher's
        } else if (!strcmp(argv[i], "--gb-install")) {   // the start screen's (1-Click); Play re-runs this command line
            if (++i == argc) return usage(argv[0]);
        } else if (!strcmp(argv[i], "--seconds")) {
            char *end;
            if (++i == argc) return usage(argv[0]);
            double s = strtod(argv[i], &end);
            if (*end || !(s > 0) || s > 1e6) return usage(argv[0]);
            cfg.seconds = s;
        } else if (!strcmp(argv[i], "--shot")) {
            if (++i == argc) return usage(argv[0]);
            cfg.shot = argv[i];
        } else if (!mode && !strncmp(argv[i], "--", 2)) {
            mode = argv[i];
        } else {
            return usage(argv[0]);
        }
    }
    if (cfg.shot && !cfg.seconds) return usage(argv[0]);
    if (*extra_mods) {   // another launcher starts the game with its mod on, without touching the player's mkw.ini
        // a --mod the player also enabled is listed once: its plugin would otherwise load twice
        const char *on = cfg_get("MKW_MODS");
        char list[4096];
        snprintf(list, sizeof list, "%s", on && *on ? on : "");
        char extra[sizeof extra_mods];
        snprintf(extra, sizeof extra, "%s", extra_mods);
        for (char *m = extra, *next; m && *m; m = next) {
            next = strchr(m, ',');
            if (next) *next++ = 0;
            if (*m && !mods_list_has(list, m)) {
                size_t n = strlen(list);
                snprintf(list + n, sizeof list - n, "%s%s", n ? "," : "", m);
            }
        }
        plat_setenv("MKW_MODS", list);
    }
    if (cfg.seconds && mode) return usage(argv[0]);
    // the setup's warm step (--prewarm) keeps its log too, as logs/warm.log (MKW_LOG_NAME): until 18/11/2026 it went
    // nowhere, and prepare.py drops its output, so a prewarm that failed on a player's PC left no trace. Only with its
    // own name: a --prewarm by hand must not rotate the player's mkw.log
    const char *log_name = log_name_own();
    log_open(!mode || (!strcmp(mode, "--prewarm") && log_name), log_name);
    // the player the launcher picked (core/base/players.h): its account and save; the lock stays on the folder
    static char player_profile[PLAT_PATH_MAX * 2];
    cfg.profile_base = cfg.profile;
    player_active_dir(cfg.profile, player_profile, sizeof player_profile);
    cfg.profile = player_profile;
    if (!mode) {
        cfg.boot = cfg.seconds > 0;   // --seconds starts the game like --boot, with its checkpoints
        rt_boot();
        return 0;
    }
    if (!strcmp(mode, "--selftest")) return selftest();
    if (!strcmp(mode, "--probe-loader")) return probe_loader();
    if (!strcmp(mode, "--probe-cfg")) return probe_cfg();
    if (!strcmp(mode, "--probe-plugin")) return probe_plugin();
    if (!strcmp(mode, "--probe-kernel")) return probe_kernel();
    if (!strcmp(mode, "--probe-audio")) return probe_audio();
    if (!strcmp(mode, "--probe-services")) return probe_services();
    if (!strcmp(mode, "--probe-fs")) return probe_fs();
    if (!strcmp(mode, "--probe-gfx-abi")) return probe_gfx_abi();
    if (!strcmp(mode, "--probe-nvn")) return probe_nvn();
    if (!strcmp(mode, "--probe-nvn-tex")) return probe_nvn_tex();
    if (!strcmp(mode, "--probe-window")) return probe_window();
    if (!strcmp(mode, "--probe-vkmem")) return probe_vkmem();
    if (!strcmp(mode, "--probe-vkexec")) return probe_vkexec();
    if (!strcmp(mode, "--probe-astc")) return probe_astc();
    if (!strcmp(mode, "--probe-framegen")) return probe_framegen();
    if (!strcmp(mode, "--probe-gpu-clocks")) return probe_gpu_clocks();
    if (!strcmp(mode, "--probe-fps")) return probe_fps();
    if (!strcmp(mode, "--probe-wheel")) return probe_wheel();
    if (!strcmp(mode, "--probe-oflow")) return probe_oflow();
    if (!strcmp(mode, "--probe-fsr-fg")) return probe_fsr_fg();
    if (!strcmp(mode, "--probe-merge")) return probe_merge();
    if (!strcmp(mode, "--probe-spill")) return probe_spill();
    if (!strcmp(mode, "--probe-share")) return probe_share();
    if (!strcmp(mode, "--probe-discord")) return probe_discord();
    if (!strcmp(mode, "--probe-dsu")) return probe_dsu();
    if (!strcmp(mode, "--probe-pads")) return probe_pads();
    if (!strcmp(mode, "--probe-vkdevice")) return probe_vkdevice();

    if (!strcmp(mode, "--probe-texpre")) return probe_texpre();
    if (!strcmp(mode, "--texpre")) return vk_texpre_encode();
    if (!strcmp(mode, "--prewarm")) return vk_pipeline_prewarm_main();
    if (!strcmp(mode, "--gpu-key")) return vk_gpu_key_main();
    if (!strcmp(mode, "--boot")) { cfg.boot = 1; rt_boot(); return 0; }
    return usage(argv[0]);
}
