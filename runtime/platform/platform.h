// Platform layer: threads, time, locks, atomics, files. Runtime code calls this instead of the OS; one implementation
// per OS (win32.c, linux.c). The FP control register lives in the per-architecture fp_*.h headers, inline, because
// lifted FP code touches it on every operation.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#if defined(__x86_64__) || defined(_M_X64)
#include "fp_x86.h"
#include <immintrin.h>
#endif

// ---- threads
typedef struct PlatThread PlatThread;
typedef void (*PlatThreadFn)(void *arg);

// Starts fn(arg) on a new thread named name (shown in debuggers and profilers; may be NULL). NULL on failure.
PlatThread *plat_thread_new(PlatThreadFn fn, void *arg, const char *name);
// The same with the stack size given: stack bytes reserved for the thread (0: PLAT_STACK_DEFAULT). The default is the
// same on every OS, so a thread that fits on Windows fits elsewhere.
#define PLAT_STACK_DEFAULT (16u << 20)
PlatThread *plat_thread_new_ex(PlatThreadFn fn, void *arg, const char *name, size_t stack);
// Starts a thread nobody joins (plat_thread_new_ex + plat_thread_detach). 1 on success.
int plat_thread_spawn(PlatThreadFn fn, void *arg, const char *name, size_t stack);
void plat_thread_join(PlatThread *t);     // waits for fn to return, then frees t
// Waits at most ns for fn to return: 1 when it did (t is freed), 0 when it still runs (t stays valid).
int plat_thread_join_ns(PlatThread *t, uint64_t ns);
void plat_thread_detach(PlatThread *t);   // frees t; the thread runs on
// Restricts t (NULL: the calling thread) to the logical processors in mask (bit n = processor n of the first group).
// Returns the previous mask, 0 on failure. The mask may name processors plat_process_affinity keeps the rest of the
// process off: the calling thread right after it on Linux, at any time on Windows (CPU sets, win32.c).
uint64_t plat_thread_affinity(PlatThread *t, uint64_t mask);
uint32_t plat_cpu_count(void);            // logical processors
uint64_t plat_thread_cpu_ns(uint32_t tid);  // CPU time of the thread with id tid (plat_thread_id) so far; 0 unknown
uint64_t plat_self_cpu_ns(void);            // CPU time of the calling thread, fine-grained (diagnosis); 0 unknown
// The logical processors the process may use (bit n = processor n, the first 64), into *all, and the lowest of each
// physical core among them into *first; returns the number of physical cores, 0 when unknown.
int plat_cpu_cores(uint64_t *all, uint64_t *first);
// The processors among all on the same physical core as processor cpu (cpu itself included); 1 << cpu when unknown.
uint64_t plat_cpu_core_of(int cpu);
// The processors among those the process may use that sit on its fastest cores: a hybrid CPU's performance cores
// (Intel 12th to 14th generation, AMD Zen 5 with Zen 5c), by the highest maximum clock on Linux and the highest
// efficiency class on Windows. Every processor when they are all alike or it cannot tell; 0 when unknown.
uint64_t plat_cpu_fast(void);
// The processors of a third, slowest speed under the fast and the other cores (Intel's low-power E-cores), by the
// maximum clock; 0 with two speeds or fewer, on Windows, or when unknown.
uint64_t plat_cpu_slow(void);
// The processors among those the process may use that share their last-level (L3) cache with processor cpu, cpu
// itself included: a group of up to 4 cores on Zen to Zen 2 (CCX), a chip of 6 or 8 on a 12- or 16-core Zen 3 or later
// (CCD), every core on most others. Every processor when it cannot tell.
uint64_t plat_cpu_l3_of(int cpu);
int plat_process_affinity(uint64_t mask);   // every thread of the process to the processors in mask; 1 on success
// Called by a thread doing background work (pipeline builds, prewarming, video decoding): plat_process_affinity leaves
// it, and the threads it starts with plat_thread_new, on every processor the process had at start, so a hybrid CPU's
// efficiency cores keep that work while the frame's threads stay on the fast ones (vk_place.c vk_replay_place). Linux
// only; on Windows it does nothing, and those threads stay where plat_process_affinity puts the process.
void plat_thread_background(void);

// Interrupting a thread (kernel.c's asynchronous preemption). A thread makes its own handle; another thread stops it
// wherever it runs, reads where it is, may send it elsewhere, and lets it go on. While it is stopped the caller must not
// wait for anything the stopped thread could hold.
typedef struct PlatIntr PlatIntr;
PlatIntr *plat_intr_self(void);           // NULL on failure
void plat_intr_free(PlatIntr *t);
// Stops t and reads its instruction and stack pointers: 1 when stopped, 0 when it did not stop in time (a thread
// blocked in the OS); t then runs on untouched.
int plat_intr_stop(PlatIntr *t, uint64_t *rip, uint64_t *rsp);
// Lets a stopped t go on: at to when to is nonzero, else where it stopped. 0 when the redirection failed (t then goes
// on where it stopped).
int plat_intr_resume(PlatIntr *t, uint64_t to);

// Fibers: execution contexts with stacks of their own that threads switch between; a fiber may resume on another
// thread. Each switch keeps the callee-saved registers and the floating-point control state.
typedef struct PlatFiber PlatFiber;
PlatFiber *plat_fiber_self(void);         // the calling thread's own context as a fiber, once before its first switch
void plat_fiber_unself(void);             // the calling thread stops being a fiber (it is on its own context again)
// A fiber that runs fn(arg) on a stack of stack bytes (reserved, committed as it grows); fn never returns.
PlatFiber *plat_fiber_new(size_t stack, void (*fn)(void *arg), void *arg);
void plat_fiber_switch(PlatFiber *to);    // from the fiber the calling thread runs
void plat_fiber_free(PlatFiber *f);       // a fiber nobody runs
// Scheduling priority, Windows' seven levels: of the calling thread, or of t. On Linux a thread lowered without the
// right to raise its priority again (CAP_SYS_NICE, or an RLIMIT_NICE of 20) could never return to normal, and the
// runtime lowers threads that later take shared locks at normal priority; without that right every change is skipped
// and threads keep the normal priority. Levels above normal need the same right.
enum { PLAT_PRIO_IDLE = -15, PLAT_PRIO_LOWEST = -2, PLAT_PRIO_BELOW_NORMAL = -1, PLAT_PRIO_NORMAL = 0,
       PLAT_PRIO_ABOVE_NORMAL = 1, PLAT_PRIO_HIGHEST = 2, PLAT_PRIO_TIME_CRITICAL = 15 };
void plat_thread_priority(int prio);
void plat_thread_set_priority(PlatThread *t, int prio);
void plat_thread_set_priority_tid(uint32_t tid, int prio);   // by host thread id (plat_thread_id); a gone thread: no-op
int plat_thread_priority_get(void);       // the calling thread's level
// Real time for the calling thread, 1 when it got it: one thread at a time, one that works for less than its period and
// then sleeps (100 ms without sleeping end it). Linux only (linux.c says how); elsewhere 0 and HIGHEST is the way.
// Before the thread returns it calls plat_thread_realtime_end, for a later thread to be able to ask.
int plat_thread_realtime(void);
void plat_thread_realtime_end(void);
void plat_yield(void);                    // gives the rest of the time slice to another ready thread
static inline void plat_pause(void) {     // spin-wait hint
#if defined(__x86_64__) || defined(_M_X64)
    _mm_pause();
#elif defined(__aarch64__)
    __asm__ volatile("yield");
#endif
}
// A cheap cycle-like counter for diagnostic timings (ratios between parts of one operation): the TSC on x86-64, the
// generic timer's virtual count on AArch64 (CNTVCT_EL0, tens of MHz: coarser, the same use).
static inline uint64_t plat_cycles(void) {
#if defined(__x86_64__) || defined(_M_X64)
    return __rdtsc();
#elif defined(__aarch64__)
    uint64_t v;
    __asm__ volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(v));
    return v;
#else
    return 0;
#endif
}

// ---- time
uint64_t plat_now_ns(void);               // monotonic, high resolution, arbitrary epoch
uint64_t plat_counter(void);              // the OS's raw monotonic counter (QPC on Windows), plat_counter_hz per second
uint64_t plat_counter_hz(void);
void plat_timer_1ms(void);                // asks the OS for timed waits accurate to 1 ms or better (call before threads)
// t * num / den for a fixed num / den without a 128-bit division per call (__udivti3 took 5% of the game's running
// samples through plat_now_ns and rt_ticks): t * q + (t * f >> 64) with q = num / den and f = (num % den) * 2^64 / den.
// Monotonic in t and at most one below the exact quotient while t * (num % den) / den fits 64 bits.
typedef struct { uint64_t q, f; } PlatScale;
static inline PlatScale plat_scale(uint64_t num, uint64_t den) {
    return (PlatScale){num / den, (uint64_t)(((unsigned __int128)(num % den) << 64) / den)};
}
static inline uint64_t plat_scaled(PlatScale s, uint64_t t) {
    return t * s.q + (uint64_t)(((unsigned __int128)t * s.f) >> 64);
}
void plat_sleep_ns(uint64_t ns);          // returns no earlier than ns later; overshoot well under 1 ms
// Frame pacing against an absolute plat_now_ns deadline: high-resolution wait, then yield across the timer's wake-up
// margin. A deadline in the past returns immediately, so a stalled frame does not add another relative sleep.
void plat_sleep_until_ns(uint64_t deadline);
// Sleeps about ns on the OS's high-resolution timer without spinning: wakes up to PLAT_WAIT_LATE_NS late, never early.
void plat_wait_ns(uint64_t ns);
#ifdef _WIN32
#define PLAT_WAIT_LATE_NS 500000u   // high-resolution waitable timer
#else
#define PLAT_WAIT_LATE_NS 60000u    // clock_nanosleep with a 1 us timer slack (plat_timer_1ms), scheduler wakeup
#endif
static inline uint64_t plat_now_ms(void) { return plat_now_ns() / 1000000u; }
void plat_sleep_ms(uint32_t ms);          // coarse sleep: the scheduler's granularity, no spinning

// ---- locks and condition variables. A PlatMutex is a reader-writer lock taken exclusively (plat_mutex_lock) or
// shared (plat_mutex_lock_shared), not recursive, like Windows' SRW lock it is on Windows. Zero-initialised storage is
// a valid unlocked lock and an empty condition variable (PLAT_MUTEX_INIT / PLAT_COND_INIT spell it).
typedef struct { void *p; } PlatMutex;
typedef struct { void *p; } PlatCond;
#define PLAT_MUTEX_INIT {0}
#define PLAT_COND_INIT {0}
void plat_mutex_init(PlatMutex *m);
void plat_mutex_lock(PlatMutex *m);
void plat_mutex_lock_from(PlatMutex *m, uintptr_t ra);   // ra: the caller MKW_LOCK_PROF names (plat_rmutex_lock's)
int plat_mutex_trylock(PlatMutex *m);     // 1 when acquired
void plat_mutex_unlock(PlatMutex *m);
int plat_lock_report(int holds, char *buf, int size);   // MKW_LOCK_PROF=1: the locks waited on (holds, Linux only: kept
                                                       // while a thread slept on them) longest since the last call
uint64_t plat_lock_waited_ns(void);   // MKW_LOCK_PROF=1: this thread's lock waits so far, summed (0 off)
void plat_mutex_lock_shared(PlatMutex *m);
int plat_mutex_trylock_shared(PlatMutex *m);   // 1 when acquired
void plat_mutex_unlock_shared(PlatMutex *m);
void plat_cond_init(PlatCond *c);
void plat_cond_wait(PlatCond *c, PlatMutex *m);   // m held exclusively
int plat_cond_wait_ns(PlatCond *c, PlatMutex *m, uint64_t ns);   // 0 on timeout (spurious wakeups return 1 too)
static inline int plat_cond_wait_ms(PlatCond *c, PlatMutex *m, uint32_t ms) {
    return plat_cond_wait_ns(c, m, (uint64_t)ms * 1000000u);
}
void plat_cond_signal(PlatCond *c);
void plat_cond_broadcast(PlatCond *c);

// A mutex the thread that holds it may take again; unlocked as many times as locked. Zero-initialised is unlocked.
typedef struct { PlatMutex m; uint32_t owner, depth; } PlatRMutex;
#define PLAT_RMUTEX_INIT {PLAT_MUTEX_INIT, 0, 0}
void plat_rmutex_lock(PlatRMutex *m);
void plat_rmutex_unlock(PlatRMutex *m);
int plat_rmutex_trylock(PlatRMutex *m);   // 1 when acquired (or already held by this thread)

// One-time initialisation: the first caller runs fn(arg), every other caller waits until it returned. Zero-initialised
// (PLAT_ONCE_INIT) has not run.
typedef struct { volatile int32_t state; } PlatOnce;
#define PLAT_ONCE_INIT {0}
void plat_once(PlatOnce *o, void (*fn)(void *arg), void *arg);

// An event: set wakes its waiters; an auto-reset event lets one waiter through and clears itself, a manual-reset one
// stays set until reset.
typedef struct { PlatMutex m; PlatCond c; int set, manual; } PlatEvent;
void plat_event_init(PlatEvent *e, int manual, int initially_set);
void plat_event_set(PlatEvent *e);
void plat_event_wait(PlatEvent *e);
int plat_event_wait_ns(PlatEvent *e, uint64_t ns);   // 1 when the event was set, 0 on timeout

// ---- atomics: full barriers, explicit widths (Windows' Interlocked* operate on 32-bit LONG). The value returned is
// noted per function: new for inc/dec/add, previous for xadd/xchg/cas/or.
#define PLAT_SC __ATOMIC_SEQ_CST
static inline int32_t plat_inc32(volatile int32_t *p) { return __atomic_add_fetch(p, 1, PLAT_SC); }
static inline int32_t plat_dec32(volatile int32_t *p) { return __atomic_sub_fetch(p, 1, PLAT_SC); }
static inline int32_t plat_add32(volatile int32_t *p, int32_t v) { return __atomic_add_fetch(p, v, PLAT_SC); }
static inline int32_t plat_xadd32(volatile int32_t *p, int32_t v) { return __atomic_fetch_add(p, v, PLAT_SC); }
static inline int32_t plat_xchg32(volatile int32_t *p, int32_t v) { return __atomic_exchange_n(p, v, PLAT_SC); }
static inline int32_t plat_cas32(volatile int32_t *p, int32_t xchg, int32_t cmp) {
    __atomic_compare_exchange_n(p, &cmp, xchg, 0, PLAT_SC, PLAT_SC);
    return cmp;
}
static inline int64_t plat_inc64(volatile int64_t *p) { return __atomic_add_fetch(p, 1, PLAT_SC); }
static inline int64_t plat_dec64(volatile int64_t *p) { return __atomic_sub_fetch(p, 1, PLAT_SC); }
static inline int64_t plat_add64(volatile int64_t *p, int64_t v) { return __atomic_add_fetch(p, v, PLAT_SC); }
static inline int64_t plat_xadd64(volatile int64_t *p, int64_t v) { return __atomic_fetch_add(p, v, PLAT_SC); }
static inline int64_t plat_xchg64(volatile int64_t *p, int64_t v) { return __atomic_exchange_n(p, v, PLAT_SC); }
static inline int64_t plat_or64(volatile int64_t *p, int64_t v) { return __atomic_fetch_or(p, v, PLAT_SC); }
static inline int64_t plat_cas64(volatile int64_t *p, int64_t xchg, int64_t cmp) {
    __atomic_compare_exchange_n(p, &cmp, xchg, 0, PLAT_SC, PLAT_SC);
    return cmp;
}
static inline void *plat_xchgp(void *volatile *p, void *v) { return __atomic_exchange_n(p, v, PLAT_SC); }
static inline void *plat_casp(void *volatile *p, void *xchg, void *cmp) {
    __atomic_compare_exchange_n(p, &cmp, xchg, 0, PLAT_SC, PLAT_SC);
    return cmp;
}

// ---- virtual memory: ranges reserved at fixed addresses below 2^39, their pages committed, decommitted and protected
// at 4 KiB granularity (the guest's page). A host whose pages are larger (Linux on Apple silicon: 16 KiB) applies them
// per host page, each with the most permissive protection its guest pages ask for: see plat_page_size.
enum { PLAT_PROT_NONE, PLAT_PROT_READ, PLAT_PROT_RW };
// The host's page size: 4 KiB on x86-64 and most AArch64 kernels, 16 KiB on Apple silicon under Linux (Asahi), 64 KiB
// on some ARM servers. Larger than 4 KiB (Linux): a guest page may be more accessible than asked where it shares a host
// page with a more accessible one, and a fault covers the whole host page.
uint64_t plat_page_size(void);
// Host pages over [addr, addr + n) whose guest pages ask for different protections, so that some guest page there is
// more accessible than asked (plat_page_size); 0 with 4 KiB host pages.
uint64_t plat_mem_loose_pages(uint64_t addr, uint64_t n);
enum { PLAT_MEM_FREE = -2, PLAT_MEM_RESERVED = -1 };   // plat_mem_state besides PLAT_PROT_* for committed pages
// Reserves [addr, addr + n) inaccessible, exactly there: 0 when any of it is taken. watch: writes to its pages are
// tracked for plat_mem_written.
int plat_mem_reserve(uint64_t addr, uint64_t n, int watch);
// n bytes of read-write memory anywhere, zero, backed only as pages are first written (plat_mem_protect may seal them);
// NULL on failure. Kept until exit.
void *plat_mem_alloc(size_t n);
// The same, for large tables of which little is ever touched: on Windows reserved only and committed 64 KiB at a time on
// first touch (plat_mem_alloc commits the whole size there); on Linux plat_mem_alloc, which is lazy already.
void *plat_mem_alloc_lazy(size_t n);
int plat_mem_commit(uint64_t addr, size_t n);             // read-write pages inside a reserved range; 1 on success
int plat_mem_decommit(uint64_t addr, uint64_t n);          // contents dropped: committed again, the pages read zero
int plat_mem_protect(uint64_t addr, uint64_t n, int prot); // committed pages only; 1 on success
// Committed pages' contents dropped from RAM, their state and protection kept: they read zero when made accessible
// again (Linux, MADV_DONTNEED). 1 on success; 0 where the platform cannot (Windows, for now).
int plat_mem_drop(uint64_t addr, uint64_t n);
int plat_mem_replace_anon(uint64_t addr, uint64_t n);      // fresh read-write pages over a range (Linux); 1 on success
// A label for an anonymous range in /proc/self/smaps ("[anon:NAME]", Linux), so a memory census (tools/run/memwatch.py)
// tells the game's memory, the runtime's and the driver's apart; a no-op elsewhere or on failure.
void plat_mem_name(const void *p, size_t n, const char *name);
// Bytes of the page-aligned range [p, p+n) in RAM now (mincore, Linux); -1 where it cannot be told. For diagnostics.
int64_t plat_mem_resident(const void *p, size_t n);
// Writes n bytes at addr through the page protection (committed pages of a reservation, even inaccessible ones), as the
// kernel would; no fault reaches the hooks. 1 on success; 0 where the platform cannot (Windows).
int plat_mem_poke(uint64_t addr, const void *src, size_t n);
int plat_mem_peek(void *dst, uint64_t addr, size_t n);      // reads through the protection (Linux; Windows: memcpy)
// Memory the GPU can import as a dma-buf and that can stand in for pages of a reservation (Linux: a memfd and its
// udmabuf; vk_mem_zc.c). dmabuf goes to the importer, which owns it; map is a read-write view kept until the close.
typedef struct PlatShared { int memfd, dmabuf; uint8_t *map; uint64_t size; } PlatShared;
int plat_shared_open(uint64_t size, PlatShared *s, const char **why);   // 0: not here, why says what is missing
void plat_shared_close(PlatShared *s);   // pages still mapped by plat_mem_share keep their memory
// The committed pages [addr, addr + n) become s's at off, read-write, with every byte as s has it: the caller copied
// them in and kept writers away meanwhile. The write watch goes on over them with no page marked as written.
// 1 on success; 0: nothing changed; -1: the range is lost.
int plat_mem_share(uint64_t addr, uint64_t n, const PlatShared *s, uint64_t off);
uint8_t *plat_mem_shared_at(uint64_t addr);   // the view of the page of addr when plat_mem_share put it there, or NULL
int64_t plat_threads_cpu_ns_named(const char *name);   // CPU time of this process's threads so named; -1 unknown
// A write-fault hook that runs before the others and also gets the faulting host instruction (diagnostic write
// watches, nvn2.c MKW_GEN_WATCH); 1: handled, the write retries.
void plat_mem_watch_hook(int (*fn)(uint64_t addr, uint64_t rip));
// The page at addr: PLAT_PROT_* when committed, else PLAT_MEM_RESERVED or PLAT_MEM_FREE (not reserved by us). *end
// gets the end of the run of pages in the same state, at most limit.
int plat_mem_state(uint64_t addr, uint64_t limit, uint64_t *end);
// The pages of a watched reservation written since the last reset, up to max page addresses into pages, in address
// order; reset: those reported start over as unwritten. UINT64_MAX when writes to the range are not tracked.
uint64_t plat_mem_written(uint64_t addr, uint64_t n, uint64_t *pages, uint64_t max, int reset);
// Runs of pages in [addr, addr + n) that hold data (present or swapped out, not the shared zero page), up to max
// {start, end} pairs into runs, in address order; no write-watch state changes. UINT64_MAX where the platform cannot
// tell (Windows). The capture of runtime/gfx/cap reads only these: the rest of a reservation reads zero.
uint64_t plat_mem_populated(uint64_t addr, uint64_t n, uint64_t (*runs)[2], uint64_t max);
// A write that faulted on a read-only page at addr goes to fn first; fn returns 1 when it made the page writable and
// the write should run again, 0 to let the fault go on (to the crash handler). One hook per process. On Linux reads
// that fault on an inaccessible page go to fn too (memory.c read traps).
void plat_mem_fault_hook(int (*fn)(uint64_t addr));
// A read or a write that faulted goes to fn before anything else (Windows' lazy commit, memory.c lazy_fault; write: 1
// for a write): 1 when the page is committed now, by fn or by another thread's fault, and the access should run again.
// Not called on Linux, which commits on touch by itself.
void plat_mem_lazy_hook(int (*fn)(uint64_t addr, int write));
// The fault the hook is called for, on its thread (Linux; MKW_EARLY_READ tells reads from writes and names the code):
// a write, and the faulting instruction's address.
extern _Thread_local int plat_fault_write;
extern _Thread_local uint64_t plat_fault_pc;
extern _Thread_local uint64_t plat_fault_ret;   // the word at the stack top: a leaf function's return address
// Starts this program again with the same arguments and ends this process with the new one's exit code (Windows), or
// replaces this process with it (Linux). Environment changes made before the call are passed on.
_Noreturn void plat_reexec(void);
// The same, for a caller that goes on after the new process: on Windows it waits for it and returns its exit code; on
// Linux this process becomes it, as with plat_reexec, and nothing returns.
int plat_run_again(void);
// Starts this program again with the same arguments without waiting for it: on Windows a new process, and 0 once it
// started; on Linux this process becomes it (nothing returns). -1 when it could not start (the error is on stderr).
int plat_start_again(void);
// Waits until the process pid has ended, at most timeout_ms (Windows: plat_start_again's new process waits for the one
// that started it, which still holds the profile's lock and its GPU memory). Nothing on Linux, where nobody needs it.
void plat_wait_process(uint32_t pid, uint32_t timeout_ms);
// Before plat_reexec in a process that had the game running (Linux): the files it has open besides stdin, stdout and
// stderr close when the new program replaces it, and the calling thread is on the processors the process started
// with again (plat_process_affinity), so the start screen inherits no window, lock, socket or processor choice of
// the game's. Nothing on Windows, where the new program is a process the game's has no part in.
void plat_exec_fresh(void);

// A crash in this executable's own code (an access violation, an illegal instruction, a division by zero, a stack
// overflow) goes to fn, which reports it and must end the process. Faults in other modules (drivers) are left to their
// own handlers; on Windows one nobody handles reaches fn too, with the module's file name. The write-fault hook above
// runs first.
typedef struct {
    const char *what;          // "access violation", "illegal instruction", ...
    uint32_t code;             // the Windows exception code or the signal number
    uintptr_t rip, offset;     // the faulting instruction, and its offset in its module
    int access;                // the data access that faulted: 0 read, 1 write, 8 execute; -1 when not an access
    uint64_t addr;             // its address when access >= 0
    const char *module;        // where rip is: "mkw", "mkwgame", "no module" (offset is then rip) or, from the
                               // unhandled-exception filter, another module's file name ("nvoglv64.dll"); NULL: mkw
    uintptr_t ret;             // rip in no module: the word at rsp, the caller's return address after a wild call
    char thread[48];           // the faulting thread's name ("" when unnamed or not known here; Windows fills it)
    char host_stack[400];      // its callers as "module+0xoffset" from the fault on (Windows; "" elsewhere)
} PlatCrash;
void plat_crash_hook(void (*fn)(const PlatCrash *c));
// The newest crash Windows Error Reporting logged of the program exe_name ("mkw.exe") in the last max_age_hours, as
// "YYYY-MM-DDTHH:MM:SS UTC: exception 0x<code> in <module>+0x<offset>": what a fast fail that no handler of ours saw
// left (win32_wer.c). 0 when there is none, and always on Linux.
int plat_last_crash_record(const char *exe_name, unsigned max_age_hours, char *out, size_t cap);
// Runs fn(arg) on this thread and returns 1. If a fault of the kinds above except a stack overflow happens inside it,
// in any module, and no memory hook takes it, fn is abandoned where it faulted and this returns 0 with the fault in
// *why (module: "mkw", "mkwgame", "no module" or "plugin" for any other library): for code of a plugin's that must
// not end the game (plugin/plugin_overlay.cpp). What fn held (locks, memory) stays held; nothing of the runtime's may
// be locked inside it. Nests; the innermost one takes the fault.
int plat_guard_run(void (*fn)(void *arg), void *arg, PlatCrash *why);
// Windows: the hardware-enforced stack protection (CET shadow stacks) policy of this process into *flags
// (PROCESS_MITIGATION_USER_SHADOW_STACK_POLICY; bit 0 enabled) and 0; a Windows error code when it cannot be read;
// -1 on Linux. Logged at start: a silent 0xC0000409 exit was seen only on Windows.
int plat_shadow_stack(unsigned *flags);
int plat_mem_read(uint64_t addr, void *out, size_t n);    // copies n bytes, 0 instead of faulting on unmapped memory
int plat_mem_readable(uint64_t addr, uint64_t n);         // every page of [addr, addr + n) can be read; no fault
void *plat_aligned_alloc(size_t size, size_t align);      // free with plat_aligned_free; NULL on failure
void plat_aligned_free(void *p);

// ---- process
_Noreturn void plat_exit(int code);       // ends the process at once: other threads stop, no atexit handlers run
int plat_setenv(const char *name, const char *value);    // value NULL or "" removes it; 1 on success
uint32_t plat_process_id(void);
// CPU time of the process since it started (user and kernel), and wall time since it started, in ns; 0 when unknown.
uint64_t plat_process_cpu_ns(void);
uint64_t plat_process_uptime_ns(void);
uint64_t plat_unix_time_ns(void);         // wall clock, ns since 1970
void plat_local_time(struct tm *out);      // the wall clock now in the local time zone
// The range of the Windows CRT's localtime_s and gmtime_s (1970 to 3000), which glibc exceeds: the game's time
// service reports times outside it as invalid on both hosts.
#define PLAT_TIME_MAX 32535215999ll
int plat_localtime(int64_t unix_s, struct tm *out);   // a POSIX time in the local time zone; 0 out of range
int plat_gmtime(int64_t unix_s, struct tm *out);      // the same in UTC
long plat_tz_west(void);                  // the local zone's standard offset, seconds west of UTC (UTC-5: 18000)

// Runs this executable again with the same arguments and env_name=env_value added to its environment, for probes that
// expect the child to stop with a fatal. Its stdout and stderr go into out (NUL-terminated, the rest discarded); waits
// at most timeout_ms (0: no limit) and kills it after that. Returns the exit code, -1 when it could not start.
int plat_run_self(const char *env_name, const char *env_value, char *out, size_t cap, uint32_t timeout_ms);

// ---- local IPC: a byte stream to another program on this machine (Discord's Rich Presence). Windows: the named pipe
// \\.\pipe\<name>; elsewhere the Unix socket <name> in $XDG_RUNTIME_DIR, $TMPDIR or /tmp, or in the app/
// com.discordapp.Discord/ (Flatpak) or snap.discord/ (Snap) folder under them. One thread uses a connection at a time.
typedef struct PlatIpc PlatIpc;
PlatIpc *plat_ipc_open(const char *name);   // NULL when nobody listens; never waits for a busy server
int plat_ipc_send(PlatIpc *c, const void *data, size_t n);   // blocks until all n bytes are written; 1 on success
// What has arrived, without waiting: bytes read (at most cap), 0 when nothing is there, -1 when the connection is gone.
long plat_ipc_recv(PlatIpc *c, void *buf, size_t cap);
void plat_ipc_close(PlatIpc *c);

// ---- randomness
int plat_random(void *out, size_t n);     // cryptographically random bytes; 1 on success

// ---- files. Paths are UTF-8 with either separator; each implementation converts to what the OS wants.
int plat_file_exists(const char *path);                   // 1 for a file (not a directory)
int plat_dir_exists(const char *path);                    // 1 for a directory
// path made absolute against the working directory (not resolved further); 0 when it does not fit cap.
int plat_full_path(const char *path, char *out, size_t cap);
void plat_file_mkdir_p(const char *path);                 // creates every missing directory of path, itself included
// Whole file into a malloc'd buffer with a NUL after the last byte; NULL when missing, empty or over 1 GiB.
uint8_t *plat_file_read(const char *path, uint64_t *size);
int plat_file_write(const char *path, const void *data, size_t n);   // create or truncate; 1 when all n bytes landed
int plat_file_replace(const char *from, const char *to);  // rename, replacing to (write-through); 1 on success
// Writes path.<pid>.<tid>.tmp, flushes it to the disk and renames it over path: a crash leaves the old file or the new
// one, never a torn or zero-filled one. 1 on success.
int plat_file_write_atomic(const char *path, const void *data, size_t n);
// Deletes the path.<pid>.<tid>.tmp files plat_file_write_atomic left behind in processes that are gone (killed while
// writing: 410 MB of pipeline caches in build/ on 06/11/2026). Returns how many.
int plat_file_atomic_cleanup(const char *path);
int plat_process_alive(uint32_t pid);                     // 1 while a process with that id exists
int plat_file_sync(FILE *f);                              // fflush, then the file's data to the disk; 1 on success
// fseek and ftell with 64-bit offsets (a long is 32 bits on Windows).
#ifdef _WIN32
static inline int plat_fseek64(FILE *f, int64_t off, int whence) { return _fseeki64(f, off, whence); }
static inline int64_t plat_ftell64(FILE *f) { return _ftelli64(f); }
#else
static inline int plat_fseek64(FILE *f, int64_t off, int whence) { return fseeko(f, (off_t)off, whence); }
static inline int64_t plat_ftell64(FILE *f) { return (int64_t)ftello(f); }
#endif
void plat_file_delete(const char *path);
int64_t plat_file_size(const char *path);                 // bytes of a file, -1 when missing or unreadable
// Last write time of a file or a directory in the OS's units (as PlatFileId.write_time), only to compare two paths of
// one volume; 0 when missing. A directory's moves when an entry in it is created, renamed or removed.
uint64_t plat_path_write_time(const char *path);
int plat_file_set_readonly(const char *path, int on);     // sets or clears the read-only attribute; 1 on success
// An exclusive lock on path (created if missing), held until the process ends: 1 taken, 0 when another process holds
// it, -1 when the file cannot be opened. The OS drops it when the process dies, however it dies.
int plat_file_lock(const char *path);
// A file that only grows and other processes may read meanwhile: each write lands whole at its end, from any thread,
// and reaches the file even if the process dies right after (no user-space buffer, no flush to the disk).
typedef struct PlatAppend PlatAppend;
PlatAppend *plat_append_open(const char *path);           // creates or truncates path; NULL on failure
int plat_append_write(PlatAppend *f, const void *data, size_t n);   // 1 when all n bytes landed
void plat_append_close(PlatAppend *f);                    // another process may open the file for writing again
// Calls cb(name, ctx) for each file in dir whose name ends in ext (".in"); name has no directory part. cb returns 0 to
// stop. Returns 0 when dir cannot be listed.
int plat_file_list(const char *dir, const char *ext, int (*cb)(const char *name, void *ctx), void *ctx);
// Open files for positional reads: any thread, in parallel on one handle, no file pointer.
typedef struct PlatFile PlatFile;
PlatFile *plat_file_open(const char *path);               // read-only; NULL when missing or unreadable
// The same without the OS's file cache (reads go to the disk into the buffer): offsets, sizes and buffers aligned to
// the sector size.
PlatFile *plat_file_open_unbuffered(const char *path);
void plat_file_close(PlatFile *f);
// Bytes read at off (0 at or past the end of the file), -1 on an I/O error, -2 when the OS refused to write into buf
// (a read-only page).
int64_t plat_file_pread(PlatFile *f, void *buf, uint32_t n, uint64_t off);
// A read-write file of the runtime's own in dir, gone when the process ends however it ends (Linux: never linked);
// NULL where the platform cannot (Windows, for now). For pages taken out of RAM (core/memory/memory_spill.c).
PlatFile *plat_file_scratch(const char *dir);
int64_t plat_file_fs_free(PlatFile *f);   // bytes free to an unprivileged writer on f's volume, -1 unknown
// What changes when the file is replaced or written: its volume, file id, size, last write and creation (on Linux,
// status change) times in the OS's units. 0 on failure.
typedef struct { uint64_t volume, file_id, size, write_time, create_time; } PlatFileId;
int plat_file_id(PlatFile *f, PlatFileId *out);
const void *plat_file_map(PlatFile *f);                   // a read-only view of the whole file, kept until exit; NULL

// ---- the host file system under the game's save data (fs_host.c). Calls that can fail return PLAT_FS_OK (0) or the
// reason; other processes may open the same files meanwhile.
enum { PLAT_FS_OK, PLAT_FS_NOT_FOUND, PLAT_FS_EXISTS, PLAT_FS_NOT_EMPTY, PLAT_FS_BUSY, PLAT_FS_ERROR };
enum { PLAT_FS_MISSING = -1, PLAT_FS_FILE, PLAT_FS_DIR, PLAT_FS_LINK };   // plat_fs_kind; LINK: a symbolic link or
                                                                         // reparse point, never followed
int plat_fs_kind(const char *path);
int plat_fs_mkdir(const char *path);                      // PLAT_FS_EXISTS when something is there
int plat_fs_os_error(void);   // the OS error code (GetLastError, errno) of this thread's last failed plat_fs_* call
int plat_fs_rmdir(const char *path);                      // an empty directory (a read-only one too), or a link to one
int plat_fs_unlink(const char *path);                     // a file or a link; a read-only one too
// Renames a file or directory; never replaces (PLAT_FS_EXISTS). durable: the change is on the disk at return.
int plat_fs_rename(const char *from, const char *to, int durable);
int plat_fs_link(const char *existing, const char *path); // a hard link
int plat_fs_links(const char *path);                      // the file's hard link count, 0 when unknown
void plat_fs_sync_dir(const char *path);                  // a directory's entries to the disk, as far as the FS allows
// Why dir could not be renamed, for the log: into out "no permission to rename it" when this process may not delete
// it, else the programs holding a file under it ("explorer.exe 1234, ..."), else an empty string. Windows refuses to
// rename a directory with any file open under it; elsewhere out is always empty.
void plat_fs_busy_reason(const char *dir, char *out, size_t cap);
// cb(name, kind, size, ctx) for each entry of dir but "." and ".."; cb returns 0 to stop. The listing's error.
int plat_fs_list(const char *dir, int (*cb)(const char *name, int kind, uint64_t size, void *ctx), void *ctx);
// An existing file for reading and, with write, writing; *err (may be NULL) gets the reason on failure.
PlatFile *plat_fs_open(const char *path, int write, int *err);
PlatFile *plat_fs_create(const char *path, int *err);     // a new file for writing; PLAT_FS_EXISTS when there
int64_t plat_file_pwrite(PlatFile *f, const void *buf, uint32_t n, uint64_t off);   // bytes written, -1 on error
int plat_file_set_size(PlatFile *f, uint64_t size);       // PLAT_FS_*
int plat_file_fsync(PlatFile *f);                         // the file's data to the disk; 1 on success
// ---- the native UI's file explorer (ui/pages/explorer/explorer_fs.cpp): a folder's entries with what a list shows, and the
// drives, cards and mounts of the machine.
typedef struct {
    const char *name;   // no directory part; valid during the call
    int dir;            // a folder, or a link to one (it opens)
    int link;           // a symbolic link, a junction or another reparse point
    int hidden;         // Windows' hidden or system attribute, or a name that starts with a dot
    uint64_t size;      // a file's bytes
    int64_t mtime;      // the last write, seconds since 1970 UTC; 0 when unknown
} PlatDirEntry;
enum { PLAT_DIR_OK, PLAT_DIR_MISSING, PLAT_DIR_DENIED, PLAT_DIR_ERROR };
// cb(entry, ctx) for each entry of dir but "." and ".."; cb returns 0 to stop. PLAT_DIR_*: why dir cannot be listed.
int plat_dir_list(const char *dir, int (*cb)(const PlatDirEntry *e, void *ctx), void *ctx);
enum { PLAT_VOL_FIXED, PLAT_VOL_REMOVABLE, PLAT_VOL_NETWORK, PLAT_VOL_MOUNT, PLAT_VOL_ROOT };
typedef struct {
    char root[1024];            // "D:\", "/run/media/deck/SD512", "/" (PLAT_PATH_MAX)
    char label[128];            // the volume's or the card's name; "" when it has none
    int kind;                   // PLAT_VOL_*
    int64_t free_bytes;         // -1 when not asked (a network drive) or unknown
} PlatVolume;
// The drives (Windows: each letter but an empty card reader or disc drive) or the cards, USB drives and mounts
// (Linux: /run/media/<user>/*, /run/media/*, /media/<user>/*, /media/*, /mnt/*, then /), at most cap. Their count.
int plat_volumes(PlatVolume *out, int cap);
int plat_temp_dir(char *out, size_t cap);                 // the user's temporary directory, no trailing separator
int plat_exe_path(char *out, size_t cap);                 // path of the running executable; 0 on failure
uintptr_t plat_exe_base(void);                            // where the executable is loaded
// The module (executable or library) holding code address addr: its file name without directories into name, its load
// address into *base. 0 when none.
int plat_module_of(uintptr_t addr, char *name, size_t cap, uintptr_t *base);
#define PLAT_PATH_MAX 1024   // path buffers of the runtime
// The last directory separator in path ('/' or '\\'), NULL when there is none.
static inline char *plat_last_sep(const char *path) {
    char *last = NULL;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') last = (char *)p;
    return last;
}
// Environment variable as UTF-8 into out; its length, or 0 when unset, empty or too long for cap.
size_t plat_getenv(const char *name, char *out, size_t cap);
// The user's UI language as a BCP-47 tag ("ru-RU", "en-US"); "" when the system gives none. Valid for the process.
const char *plat_ui_language(void);
// The user's regional format (locale) as a BCP-47 tag; "" when the system gives none. Valid for the process.
const char *plat_user_locale(void);
uint32_t plat_thread_id(void);                            // id of the calling thread, for unique file names
// The host's time zone as an IANA name ("Europe/Madrid") into out; 0 when the system gives none.
int plat_time_zone(char *out, size_t cap);
// A system font file with the glyphs of a language ("ja", "ko", "zh-Hans", "zh-Hant", "th"): the menu shows each
// language's name in its own script. Copies the UTF-8 path into out; 0 when the system has none.
int plat_font_path(const char *lang, char *out, size_t cap);
// The operating system and its build ("Windows 10.0.28000") into out; 0 when unknown.
int plat_os_version(char *out, size_t cap);
// The file the process's stderr (the log) goes to, as a UTF-8 path; 0 when stderr is not a file (a console, a pipe).
int plat_stderr_path(char *out, size_t cap);

// ---- desktop: the in-game menu's "Copy system info" and "Open log folder"
int plat_clipboard_set(const char *utf8);                 // replaces the clipboard's text; 1 on success
// Shows the folder in the system's file manager (Explorer; on Linux the desktop's, through xdg-open, started with an
// environment without the AppImage's own: its libraries would break the desktop's programs). 1 on success.
int plat_open_folder(const char *path);
// Hands an address (http:, https:, steam:; the caller checked what it is made of) to the system's handler for it, the
// browser as a rule, without waiting for it. 1 when the system took it; whether a window then opened is not known.
int plat_open_url(const char *url);
// A desktop shortcut named name that starts exe with dir as its working directory, each system in its own way: a .lnk
// made by the shell's IShellLink on Windows; a .desktop entry on the XDG desktop folder on Linux, executable and marked
// trusted so KDE and GNOME start it without asking, with a copy in ~/.local/share/applications for the menu. Writes the
// shortcut's path to out. 1 on success.
int plat_desktop_shortcut(const char *name, const char *exe, const char *dir, char *out, size_t cap);
// Makes exe the user's handler of scheme: URLs (GameBanana's 1-Click), run as `exe arg URL`; only rewritten when it
// differs. 1 when registered.
int plat_url_scheme(const char *scheme, const char *label, const char *exe, const char *arg);

// ---- dynamic libraries: a library some machines lack (a GPU vendor's), loaded at run time. A bare name is searched
// in the system directories only. NULL when missing.
void *plat_lib_open(const char *name);
void *plat_lib_sym(void *lib, const char *name);

// ---- power profile: the system's power profile ("performance", "power-saver") held while the process runs, released
// when it ends (Linux: power-profiles-daemon's HoldProfile, linux_power.c). 1 when held; why gets the daemon and its
// cookie, or the reason it could not. Windows: 0 (the process opts out of power throttling instead, win32.c).
int plat_power_hold(const char *profile, const char *reason, const char *app, char *why, size_t n);
void plat_power_release(void);

// ---- machine load for the performance overlay (perfmon.c's sampling thread; each call can take milliseconds). A number
// the system does not give is -1.
typedef struct PlatLoad PlatLoad;
// Opens the counters: CPU times, the thermal zones, and the GPU engine and memory counters of the adapter whose LUID is
// gpu_luid (8 bytes, Vulkan's deviceLUID; NULL: the busiest adapter). Never NULL.
PlatLoad *plat_load_open(const uint8_t *gpu_luid);
void plat_load_close(PlatLoad *l);
// Since the previous call on l (the first call gives -1): CPU use of the machine and of this process, percent of all
// logical processors, and the hottest ACPI thermal zone in degrees Celsius.
void plat_cpu_load(PlatLoad *l, float *total_pct, float *proc_pct, float *temp_c);
// Since the previous call on l: the busiest GPU engine type in percent (as Task Manager shows it), and the adapter's
// dedicated memory in use in MB. Any GPU vendor.
void plat_gpu_load(PlatLoad *l, float *load_pct, float *vram_used_mb);
// The GPU's own memory in MiB (an integrated GPU's carve-out, set in the firmware: memory the system does not count as
// its RAM), for the adapter with Vulkan's vendor and device ids (Linux: amdgpu's mem_info_vram_total) or deviceLUID
// (Windows: DXGI's DedicatedVideoMemory). 0 when unknown.
uint64_t plat_gpu_vram_mib(uint32_t vendor, uint32_t device, const uint8_t *luid);
// Dedicated video memory this process uses as the OS counts it, in MiB (Windows: DXGI QueryVideoMemoryInfo, local
// segment, for the adapter plat_gpu_vram_mib saw); 0 when unknown (Linux).
uint64_t plat_gpu_process_vram_mib(void);
// Physical memory in MB: in use and installed on the machine, and this process's working set.
void plat_mem_info(float *used_mb, float *total_mb, float *proc_mb);
// This process's memory in bytes: resident (the working set) and private (Windows: committed private bytes; Linux: the
// resident anonymous pages). 0 when unknown.
void plat_process_memory(uint64_t *resident, uint64_t *private_bytes);
// The system's commit charge and limit in MiB (Windows: RAM plus page files, past which every commit fails even with
// RAM free; #467, ~20 GB and no page file: "memory: commit ... failed" with 9 GB private. Linux: Committed_AS and
// CommitLimit, enforced only in strict overcommit). 0 when unknown.
void plat_commit_info(uint64_t *used_mib, uint64_t *limit_mib);
// Hands the C heap's free pages back to the system after a large release of small blocks.
void plat_heap_trim(void);
// The C heap in bytes: in use, free inside it, and what it has mapped (all arenas; Windows: every process heap).
void plat_heap_stats(uint64_t *in_use, uint64_t *free_bytes, uint64_t *mapped);
// One line on the process's committed private memory by allocation and what grew since the last call (MKW_PRIV_LOG;
// Windows, win32_census.c); its length, 0 when there is no census (Linux).
size_t plat_private_census(char *out, size_t cap);

