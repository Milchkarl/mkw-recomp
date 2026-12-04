# Roadmap

What is being worked on, in order of priority: nothing may hang the GPU, then the picture as on the console (menus
before races), then the frame rate, then the player's side. The list is generated from
[roadmap.toml](roadmap.toml) (`tools/docs/roadmap.py`); measured numbers are in [performance.md](performance.md) and
what already shipped is in the [CHANGELOG](../../CHANGELOG.md).

<!-- [[[cog import roadmap; roadmap.emit(cog) ]]] -->
## 1. Nothing hangs the GPU

- GPU hangs on some AMD drivers: upload batches are split; breadcrumbs and `VK_EXT_device_fault` are in place to find the cause of the rest.
- Less GPU memory: races run in 4 GiB with every texture; on 4-6 GB cards the render targets stay in VRAM (taken first, memory priorities), so a simulated 3.5 GB card races at full speed (a real one is still to check, [#481](https://github.com/adriadam10/mkw-recomp/issues/481)); sparse tiles above 768 MiB are next.

## 2. The picture as on the console

- Three shader translator bugs left (found by comparing with another Switch 2 port).
- The kart's shadow misses a frame now and then.
- Zero Vulkan validation errors: none from boot to a race in one to four players, in a time trial and in photo mode (its capture replays); free roam's one is fixed in #752.

## 3. Menus

- Title to race is right; mode, character and vehicle select still need checking screen by screen against the console.

## 4. 60 fps in races

- A race frame is a chain: the game's frame, then the Vulkan back end records its big submit, then the GPU runs it. Recording is on the critical path, so it needs less CPU.
- Done: recording overlapped with the game, submits on their own thread, AMD GPU clocks held on Linux, waits by address, hybrid-CPU core placement, the shadow write-back compared with AVX2, recording split over chunk threads (`MKW_REPLAY_PAR`), the replay thread on a core of its own on Windows too (CPU sets), and fewer write-watch queries a frame (the mirror's pre-snap by each pool's sync period, rewritten regions peeked instead of reset).
- Next: the chunk threads' recording cost per draw, about twice the serial recorder's (the texture lock is not contended), the fence's completion work, the kernel's global lock. Profile-guided optimization of the game's code was tried ([#722](https://github.com/adriadam10/mkw-recomp/pull/722)) and gained nothing measurable on a Radeon 660M.

## 5. Loading and the player's side

- Less stutter after a race starts: texture deswizzle and format scans already run on workers; the many small uploads are left.
- A Linux package for non-rolling distributions and the launcher tested on more Windows machines.
- Audio: a known SDK bug in splitters and cuts in the movies' audio (voice 0 being reset is fixed).

## 6. Game versions

- 1.0.0, 1.8.0 and 1.9.0 work, with the same patch sets (ultrawide aspect, shadow map size, fixed seed). Each update is a different executable, so another version needs someone who owns it to run the tools on their own dump and contribute the result ([#19](https://github.com/adriadam10/mkw-recomp/issues/19)).

<!-- [[[end]]] -->
