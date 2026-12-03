// Windows implementation of platform.h, virtual memory and the write watch (the parts: win32_int.h).
#include <io.h>
#include <stdio.h>
#include <windows.h>
#include <bcrypt.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <timeapi.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#include "platform.h"

#include "win32_int.h"
#include "plat_jmp.h"

// ---- virtual memory: VirtualAlloc reservations, MEM_WRITE_WATCH for the watched ones.

int plat_mem_reserve(uint64_t addr, uint64_t n, int watch) {
    void *p = VirtualAlloc((void *)(uintptr_t)addr, n, MEM_RESERVE | (watch ? MEM_WRITE_WATCH : 0), PAGE_NOACCESS);
    if (p && p != (void *)(uintptr_t)addr) {
        VirtualFree(p, 0, MEM_RELEASE);
        p = NULL;
    }
    return p != NULL;
}

void *plat_mem_alloc(size_t n) { return VirtualAlloc(NULL, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }

// plat_mem_alloc_lazy: reserved only, each 64 KiB committed (zero) by fault_veh at its first touch, as Linux backs an
// anonymous mapping. MKW_EARLY_READ's per-guest-page tables span the guest's 512 GiB of address space (about 6 GiB in
// all) and a few MiB of them are ever touched: committed whole, they would take that much of RAM plus the page file
// (a 16 GB machine with the game at ~13 GB private bytes has no room for it).
#define LZ_MAX 32
#define LZ_CHUNK 0x10000ull
static struct { volatile uintptr_t lo, hi; } lz[LZ_MAX];   // hi set last: a slot with hi 0 is not ready
static volatile LONG nlz;

void *plat_mem_alloc_lazy(size_t n) {
    LONG i = InterlockedIncrement(&nlz) - 1;
    if (i >= LZ_MAX) return NULL;
    void *p = VirtualAlloc(NULL, n, MEM_RESERVE, PAGE_READWRITE);
    if (!p) return NULL;
    lz[i].lo = (uintptr_t)p;
    MemoryBarrier();
    lz[i].hi = (uintptr_t)p + ((n + 0xfff) & ~(size_t)0xfff);
    return p;
}

void rt_fatal(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));   // cpu/dispatch.c

// fault_veh: a fault in a lazy allocation commits its 64 KiB (the reservation is 64 KiB aligned, its end page aligned).
// A commit that fails (out of commit: RAM plus page file) stops the run with the address and the table in the log;
// returning would retry the same fault forever or, past the handler, crash with no word of why.
static int lazy_table_fault(uintptr_t a) {
    for (int i = 0; i < LZ_MAX; i++) {
        uintptr_t hi = lz[i].hi, lo = lz[i].lo;
        if (!hi || a < lo || a >= hi) continue;
        uintptr_t c = lo + ((a - lo) & ~(LZ_CHUNK - 1)), e = c + LZ_CHUNK < hi ? c + LZ_CHUNK : hi;
        if (VirtualAlloc((void *)c, e - c, MEM_COMMIT, PAGE_READWRITE)) return 1;
        rt_fatal("platform: lazy table %d (%#llx+%#llx): commit of %#llx+%#llx for an access at %#llx failed (error %lu)",
                 i, (unsigned long long)lo, (unsigned long long)(hi - lo), (unsigned long long)c,
                 (unsigned long long)(e - c), (unsigned long long)a, GetLastError());
    }
    return 0;
}

int plat_mem_commit(uint64_t addr, size_t n) {
    return VirtualAlloc((void *)(uintptr_t)addr, n, MEM_COMMIT, PAGE_READWRITE) != NULL;
}

// Decommitted pages come back zeroed when committed again.
int plat_mem_decommit(uint64_t addr, uint64_t n) { return VirtualFree((void *)(uintptr_t)addr, n, MEM_DECOMMIT) != 0; }

int plat_mem_protect(uint64_t addr, uint64_t n, int prot) {
    DWORD old;
    DWORD p = prot == PLAT_PROT_RW ? PAGE_READWRITE : prot == PLAT_PROT_READ ? PAGE_READONLY : PAGE_NOACCESS;
    return VirtualProtect((void *)(uintptr_t)addr, n, p, &old) != 0;
}

uint64_t plat_page_size(void) { return 4096; }   // every Windows the runtime builds for (x64, ARM64) has 4 KiB pages
uint64_t plat_mem_loose_pages(uint64_t addr, uint64_t n) { return (void)addr, (void)n, 0; }

int plat_mem_drop(uint64_t addr, uint64_t n) { return (void)addr, (void)n, 0; }   // memory_spill.c: Linux only for now
int plat_mem_poke(uint64_t addr, const void *src, size_t n) { return (void)addr, (void)src, (void)n, 0; }
int plat_shared_open(uint64_t size, PlatShared *s, const char **why) { return (void)size, (void)s, *why = "not on Windows", 0; }
void plat_shared_close(PlatShared *s) { (void)s; }
int plat_mem_share(uint64_t addr, uint64_t n, const PlatShared *s, uint64_t off) { return (void)addr, (void)n, (void)s, (void)off, 0; }
uint8_t *plat_mem_shared_at(uint64_t addr) { return (void)addr, NULL; }
int plat_mem_peek(void *dst, uint64_t addr, size_t n) { return memcpy(dst, (const void *)(uintptr_t)addr, n), 1; }   // no read traps here

int plat_mem_state(uint64_t addr, uint64_t limit, uint64_t *end) {
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((void *)(uintptr_t)addr, &mbi, sizeof mbi)) {
        *end = limit;
        return PLAT_MEM_FREE;
    }
    uint64_t e = (uint64_t)(uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    *end = e < limit ? e : limit;
    if (mbi.State == MEM_RESERVE) return PLAT_MEM_RESERVED;
    if (mbi.State != MEM_COMMIT) return PLAT_MEM_FREE;
    DWORD p = mbi.Protect & 0xff;
    return p == PAGE_READWRITE ? PLAT_PROT_RW : p == PAGE_READONLY ? PLAT_PROT_READ : PLAT_PROT_NONE;
}

// Adapted from LAS Recomp runtime/platform/windows.c:40-63 @ da35b83 (MIT, Copyright (c) 2026 Peiikai): GetWriteWatch
// with the reset flag.
// The committed, readable runs of [addr, addr + n): Linux lists the pages that hold data (PAGEMAP_SCAN), Windows has
// no such query, but the guest's memory is committed when first touched (plat_mem_lazy_hook), so a committed page is
// one the game or the runtime used. A committed page never written reads as zeros, as a Linux page never touched. It
// lets the frame capture (gfx/cap) run on Windows.
uint64_t plat_mem_populated(uint64_t addr, uint64_t n, uint64_t (*runs)[2], uint64_t max) {
    uint64_t got = 0;
    for (uint64_t at = addr, end = addr + n; at < end && got < max;) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((void *)(uintptr_t)at, &mbi, sizeof mbi)) return UINT64_MAX;
        uint64_t next = (uint64_t)(uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (next > end) next = end;
        DWORD p = mbi.Protect & 0xff;
        if (mbi.State == MEM_COMMIT && !(mbi.Protect & PAGE_GUARD) && (p == PAGE_READWRITE || p == PAGE_READONLY)) {
            if (got && runs[got - 1][1] == at) runs[got - 1][1] = next;
            else runs[got][0] = at, runs[got][1] = next, got++;
        }
        at = next;
    }
    return got;
}

uint64_t plat_mem_written(uint64_t addr, uint64_t n, uint64_t *pages, uint64_t max, int reset) {
    if (!max || !n) return 0;
    ULONG_PTR got = (ULONG_PTR)max;
    DWORD gran;
    _Static_assert(sizeof(PVOID) == sizeof(uint64_t), "page addresses are written straight into a uint64_t array");
    if (GetWriteWatch(reset ? WRITE_WATCH_FLAG_RESET : 0, (void *)(uintptr_t)addr, (SIZE_T)n, (PVOID *)pages, &got,
                      &gran))
        return UINT64_MAX;
    return got;
}

static int (*fault_hook)(uint64_t addr);
static int (*lazy_hook)(uint64_t addr, int write);   // plat_mem_lazy_hook: reads too
static int (*watch_fn)(uint64_t addr, uint64_t rip);   // plat_mem_watch_hook: write watches set for diagnostics

// A lazy table's first touch commits it; a guest page's goes to the lazy hook. Then a write access violation
// (ExceptionInformation[0] == 1) goes to the watch hook, and a read or a write to the fault hook, with plat_fault_write,
// plat_fault_pc and plat_fault_ret set as Linux's SIGSEGV handler sets them: MKW_EARLY_READ's watches (memory.c,
// trapped 2) are no-access pages whose first read waits for the GPU work that writes them. Read traps that fill a page
// (trapped 1) stay off here: plat_mem_poke cannot write through a protection. Registered first, before the crash handler.
static LONG CALLBACK fault_veh(EXCEPTION_POINTERS *ep) {
    const EXCEPTION_RECORD *er = ep->ExceptionRecord;
    if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er->NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
    uint64_t addr = (uint64_t)er->ExceptionInformation[1];
    ULONG_PTR kind = er->ExceptionInformation[0];   // 0 read, 1 write, 8 execute
    if (kind > 1) return EXCEPTION_CONTINUE_SEARCH;
    if (lazy_table_fault((uintptr_t)addr)) return EXCEPTION_CONTINUE_EXECUTION;
    if (lazy_hook && lazy_hook(addr, kind == 1)) return EXCEPTION_CONTINUE_EXECUTION;
    if (kind == 1 && watch_fn && watch_fn(addr, (uint64_t)ep->ContextRecord->Rip)) return EXCEPTION_CONTINUE_EXECUTION;
    if (!fault_hook) return EXCEPTION_CONTINUE_SEARCH;
    int w = plat_fault_write;
    uint64_t pc = plat_fault_pc, ret = plat_fault_ret;   // a fault inside the hook (a nested one) keeps the outer's
    plat_fault_write = kind == 1;
    plat_fault_pc = (uint64_t)ep->ContextRecord->Rip;
    plat_fault_ret = *(const uint64_t *)(uintptr_t)ep->ContextRecord->Rsp;   // the stack top is always mapped
    int ok = fault_hook(addr);
    plat_fault_write = w, plat_fault_pc = pc, plat_fault_ret = ret;
    return ok ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

static void fault_install(void) {
    static volatile LONG done;
    if (!InterlockedExchange(&done, 1)) AddVectoredExceptionHandler(1, fault_veh);
}

_Thread_local int plat_fault_write;   // platform.h: set by fault_veh around the fault hook
_Thread_local uint64_t plat_fault_pc, plat_fault_ret;

void plat_mem_lazy_hook(int (*fn)(uint64_t addr, int write)) {
    lazy_hook = fn;
    fault_install();
}

void plat_mem_fault_hook(int (*fn)(uint64_t addr)) {
    fault_hook = fn;
    fault_install();
}

void plat_mem_watch_hook(int (*fn)(uint64_t addr, uint64_t rip)) {
    watch_fn = fn;
    fault_install();
}

static void (*crash_fn)(const PlatCrash *c);

static const char *crash_reason(DWORD code) {
    return code == EXCEPTION_ACCESS_VIOLATION ? "access violation"
         : code == EXCEPTION_ILLEGAL_INSTRUCTION ? "illegal instruction"
         : code == EXCEPTION_INT_DIVIDE_BY_ZERO ? "integer division by zero"
         : code == EXCEPTION_PRIV_INSTRUCTION ? "privileged instruction"
         : code == EXCEPTION_STACK_OVERFLOW ? "stack overflow"
         : code == EXCEPTION_IN_PAGE_ERROR ? "in-page error" : NULL;
}

// "file+0xoffset" of a code address, or "0x..." outside every module
static void describe_pc(uintptr_t pc, char *out, size_t cap) {
    HMODULE at = NULL;
    char path[MAX_PATH] = "";
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)pc, &at) || !GetModuleFileNameA(at, path, sizeof path)) {
        snprintf(out, cap, "%#llx", (unsigned long long)pc);
        return;
    }
    const char *name = path;
    for (const char *p = path; *p; p++)
        if (*p == '\\' || *p == '/') name = p + 1;
    snprintf(out, cap, "%s+%#llx", name, (unsigned long long)(pc - (uintptr_t)at));
}

// The faulting thread's callers, unwound from a copy of the fault's context with the modules' .pdata (as prof_win.c),
// for a fault outside the guest's code: "not on a guest thread" alone named no caller (#1019, a memcpy in ucrtbase.dll
// reading a guest address unmapped under it).
static void host_stack(const CONTEXT *ctx, char *out, size_t cap) {
    CONTEXT c = *ctx;
    size_t at = 0;
    out[0] = 0;
    for (int d = 0; d < 12 && c.Rip && at + 48 < cap; d++) {
        char one[160];
        describe_pc((uintptr_t)c.Rip, one, sizeof one);
        at += (size_t)snprintf(out + at, cap - at, "%s%s", d ? " <- " : "", one);
        DWORD64 base;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
        if (f) {
            void *hd;
            DWORD64 est;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &hd, &est, NULL);
        } else {   // a leaf function: the return address is on top
            if (!c.Rsp || (c.Rsp & 7) || !plat_mem_readable(c.Rsp, 8)) break;
            c.Rip = *(DWORD64 *)c.Rsp;
            c.Rsp += 8;
        }
        if (c.Rsp & 7 || !plat_mem_readable(c.Rsp, 8)) break;
    }
}

static void fill_crash(PlatCrash *c, const char *what, const EXCEPTION_POINTERS *ep, const char *mod, uintptr_t base,
                       int in_module) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    uintptr_t rip = (uintptr_t)ep->ContextRecord->Rip;
    *c = (PlatCrash){what, (uint32_t)code, rip, in_module ? rip - base : rip, -1, 0, mod, 0, "", ""};
    PWSTR name = NULL;
    if (SUCCEEDED(GetThreadDescription(GetCurrentThread(), &name)) && name) {
        WideCharToMultiByte(CP_UTF8, 0, name, -1, c->thread, (int)sizeof c->thread, NULL, NULL);
        LocalFree(name);
    }
    if (code != EXCEPTION_STACK_OVERFLOW) host_stack(ep->ContextRecord, c->host_stack, sizeof c->host_stack);
    uintptr_t sp = (uintptr_t)ep->ContextRecord->Rsp;   // a wild call left its return address there
    if (!in_module && sp && !(sp & 7) && plat_mem_readable(sp, 8)) c->ret = *(const uintptr_t *)sp;
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
        c->access = (int)ep->ExceptionRecord->ExceptionInformation[0],
        c->addr = ep->ExceptionRecord->ExceptionInformation[1];
}

// plat_guard_run: the thread's innermost guard and the fault it took. The handler below leaves the exception's
// dispatch with plat_longjmp, our own (plat_jmp.h): it restores the registers the guard saved and pops the CET shadow
// stack itself, where a changed context handed back to the system is refused on machines that check it (the fast fail
// 0xD of #751). The vectored handlers' list is not locked while a handler runs, so nothing stays held.
static _Thread_local PlatJmpBuf *guard_jb;
static _Thread_local PlatCrash guard_why;

int plat_guard_run(void (*fn)(void *arg), void *arg, PlatCrash *why) {
    PlatJmp jb;
    PlatJmpBuf *outer = guard_jb;
    if (plat_setjmp(jb)) {
        guard_jb = outer;
        if (why) *why = guard_why;
        return 0;
    }
    guard_jb = jb;
    fn(arg);
    guard_jb = outer;
    return 1;
}

static LONG CALLBACK crash_veh(EXCEPTION_POINTERS *ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    const char *what = crash_reason(code);
    if (!what) return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t rip = (uintptr_t)ep->ContextRecord->Rip;
    // Ours: mkw.exe, the game code library (mkwgame.dll), or no module at all (a jump to a wild address). Faults in
    // other modules (drivers) are left to the handler that expects them.
    HMODULE at = NULL, exe = GetModuleHandleW(NULL), game = GetModuleHandleW(L"mkwgame.dll");
    int in_module = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       (LPCWSTR)rip, &at);
    int ours = !in_module || at == exe || (game && at == game);
    PlatJmpBuf *guard = code == EXCEPTION_STACK_OVERFLOW ? NULL : guard_jb;   // (its guard page is gone: not resumed)
    if (!ours && !guard) return EXCEPTION_CONTINUE_SEARCH;
    MODULEINFO mi = {0};
    if (in_module) GetModuleInformation(GetCurrentProcess(), at, &mi, sizeof mi);
    PlatCrash c;
    fill_crash(&c, what, ep, !in_module ? "no module" : at == exe ? "mkw" : ours ? "mkwgame" : "plugin",
               (uintptr_t)mi.lpBaseOfDll, in_module);
    if (guard) {   // inside plat_guard_run: the guarded call ends here, the process goes on
        guard_why = c;
        guard_jb = NULL;
        plat_longjmp(guard, 1);
    }
    crash_fn(&c);
    return EXCEPTION_CONTINUE_SEARCH;
}

// What the handler above leaves to others and nobody handles (a fault in the Vulkan driver, a layer or an overlay; a
// C++ exception out of one) ends the process here, after every frame-based handler said no: the module's file name
// and the offset go to mkw.log instead of the log ending without a line. From MKW-THWOMP (c4abd89c, win32_mem.c
// unhandled_crash_filter; MIT, a fork of this repository).
static LONG WINAPI unhandled_crash_filter(EXCEPTION_POINTERS *ep) {
    if (!crash_fn || !ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    const char *what = crash_reason(ep->ExceptionRecord->ExceptionCode);
    if (!what) what = "unhandled exception";
    uintptr_t rip = (uintptr_t)ep->ContextRecord->Rip;
    HMODULE at = NULL;
    int in_module = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       (LPCWSTR)rip, &at);
    static char mod_name[128];   // static: crash_fn does not return
    const char *mod = "no module";
    MODULEINFO mi = {0};
    if (in_module) {
        GetModuleInformation(GetCurrentProcess(), at, &mi, sizeof mi);
        char path[MAX_PATH] = "";
        DWORD len = GetModuleFileNameA(at, path, sizeof path);
        const char *base = path;
        for (DWORD i = 0; i < len; i++)
            if (path[i] == '\\' || path[i] == '/') base = path + i + 1;
        snprintf(mod_name, sizeof mod_name, "%s", *base ? base : "unknown");
        mod = mod_name;
    }
    PlatCrash c;
    fill_crash(&c, what, ep, mod, (uintptr_t)mi.lpBaseOfDll, in_module);
    crash_fn(&c);
    return EXCEPTION_EXECUTE_HANDLER;
}

// The C runtime's check of a call's arguments (a time out of localtime_s's range, a null stream...) ends the process
// with 0xC0000409 and no exception the handler above sees: #310 died in ucrtbase.dll with an empty log while warming
// up. Reported as a crash instead, at the first frame of ours on the stack (a release CRT passes no expression or
// file), with the guest's frames.
static void crt_invalid_parameter(const wchar_t *expr, const wchar_t *fn, const wchar_t *file, unsigned line,
                                  uintptr_t reserved) {
    (void)expr, (void)fn, (void)file, (void)line, (void)reserved;
    void *frames[32];
    USHORT n = RtlCaptureStackBackTrace(1, 32, frames, NULL);
    HMODULE exe = GetModuleHandleW(NULL), game = GetModuleHandleW(L"mkwgame.dll"), at = NULL;
    PlatCrash c = {"C runtime invalid parameter", 0xC0000409u, 0, 0, -1, 0, "mkw", 0};
    for (USHORT i = 0; i < n && !c.rip; i++) {
        uintptr_t pc = (uintptr_t)frames[i];
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCWSTR)pc, &at) || (at != exe && at != game))
            continue;
        MODULEINFO mi = {0};
        GetModuleInformation(GetCurrentProcess(), at, &mi, sizeof mi);
        c.rip = pc, c.offset = pc - (uintptr_t)mi.lpBaseOfDll, c.module = at == exe ? "mkw" : "mkwgame";
    }
    crash_fn(&c);
}

void plat_crash_hook(void (*fn)(const PlatCrash *c)) {
    crash_fn = fn;
    AddVectoredExceptionHandler(0, crash_veh);
    SetUnhandledExceptionFilter(unhandled_crash_filter);
    _set_invalid_parameter_handler(crt_invalid_parameter);
}

// Exit 0xC0000409 with data 0xD (FAST_FAIL_INVALID_SET_OF_CONTEXT) after "fs mount save" on several Windows machines
// leaves no FATAL line (a fast fail skips every handler). Whether hardware stack protection is on for this process
// (ProcessUserShadowStackPolicy: enabled, strict mode, SetContext IP validation) goes in the log so a report says it.
// v0.1.17 asked class 19 (ProcessSEHOPPolicy is 18, the shadow stack's is 15) with 8 bytes, failed and logged nothing.
int plat_shadow_stack(unsigned *flags) {
    typedef BOOL(WINAPI * GetPol)(HANDLE, PROCESS_MITIGATION_POLICY, PVOID, SIZE_T);
    GetPol get = (GetPol)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetProcessMitigationPolicy");
    if (!get) return 1;   // before Windows 8: no such policy
    PROCESS_MITIGATION_USER_SHADOW_STACK_POLICY pol = {0};
    if (!get(GetCurrentProcess(), ProcessUserShadowStackPolicy, &pol, sizeof pol)) return (int)GetLastError();
    *flags = pol.Flags;
    return 0;
}

// A fresh process gets a fresh layout: Windows places DLLs, heaps and thread stacks at random addresses. The parent
// waits for the child and has its exit code.
int plat_run_again(void) {
    fflush(stdout);
    fflush(stderr);
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    wchar_t *cmd = _wcsdup(GetCommandLineW());   // CreateProcessW may write its command line
    if (!cmd || !CreateProcessW(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "FATAL: re-running the process failed (error %lu)\n", GetLastError());
        ExitProcess(70);
    }
    free(cmd);
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 70;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return (int)code;
}

void plat_reexec(void) { ExitProcess((UINT)plat_run_again()); }

int plat_start_again(void) {
    fflush(stdout);
    fflush(stderr);
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    wchar_t *cmd = _wcsdup(GetCommandLineW());   // CreateProcessW may write its command line
    if (!cmd || !CreateProcessW(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "starting the process again failed (error %lu)\n", GetLastError());
        free(cmd);
        return -1;
    }
    free(cmd);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

void plat_wait_process(uint32_t pid, uint32_t timeout_ms) {
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return;   // already gone
    WaitForSingleObject(h, timeout_ms);
    CloseHandle(h);
}

void plat_exec_fresh(void) {}   // the start screen is another process's child here: it has nothing of the game's

int plat_mem_read(uint64_t addr, void *out, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (const void *)(uintptr_t)addr, out, n, &got) && got == n;
}

int plat_mem_readable(uint64_t addr, uint64_t n) {
    // A range up to or past 2^64 (no user memory up there): its end wrapped, so a committed first region said yes.
    if ((n ? n : 1) > UINT64_MAX - addr) return 0;
    for (uint64_t a = addr, end = addr + n; a < end || a == addr;) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((void *)(uintptr_t)a, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return 0;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
        a = (uint64_t)(uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (a >= end) return 1;
    }
    return 1;
}

void *plat_aligned_alloc(size_t size, size_t align) { return _aligned_malloc(size, align); }
void plat_aligned_free(void *p) { _aligned_free(p); }

