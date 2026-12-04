# runtime/platform

| File | What it is |
|---|---|
| `platform.h` | The operating system interface the rest of the runtime uses |
| `linux.c`, `linux_int.h` | Linux: threads, preemption through signals, fibers; the header is what the `linux_*.c` parts share |
| `linux_sync.c` | Linux: clock, locks and condition variables on futex |
| `linux_fs.c` | Linux: files and file system (atomic write, rename without replace) |
| `linux_share.c` | Linux: guest pages the GPU shares (`PlatShared`): a memfd with a udmabuf the driver imports, mapped over a guest range with the write watch kept; refused with host pages larger than 4 KiB |
| `linux_mem.c` | Linux: virtual memory, write watching with userfaultfd (Linux 6.7+), fault handler; `plat_mem_poke` writes through the protection via `/proc/self/mem`. Host pages larger than the guest's 4 KiB (Apple silicon: 16 KiB; `plat_page_size`, `MKW_HOST_PAGE_KIB` to try it on a 4 KiB kernel): each gets the most permissive protection of its guest pages, a decommit zeroes the guest pages of a host page it cannot drop, and the write watch reports a host page as its guest pages, resetting only the ones a range covers whole |
| `linux_power.c` | Linux: a power profile held for the process through power-profiles-daemon's `HoldProfile` (D-Bus, `libdbus-1` loaded at run time); the daemon drops it when the process ends |
| `linux_sys.c` | Linux: process, local IPC (Unix sockets), desktop, libraries, machine load (CPU, temperature, GPU) and desktop shortcut |
| `win32.c`, `win32_int.h` | Windows: threads, preemption (SuspendThread), fibers, clock, locks; the header is what the `win32_*.c` parts share |
| `win32_fs.c` | Windows: files and file system (UTF-16 paths) |
| `win32_mem.c` | Windows: virtual memory and write watching (`MEM_WRITE_WATCH`) |
| `plat_jmp.h`, `win32_jmp.c` | Non-local jumps (a guest thread's exit, a guest longjmp into a live setjmp owner): on Windows our own `plat_setjmp`/`plat_longjmp` instead of ucrtbase's, whose `longjmp` fast-failed with 0xC0000409/0xD at the first thread exit on some Windows 11 machines; glibc's on Linux |
| `win32_sys.c` | Windows: process, local IPC (named pipes), desktop and libraries |
| `win32_load.c` | Windows: machine load (CPU, PDH for temperature and GPU) and desktop shortcut |
| `win32_wer.c` | Windows: the newest crash record Windows Error Reporting kept of `mkw.exe` (Application log, event 1000), copied into the next start's log: a fast fail (0xC0000409) runs no handler of ours |
| `win32_census.c` | Windows: the C heaps' totals and the census of committed private memory by allocation and heap block size (`MKW_PRIV_LOG`) |
| `common.c`, `fp_x86.h` | Common parts, including absolute high-resolution pacing deadlines, and x86 floating point control |
| `mkw.rc`, `mkw.manifest` | `mkw.exe`'s manifest (UTF-8 code page, from totk-pc-recomp); `build.py --target windows` |
