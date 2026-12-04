# Changelog

Each version's section is that release's notes: `tools/build/notes.py` puts it into `docs/project/release-template.md` (install,
updating, known issues, reporting) for the GitHub release. A section has a summary paragraph, `### Changes` (each with
its issue, #N), `### Tested` (what was run from the packages before publishing) and optionally `### Known issues`.
From 0.1.19, `### Changes` has `#### For players` (what a player sees) and `#### For developers` (small optimisations,
measurements and diagnostics, and what is off by default with the reason); the summary only says what matters most.

## 0.1.23

**Small GPUs keep what a race draws in VRAM**: render targets and the game's buffers no longer spill over PCIe on 4 GB
cards (about 50 → 33 ms a frame at 1080p on a 3.5 GB card). **1.9.0 no longer crashes at start after updating from
1.8.0** with a `.nup`: the next setup repairs the folder. **The Windows setup no longer stops at `spec.py failed`**,
**a 2880p (5K) resolution**, **the Performance power profile held on Linux** while the game runs, saves backed up by
the launcher's update, and fixes for RecompLauncher saves from 0.1.18, the start screen's key bindings and an AMD
menu crash on Windows.

**Split screen: still looking for help.** If you play 2-4 player split screen, post a `logs/mkw.log` of a race with
this version, with your CPU and GPU, in #600. If 3-player split screen crashes on Linux for you (#1068), the log of
this version now names the code that touched the page.

Thanks to @v4l3r10, @Frooglemcdoo, @andreknieriem and @louisdibiasi.

### Changes

#### For players

From pull requests:

- **#1091 by @v4l3r10: small GPUs keep their render targets in VRAM.** Each memory block gets a priority by what it
  holds (render targets high, textures not used lately low) and a discrete GPU's render target reserve is taken at
  start, so a full card moves cold textures to system memory instead of the targets. On a 3.5 GB card at 1080p a
  race went from a median of 50.3 ms a frame to 33.4 ms (30 fps held). On by default where the driver has
  `VK_EXT_memory_priority` (`MKW_VK_MEM_PRIORITY=0` turns it off).
- **#1092 by @v4l3r10: the game's buffers get their VRAM copy on a full card too**: a copy takes free space in blocks
  already allocated before it asks for a new one, so it is no longer refused while the texture pool has hundreds of
  MiB free (3.5 GB card at 1080p: 13.5-17.5 → 10.5-11.3 ms of GPU a frame, the worst frame 666 → 246 ms). On by
  default (`MKW_MIRROR_FREE=0` turns it off).
- **#1076 by @Frooglemcdoo: 2880p (5K)** as internal resolution in Settings > Display.
  Opt-in: the default stays the original resolution.

Ours:

- **1.9.0 no longer crashes at start ("reading 0x150") after updating a 1.8.0 folder with a `.nup`** (#1077, #1079,
  #1086, #1095, #1098, #1100): 31 game files change between 1.8.0 and 1.9.0 without changing size, and the setup kept
  the 1.8.0 ones. Now it compares their bytes on a version switch; the first setup after this update checks the game
  files once (a few minutes) and repairs a folder that already has the wrong ones.
- **The Windows setup no longer stops at the shaders step with `spec.py failed`** (#1041, #89): a stray byte in
  NVIDIA's instruction text garbled the capture; the 0.1.22 known issue is gone.
- **RecompLauncher: the save of 0.1.18 or older is back** after updating (#1096): since 0.1.19 the game folder moved to
  `recompdata` without the profile, so the save looked blank. The first start copies the old profile over when the
  new one has no account, and RecompLauncher's backup now covers the whole profile.
- **Updating from the launcher zips every player's saves** into `backups/` before it replaces the program (#1106).
- **Linux: the Performance power profile is held while the game runs** (#1081: 28 → 41 fps on that laptop), through
  power-profiles-daemon; it is let go when the game ends or crashes, or when you pick another profile. Settings >
  Graphics, on by default.
- **Keys can be bound in the start screen's Settings > Controls** (#1080); before, only the in-game menu saw them.
- **The new start screen no longer closes (code 3) after resizing the window a few times** (#1099).
- **AMD on Windows: opening the menu no longer crashes in `amdvlk64.dll`** (#950, #1103): a failed allocation of the
  menu's buffer skips one frame instead of using freed memory.
- **AMD on Windows: one slow start learns every shader program the driver never finishes** (#1084, #1067), not a few
  per start, so the second start is already fast.
- **The shaders the start compiled are saved even when the game closes before its first frame** (#1071), instead of
  compiling them again at the next start.
- **HUD at the screen edges: the racers' map icons stay on the minimap after the finish**, and an item's icon (the
  blue shell) follows it too (#1093).

#### For developers

- **#1090 by @andreknieriem: `mkw --replay` no longer faults on RADV** making the zero stand-ins from two threads at
  once.
- **#1102 by @louisdibiasi: the runtime builds without compiler warnings**, and CI now fails on one (`--werror`).
- **#1101 by @louisdibiasi: docs for the shader prewarm** without launching the game.
- **#1105 by @louisdibiasi: docs for racing wheel calibration.**
- **#1104 by @louisdibiasi: the README points to the maintained roadmap.**
- RecompLauncher's manifest lists 2880p among the resolutions, as the menu does since #1076.
- `MKW_CHAIN_FAST` (frame chain on the fast cores of a hybrid CPU, #1081) is off by default: its in-run A/B was
  noise; `MKW_CHAIN_FAST=1` turns it on.
- A block of the texture pool that holds a mirror stays at the used priority (with #1091 and #1092).
- An untrapped memory fault names the code and its caller (#1068); the log says when a race is split screen, and a
  perf report with one is answered as #600.
- `MKW_ROMFS_PATCHES=0` no longer skips the resolution overlay. `tools/github/sigcheck.py` measures a known error
  against the reports already fetched; `tools/test/launcher_xvfb.sh` runs the start screen alone on a virtual
  display.

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage (game 1.0.0) ran every step (generate, compile, shaders, warm-up) and ended
  OK.
- The whole setup from the Windows zip (6-thread Windows PC, game 1.0.0) in about 19 minutes.

## 0.1.22

**Mario Kart World 1.9.0 is supported**: the setup takes a 1.9.0 dump as it takes 1.0.0 and 1.8.0, with the new
replay list. **Linux gets FSR 3.1** (built in, also in 3-4 player split screen), **DLSS downloads itself on
Linux** when picked, and **an AppImage for CPUs without AVX2**. **AMD on Windows no longer waits 20-35 s** at each
start for shader programs its driver never finishes, and a **GPU driver update warms the shaders again** in the
setup instead of a long black start. **Restart game** in the in-game menus, **Keyboard + one controller** for two
players, and graphics fixes on 1.8.0 courses (Koopa Troopa Beach, Faraway Oasis's trees, the Crown City drawbridge).

**Split screen: help keeps coming in.** @bytronic-paradox sent three more changes for #600 and @andreknieriem,
@pitah81 and @v4l3r10 measured theirs on their own machines. If you play 2-4 player split screen, post a
`logs/mkw.log` of a race with this version, with your CPU and GPU, in #600.

Thanks to @andreknieriem, @GrimacingSoftly, @bytronic-paradox, @pitah81, @v4l3r10 and @anarqz.

### Changes

#### For players

From pull requests:

- **#1073 by @andreknieriem: Mario Kart World 1.9.0.** The setup recognises a 1.9.0 dump (`.nup`, `.nx` or a
  folder) and builds it; the game's patches, the HUD's new replay list and the race events were all found again in
  1.9.0's code. Its new texts are in the 9 extra languages too (#1060, #1003, #875).
- **#1044 by @andreknieriem: FSR 3.1 upscaling on Linux**, built into the runtime (no download), also in 3-4 player
  split screen: Settings > Display, temporal upscaler FSR 3. SDR only, without frame generation; off by default as
  before.
- **#1059 by @GrimacingSoftly: the drawbridge between Crown City and Faraway Oasis** (1.8.0) no longer stands up in
  the water and throws karts off on GPUs with 32 KiB of shared memory (RX 9070 XT and others).
- **#1064 by @GrimacingSoftly: Koopa Troopa Beach's sand** no longer flashes large dark or bright triangles (1.8.0).
- **#1065 by @GrimacingSoftly: roadside trees near Faraway Oasis** no longer vanish together as the kart comes near.
- **#1046 by @pitah81: the game no longer hitches when a controller connects or goes to sleep**: the gamepads are
  read by a thread of their own (on by default; `MKW_INPUT_THREAD=0` reads them as before).
- **#1023 by @pitah81: the texture prefetch pauses while a race runs**, so it no longer slows the 4-player game
  thread (about 36 → 31 ms a frame there).
- **#1047 by @andreknieriem: no slow first frames at a 4-player race's start** when memory is spilled to disk: the
  spill writes runs of pages at once, at most 32 MiB a second (`MKW_MEM_SPILL_MIB_S`).
- **#1026 by @andreknieriem: crash fix** ("page state 0, not trapped") in 4-player races on Linux.
- **#1049 by @v4l3r10: less write-watch time a frame on Windows** (about 2.0 → 1.5 ms in a 24-kart race): regions
  the game writes at every frame are no longer reset and protected again each time, and the memory sync's queries
  go from about 109 to 2 a frame. On by default on Windows.
- **#1062 by @bytronic-paradox: a 4-player race's frame recording is handed over instead of copied** (~7 MiB a
  frame off the frame's critical path; on by default).
- **#1063 by @bytronic-paradox: on CPUs with more than one L3 cache** (Ryzen 3000 with 8 cores or more and alike) the
  threads that record a frame stay in the replay thread's L3, and the game's threads on the other cores (on by
  default there).
- **#1035 by @bytronic-paradox: on Windows the replay thread really gets the core kept for it** (CPU sets); before,
  the process lost that core and the replay thread never had it.
- **#1042 by @andreknieriem: on Linux the fence write-backs use their 4 threads on 6-core CPUs** as meant (they stayed
  off after the replay thread's core was taken).

Ours:

- **A GPU driver update warms the shaders again** from the start screen, with its progress bar, instead of a start
  that compiled for up to 2 minutes with nothing on screen (#1051, #1034, #1057, #1070).
- **AMD on Windows: shader programs the driver never finishes no longer hold every start for 20-35 s** (#1031,
  #1041, #1066, #1067, #977): the ones stuck at a start are remembered for that driver and left to the race, the
  prewarm threads stuck in the driver no longer slow the game to a crawl, and the setup's warm-up step gives up after
  5 minutes without progress instead of waiting forever.
- **An AppImage for CPUs without AVX2** on Linux (`mkw-…-x86_64-noavx2.AppImage`), like the Windows `-noavx2` zip
  (discussion #833, #82).
- **Picking DLSS on Linux downloads its library** into the game folder, as on Windows; no more copying
  `libnvidia-ngx-dlss.so` by hand.
- **Restart game** in the in-game menu (classic menu and the native overlay's Game tab): the game closes as from the
  window and starts again, so settings that need a restart apply (discussion #1020).
- **Keyboard + one controller** in Controls: two players with the keyboard and one controller, switched while the
  game runs; the missing-controller notice points to it.
- **Touchpad opens the menu** in Controls: off, the DualShock 4 / DualSense touchpad leaves the menu alone
  (discussion #1039).
- **The HUD at the screen edges works on 1.0.0 too** (`HUD position: edges`, ultrawide; #959).
- **Intel integrated GPUs (Arc 140V, MSI Claw): no more patchy ground or striped videos**: their texture tile slots
  follow their memory instead of a fixed 768 MiB (#925).
- **4 GB discrete GPUs (GTX 1050 Ti): no more black and magenta ground** in races: the render target reserve grows
  as needed instead of taking its whole size at start.
- **Trees, bushes and grass that appeared and vanished at random** (#986): three more shader programs reset their
  lists before other workgroups add to them.
- **A start whose `mkw.ini` lost its `romfs` line** uses the game package the last setup linked, instead of "RomFS
  not found" (#1038).
- **On Linux, `logs/mkw.log` is written** also when the desktop sends the game's output to `~/.xsession-errors`
  (#993).

#### For developers

- **#1050 by @anarqz: plugin API 7**: the game clock (60 Hz ticks and the host's time) and `hacks_lock`'s bit for
  code mods.
- **#1028 by @v4l3r10: probes for GPU reads and writes of imported pages frozen read-only.**
- A crash in another DLL no longer names a lifted function; on Windows the report adds the thread's name and its host
  stack (#1019). Each start on Windows logs Windows' newest crash record of `mkw.exe` from the last 3 days, for fast
  fails that leave no error line (#927, #979, #1025, #1032).
- `MKW_TRACE=audio` gives each 5.1 speaker's level (#1021); `MKW_INPUT_STALL_LOG` times the input poll's steps;
  `MKW_PAIRS_HANG_TEST` and `MKW_PAIRS_STALL_MS` for the prewarm stall; `MKW_REPLAY_PAR_DRAW_TIMES` is a known
  `mkw.ini` key.
- `tools/analisis/bin/port_check.py` checks a port of the patches and `version.c`'s addresses to a new game version
  and lists the SDK functions its `main` imports that the runtime does not replace.

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage (game 1.0.0) ran every step (generate, compile, shaders, warm-up) and ended
  OK.
- The whole setup from the Windows zip (6-thread Windows PC, game 1.0.0) in about 19 minutes.

### Known issues

- **Windows: the setup can stop at the shaders step with `spec.py failed`** when every try to read NVIDIA's
  instruction description comes out garbled (more likely while the PC is busy). Run the setup again: the next try
  usually passes. A fix is in the works.

## 0.1.21

**A new controller-first interface to try**: a new start screen and in-game menu, with a mod browser, a file
explorer, themes and the release notes inside (off by default: Settings > General > Interface > New (preview)).
**4-player split screen ~4.6 ms faster a frame on Windows** and no longer stuck at 20 fps after heavy sections with
`fps = auto`. **RX 580 and other Polaris GPUs on Linux** no longer crash with the terrain's sparse textures.
**Chinese** no longer falls back to Japanese. **Racing wheel fixes**, and a damaged game copy is now caught by the
setup instead of crashing in a race.

**Split screen: help keeps coming in.** @bytronic-paradox measured #600 on their own machine and sent three of this
version's changes. If you play 2-4 player split screen, post a `logs/mkw.log` of a race with this version, with your
CPU and GPU, in #600.

Thanks to @anarqz, @bytronic-paradox, @pitah81, @andreknieriem, @HieiMaster23, @RealJohnGalt, @aqali1, @kabeor,
@tchaikov, @mohamedyassine-benmiled and @louisdibiasi.

### Changes

#### For players

From pull requests:

- **#995 by @anarqz: a new interface, made for a controller** (start screen and in-game menu): Get Mods with
  GameBanana's details, a file explorer that works in Steam's Gaming Mode, What's new with the release notes, themes
  as mods (`theme.ini` or a Base16 `theme.yaml`, guide in `docs/themes`) and the game's on-screen keyboard. Off by
  default: the classic start screen offers it once (*Try it*), and Settings > General > Interface switches between
  Classic and New (preview) at once.
- **#1007 by @bytronic-paradox: 4-player split screen ~4.6 ms faster a frame on Windows**: the large copies of the
  game's recordings reuse their memory instead of faulting in new pages every frame (about 8,000 → 2,700 page faults
  a frame). On by default.
- **#1013 by @pitah81: `fps = auto` no longer sits at 20 fps for 30-60 s** after each heavy section of a 4-player
  race: the first frames of a 30 fps trial, slower while the CPU's clock comes back up, no longer fail it.
- **#599 by @RealJohnGalt: RX 580 and other Polaris (GFX8) GPUs on Linux** no longer crash with sparse terrain
  textures, and the six terrain arrays all fit (#554, #671, #956).
- **#937 by @HieiMaster23: AMD discrete GPUs on Windows keep their clocks up** during the game (on by default;
  `MKW_GPU_CLOCKS=0` turns it off).
- **#1012 by @kabeor: Chinese shows in the game** instead of falling back to Japanese; a Chinese already chosen needs
  no change.
- **#985 by @aqali1: racing wheels let go when the game ends and never push the wrong way**; the Thrustmaster T248's
  direction is known, and a wheel whose direction is not measured yet gets no steering force until the menus' test
  finds it.
- **#949 by @mohamedyassine-benmiled: DLSS keeps each view in its quadrant in 3- and 4-player split screen.**
- **#989 by @tchaikov: the start screen shows on GNOME Wayland** (Linux), where it could stay invisible.
- **#930 by @louisdibiasi: an update's clean-up on Windows** no longer stops with an error when the old files are
  still in use, and its Undo copy is kept.
- **#999 by @andreknieriem: crash fix on Linux** ("page state 1, not trapped") when an early-read watch met a page
  the game had just thawed or frozen.

Ours:

- **A damaged game copy stops the setup** naming the first bad file, instead of crashing when a course loads (#684,
  #404): a packed dump (`.nup`, `.nx`) is read back whole once; 1.8.0's 23.5 GB in about 25 s.
- **No crash at Play with a racing wheel on Windows** (`SDL3.dll`, #1004).
- **Frame generation works again on 1.8.0** after character select (#975), and DLSS no longer refuses the split-screen
  race load twice (#949).
- **Started from RecompLauncher, the game writes `logs/mkw.log` too** (#971, #993).
- **A disabled mod's resolution overlay no longer stays in effect** (#1009, its cause found by anarqz).
- **The graphics prewarm is skipped only after two starts died in it**, not one (#983: a Steam Deck skipped it in 25
  of 36 starts).
- **The memory spill file leaves 2 GiB free on its drive** (#806).
- **A wheel whose direction test never succeeds** can be inverted by hand (`MKW_WHEEL_FFB_INVERT`), and the menus'
  test retries every 30 s after three misses.

#### For developers

- **#973 by @anarqz: plugin API 5 and 6**: a plugin's own Dear ImGui overlay, its page in the in-game menu with the
  runtime's setting rows, and a lock that greys out the Hacks settings while a plugin asks for it; the `ui` extension
  (#995) for mod pages, tabs, home items and toasts in the new interface.
- **#1006 by @bytronic-paradox: per-thread draw statistics** (`MKW_COUNT_LOCAL`, on): -0.4 to -0.5 us a draw on the
  chunk threads.
- **#1005 by @bytronic-paradox: `MKW_REPLAY_PAR_DRAW_TIMES=1`**, `MKW_TRACE=draw`'s stage times on the chunk threads
  (#600's per-thread cost table).
- **#982 by @andreknieriem: the uniform snapshot taken at submit travels with its submission**, and can also copy
  vertex and storage buffers (`MKW_USNAP_VBUF`, `MKW_USNAP_SSBO`, off by default) for the flicker in 2-player races
  with `MKW_UDMABUF=1` (off by default too); off until measured beyond the Steam Machine and the Steam Deck.
- **#1000 by @andreknieriem: that snapshot copies storage and vertex ranges up to 256 KiB**, so double-buffered
  per-instance data (trees) fits.
- **#1017 by @pitah81: `MKW_TEX_PREFETCH=create`**, textures created ahead without their upload (off by default: a
  race start's gain is not measured yet).
- **#1014 by @pitah81: a capture replay starts again at the capture's guest layout** (`MKW_MEM_AT`) when the first try
  lands elsewhere.
- **#932 by @HieiMaster23: early-read watches on Windows** (`MKW_EARLY_READ=3`), off there until a 24-kart Grand Prix
  A/B shows a gain.
- **#936 by @HieiMaster23: PGO builds on Windows** (`build.py --pgo gen`, `--pgo FILE.profdata`).
- The shadow-map census is taken once by the replay's walk (#600); `tools/test/par_sweep.sh` replays a capture at each
  chunk thread count.
- `tools/github/symbolize.py` names a release DLL's function from a crash line; `MKW_PUSH_CONST`, `MKW_EARLY_READ` and
  `MKW_SUBMIT_CATCHUP` are known `mkw.ini` keys.
- **#991 by @dependabot: fonttools bumped to 4.69.1.**

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage (game 1.0.0) ran every step (generate, compile, shaders, warm-up) and ended
  OK.
- The whole setup from the Windows zip (6-thread Windows PC, game 1.0.0) in about 21 minutes.

## 0.1.20

**The memory leak of 0.1.19 is fixed**: with game 1.8.0 at `resolution = 1440`, Windows ran out of memory after
10-40 minutes (#467, #961, #967). **Racing wheels** with force feedback. **2-player split screen renders at the
resolution you chose** instead of 2.37 times its pixels. **DLSS fixes** on 1.8.0 and above 16:9, and fewer black
scenes and frozen menus on GPUs with little VRAM.

Thanks to @aqali1, @Gag21, @amekkaoui, @ViniciusStanula, @SparkDog, @DanVQX, @CodenameDaedelus, @poke760 and
@mitch030504.

### Changes

#### For players

From pull requests:

- **#966 by @aqali1: racing wheels**, on by default: the wheel steers with its own rotation and lock, calibrated
  pedals, paddles to drift and use items, force feedback with road feel, and a calibration in Controls.
- **#954 by @Gag21: DLSS on 1.8.0 aims at the picture you see**, not at the whole output texture.
- **#952 by @Gag21: DLSS renders the right share of the screen** when the output is wider than 16:9.
- **#955 by @Gag21: the performance overlay shows the size the AI upscaler renders at**, with its graph.

Ours:

- **No more running out of memory on 1.8.0 at 1440** (#961, #967, #467): a recording made every frame was never freed,
  ~1-2 MB a frame. On a GTX 1050 Ti, 1.8.0 at 1440: 1.77 MB a frame before, 0.20 after (the game's own memory as it
  is touched), the same race speed. Photo mode keeps its full frame at 2160.
- **2-player split screen renders at the chosen resolution**: each half drew at 2.37 times the pixels of 1 and 3-4
  players (#868, found by MKW-THWOMP). The overlay is written again by itself at the next start.
- **No black scene under the HUD at the second race on GPUs with little VRAM**: render targets get a reserve of their
  own (a sixteenth of the GPU memory, none under 512 MiB as on AMD APUs under Windows; #201).
- **NVIDIA with full VRAM: no more game memory left without storage** (52 per 25-minute Grand Prix on a 4 GB GTX 1050
  Ti, 0 now, no GPU cost).
- **No more freeze in the menu after a race** from a lock cycle between textures and uploads (#968).
- **The DualShock 4 / DualSense touchpad opens and closes the menu.**
- **The FPS overlay shows the 1 % and 0.1 % lows** of the last 1000 game frames.

#### For developers

- **#960 by @amekkaoui: `MKW_TEXPRE` gets a size cap** (`MKW_TEXPRE_MAX_MIB`) and the encoder in its file names
  (`MKW_TEXPRE` is off by default).
- `MKW_PRIV_LOG=N`: every N frames, the C heaps, committed private memory by allocation and heap block size (Windows)
  and what the recordings hold; it found the leak above.
- The `FATAL: memory` line gives the system's commit charge and limit; an exception nobody handles is logged with its
  module and offset on Windows.
- `MKW_TEX_DUP=1` counts textures uploaded with the same texels (3 % of the race's 472 MiB repeat); the memory census
  gives each type's largest free range.
- `MKW_TRACE=gfx` logs each `nvnDeviceGetInteger` property once (it filled a 64 MiB log in 5 minutes).
- Off by default: `MKW_SPARSE_SYSMEM=1`, terrain tiles in system memory when NVIDIA's VRAM is full; the GPU reads them
  over the bus every frame, 44 → 70 ms of GPU a frame on a GTX 1050 Ti.
- Shared helpers for the tools (one GitHub API helper, one log reader, one file hash) and a pre-commit that refuses
  rewrites of them; the issue bot gives a discussion read as a bug report the issue forms and leaves it open (#944).

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage (game 1.0.0) ran every step (generate, compile, shaders, warm-up) and ended
  OK.
- The whole setup from the Windows zip (6-thread Windows PC, game 1.0.0) in about 19 minutes.

## 0.1.19

**New languages: Vietnamese, Ukrainian, Indonesian, Arabic and Hindi in the game's own texts**, with the letters the
game's fonts lack drawn into them (Arabic joined and right to left, Hindi one glyph per syllable). **DLSS on Linux.**
**Faster split screen with NVIDIA on Linux** (4 players: 30.7 → ~24 ms a frame on an RTX 3090) and no more sky
flicker in 3-4 players. **Photo mode fixed on 1.8.0.** Gaming Mode without a keyboard, F5 pause and a mute key.

**Split screen: we need your help.** 2-4 player split screen is still below the console's frame rate on most PCs
(#600, #641). After a week of measuring we have not found what holds it back: the replay of the game's graphics and
the GPU still run one after the other instead of side by side. If you know Vulkan, GPU drivers or frame pacing, read
#600 and the measurements under *For developers* below and tell us what you see. If you play split screen, post a
`logs/mkw.log` of a 2-player race with this version, with your CPU and GPU, in #600.

Thanks to @AngeloAscheri, @louisdibiasi, @v4l3r10, @joske, @amekkaoui, @dung997tb, @Xarishark, @Gag21,
@andreknieriem, @HieiMaster23, @juniorsk88, @NicholasBly, @Melsinus, @andre98king, @devadobe11-pixel, @nullexxx and
@devaxto.

### Changes

#### For players

From pull requests:

- **#948 by @andreknieriem: no more sky and distant scenery flicker in 3- and 4-player split screen.**
- **#830 by @Xarishark: RecompLauncher Easy Setup.** If you had the game in the install folder, set it up again or use
  *Choose game folder*.
- **#826 by @AngeloAscheri: Gaming Mode without a keyboard**: the start screen's own file browser and Steam's
  on-screen keyboard.
- **#849 by @AngeloAscheri: turbo and freeze from the controller** (Select + ZR, ZL, R).
- **#828 by @AngeloAscheri: A on "Set up again" no longer starts the whole setup.**
- **#854 by @joske: F5 pauses and resumes the game**, like the console's HOME button.
- **#866 by @NicholasBly: a mute key** (`\`, rebindable) and Mute in the Sound tab.
- **#837 by @juniorsk88: a controller keeps working while the window is not focused.**
- **#869 by @v4l3r10: faster races** (the 2D hooks no longer ask Windows about memory: -12 ms a frame in the replay).
- **#821 by @v4l3r10: less memory on Windows** (title: -0.63 GB working set, -1.17 GB commit).
- **#922 by @v4l3r10: `fps = auto` moves up only when the game really loses time.**
- **#886 by @v4l3r10: smoother pacing in immediate mode.**
- **#892 by @v4l3r10: frames shown at their slot, not a refresh later.**
- **#905 by @v4l3r10: crash fix** (network and random-byte reads into frozen memory).
- **#906 by @v4l3r10: crash fix** (two threads touching new memory at once).
- **#907 by @v4l3r10: crash fix** (a memory check at the top of the address space).
- **#913 by @joske: runs on GPUs without `VK_EXT_depth_clip_control`.**
- **#914 by @joske: runs on Linux with 16 KiB pages** (Apple silicon).
- **#946 by @Gag21: the *Virtual core gate* row shows the right state**; its "On" crashed the game at start.
- **#947 by @Gag21: the HDR tone mapper can be picked on the start screen.**
- **#951 by @Gag21: *Start screen: Always* also opens it when `mkw` is started with no arguments.**
- **#843 by @louisdibiasi: the Linux `mkw` finds its `lib/` folder.**
- **#888 by @louisdibiasi: Steam shortcuts with odd characters are kept.**
- **#890 by @louisdibiasi: incomplete backups of linked folders are refused.**
- **#920 by @louisdibiasi: a resolution or shadow size out of range falls back with a warning.**
- **#881 by @devadobe11-pixel: DLSS/FSR downloads retry on network errors.**
- **#873 by @dung997tb: Vietnamese menus, launcher and setup.**
- **#902 by @dung997tb: better Vietnamese game texts.**
- **#871 by @dung997tb: the README in Vietnamese.**
- **#872 by @dung997tb: the missing Discord label in German.**
- **#823 by @andre98king: Italian on/off and option names fixed.**

Ours:

- **Vietnamese in the game's own texts**, with the ~100 letters the fonts lack composed from their own marks.
- **Ukrainian in the game's own texts** (it was a menu language only), with ґ є і ї drawn into the fonts.
- **Indonesian in the menus and in the game's texts.**
- **Arabic in the menus and in the game's texts**, letters joined and lines right to left.
- **Hindi in the menus and in the game's texts**, each syllable drawn as one glyph.
- **19 menu, launcher and setup texts that showed in English are translated in 17 languages** (#792).
- **DLSS on Linux** (#788, from @nullexxx's pull request): put `libnvidia-ngx-dlss.so` next to `mkw` by hand, as
  `docs/project/upscaling.md` shows (not downloaded for you yet); its Frame Generation is untested on Linux.
- **`MKW_HDR_FORCE=1` turns HDR on in Wayland windows SDL reports as SDR** (#788).
- **Faster split screen with NVIDIA on Linux**: 4 players from 30.7 to ~24 ms a frame on an RTX 3090 (#641, #893).
- **Split screen: the replay records on 5 threads on CPUs with 12 or more threads** (#600).
- **1.8.0: photo mode and the last pass are no longer cut** (#515, #545, #687, #512).
- **DLSS keeps the picture's shape above 16:9** (#893).
- **The setup works from a Linux folder with a space in its path** (#904, #859, #898, #840).
- **The setup retries a damaged step with fewer jobs** (#434).
- **Downloads trust the right certificates on Windows** (#853).
- **No console windows on Windows** for the setup, mods and tools.
- **Gyro works when Steam starts the game with Steam Input** (#882).
- **Joy-Cons can be kept as two separate controllers** (#814).
- **A stuck button no longer leaves the controls dead after the menu** (#582).
- **A camera key that echoes the left stick is ignored** (#52).
- **The menu says when the GPU's memory is full** (#880).
- **A `mkw.ini` key outside the settings says it is still read** (#637).
- **No Logic rate row**: above 60 Hz it ran the whole game fast (#817).
- **Black textures on RDNA and Polaris cards fixed** (a GPU check meant for GFX9, #708, #815).

#### For developers

Performance, small and on by default:

- **#867 by @amekkaoui: the GPU encoder's ASTC blocks kept on disk** (`MKW_TEXPRE`) and read off the replay thread.
- **#856 by @amekkaoui: `MKW_QUEUE_WAITS=auto`**, the queue order only while more than one view is drawn.
- **#722 by @AngeloAscheri: profile-guided game code** (`build.py --pgo`): -15 % of the game threads' cycles.
- Texture slots and views with their own locks (#795, from @devaxto's pull request); host function counters and the
  texture write-back without locks.
- The GPU starts each big submission ~1 ms earlier in the replay (first part of 16 draws, the uniform snapshot in two
  batches): in a game run only 0.18 ms, not measurable.

Measurements and diagnostics (off by default; the split screen work in #600 starts here):

- **#935 by @HieiMaster23: Windows profiler roles, per-chunk replay times, write-watch cost by consumer** and
  `MKW_GUEST_PRIO` (no change measured).
- `MKW_GPU_SIM` (a simulated GPU of a chosen speed), `MKW_FENCE_AHEAD`, `MKW_SHADOW_RACE`, `tools/run/overlap.py` (a
  frame model on a player's log), `tools/run/framesim.py` (the frame replayed under another cost) and A/B runs that
  state the difference they expect.
- A hang report no longer calls a wait the kernel ends "slow" (#860, #901).
- **#919 by @louisdibiasi: the present thread's Vulkan setup is checked.**
- **#889 by @louisdibiasi: download errors written as UTF-8.**
- **#918 by @louisdibiasi: an MSYS2 package cannot write outside its folder.**
- **#916 by @louisdibiasi: the no-AVX2 instruction check fails when objdump does.**
- **#917 by @louisdibiasi: the no-game-files check covers NSZ, XCZ and NCZ.**
- **#844 by @louisdibiasi: the issue bot answers a missing `libvpx.so.6`.**
- **#845 by @louisdibiasi: the issue archive reads UTF-8 on Windows.**
- **#846 by @louisdibiasi: the progress tools read and write UTF-8.**
- **#847 by @louisdibiasi: comments no longer cite files the repo lacks.**
- **#827 by @AngeloAscheri: three stale roadmap lines dropped.**
- **#900 by @AngeloAscheri: the roadmap's photo mode and audio lines brought up to date.**

Off by default, and why:

- **#899 by @AngeloAscheri: `MKW_TEX_PREFETCH=1`**, textures made ahead of their first draw: a burst in the menus made
  a 1.3 s frame.
- **#911 by @Melsinus: `MKW_TEX_RACE_PURGE`**, textures out of a race dropped so VRAM goes back: fixes the menus on an
  8 GB card after split screen, not yet measured on others.
- **#822 by @AngeloAscheri: `MKW_RTKIT=1`**, sound in real time on Linux: the PC froze once after a promotion, cause
  unknown.
- `MKW_BINDLESS`: the GPU costs 17-50 % more, cause not found.
- `MKW_SEG`, `MKW_SEC_DRAWS`, `MKW_SCRATCH_MEM`: reusable draw segments; slower (replay 16.3 → 18.5 ms), only 25 % of
  segments repeat between frames.
- `MKW_FENCE_EARLY` and `MKW_EARLY_SUBMASK` (on, its base): the game a frame ahead; with a fast GPU it does not gain,
  the game waits for data the GPU writes.
- A build fix after merging #867 (`vk_staging_try` defined twice).

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage (game 1.0.0) ran every step (generate, compile, shaders, warm-up) and ended
  OK.
- The whole setup from the Windows zip (Windows PC, game 1.0.0) ran every step and ended OK.

## 0.1.18

**A fix for the silent exit 0xC0000409 on Windows 11 right after the game starts (#751, #762, #702), and DLSS and
FSR 3.1 libraries downloaded for you when you pick them.** Also: two players can swap controllers while the game runs
and the startup screen opens with no controller plugged in, by @AngeloAscheri; HD haptics on a DualSense and other
pads through RenHDrum (Windows, off by default) and many setup, mod and launcher fixes, by @louisdibiasi; the Italian
texts that were missing, by @v4l3r10; LAN play over Hamachi and Radmin VPN. **If your game gets slower the longer you
play (#481), please help us measure it:** play a long session with `tex_pressure = 1` and `vram_log = 1800` in
`mkw.ini` and post your `logs/mkw.log` in #481. Thanks to @AngeloAscheri, @louisdibiasi and @v4l3r10.

### Changes

- **#796 by @AngeloAscheri: the Controls tab swaps two players' controllers while the game runs.**
- **#801 by @AngeloAscheri: a window that cannot open says so, and the start screen opens with no controller
  plugged in.**
- **#752 by @AngeloAscheri: a colour texture in a shadow slot is sampled through a depth twin**, a validation error
  in free roam.
- **#760 by @AngeloAscheri: the GPU's write-backs to the game's memory run on 4 threads** by default on CPUs with 6
  cores or more (#641).
- **#781 by @AngeloAscheri: the memory mirror's copy list is swapped under its lock**, not read while other threads
  add to it.
- **#782 by @AngeloAscheri: `MKW_UDMABUF`, zero-copy memory pools on Linux** (the GPU uses the game's own pages, as
  on the console). Off by default.
- **#791 by @AngeloAscheri: `MKW_PASS_HAZARDS`**, no full barrier before a render pass that does not depend on what
  came before it. Off by default.
- **#754 by @AngeloAscheri: the roadmap's validation item** now lists three and four player split screen, a time
  trial and free roam as checked.
- **#803 by @louisdibiasi: HD haptics through RenHDrum (`MKW_RENHDRUM`, Windows, off by default):** with
  `renhdrum = 1` in `[input]`, player 1's DualSense, Pro Controller, Xbox One S or Steam Controller plays the game's
  own two-band vibration instead of two motor strengths. Turning it on downloads `renhdrum.dll` from its official
  release.
- **#800 by @louisdibiasi: `logs/setup.log` says whether the setup runs under Wine**, on which drive and with how much
  free space.
- **#771 by @louisdibiasi: rar and 7z mods unpack with Windows' own tar** when GNU tar is on the PATH.
- **#767 by @louisdibiasi: GameBanana messages reach the start screen in UTF-8.**
- **#768 by @louisdibiasi: the mod merge's messages reach the start screen in UTF-8.**
- **#769 by @louisdibiasi: the update's messages reach the start screen in UTF-8.**
- **#770 by @louisdibiasi: Add to Steam's result reaches the start screen in UTF-8.**
- **#765 by @louisdibiasi: an invalid `MKW_SPARSE_MIB` keeps the GPU's default cap** instead of lifting it.
- **#766 by @louisdibiasi: an invalid `MKW_GPU_MEM_LIMIT` or `MKW_VRAM_MARGIN` keeps the default caps.**
- **#764 by @louisdibiasi: a GPU device loss with every breadcrumb finished names the newest sparse bind** in the log.
- **#756 by @louisdibiasi: `off`, `false` and `no` count as false** for every yes/no setting.
- **#758 by @louisdibiasi: the issue bot reads gh's output as UTF-8**, so a dry run works on Windows.
- **#797 by @louisdibiasi: a prerelease or named release tag no longer stops the issue bot.**
- **#798 by @louisdibiasi: the issue bot reads `signatures.toml` and `topics.toml` as UTF-8.**
- **#772 by @louisdibiasi: the mod archive test with a lone surrogate argument** runs where argv can carry one.
- **#799 by @louisdibiasi: a test of what the issue bot does to a new issue**, against a stand-in for gh.
- **#792 by @v4l3r10: Italian texts for the 19 entries left empty.**
- **#811 by @dependabot: `setup-uv` 10.4.0 in the release workflow.**
- **#812 by @dependabot: ruff 0.17.6 for the checks.**
- **The silent exit 0xC0000409 on Windows 11 (#751, #762, #702):** when a game thread ended, Windows' own `longjmp`
  failed its check (fast fail 0xD) and the process closed right after "fs mount save". The game now jumps with its
  own, restoring the registers and the CET shadow stack as Linux does.
- **DLSS and FSR 3.1 download themselves:** on Windows, picking DLSS, FSR 3.1 or their frame generation in the
  launcher or the F1 menu downloads the libraries from NVIDIA's and AMD's official releases (checked against their
  sha256), and the row shows the progress. `licenses/` names each downloaded library, with NVIDIA DLSS's attribution.
- **The issue bot recognises the access violations of #404 and #502** and links their wiki sections.
- **A RomFS more than 1% short of its version is refused as incomplete (#784)**, instead of crashing in a race.
- **LAN play takes Hamachi's and Radmin VPN's addresses (#807).**
- **The setup builds the shader compiler's spec when `/tmp` is noexec (#810)**, and an empty capture says why.
- **A recording buffer the system cannot give says it is out of memory (#749, #773).**
- **Steam Deck: `gpu_clocks` is a known `mkw.ini` key, and the log shows the GPU's power caps (#753).**
- **The log says that 1.0.0 keeps its 3D at 1440 lines when a higher resolution is picked (#777).**
- **`MKW_TEX_PRESSURE` (`tex_pressure = 1`, off by default) evicts idle textures when video memory runs low (#481,
  #747)**, and `vram_log` now shows the memory per type: the measurement asked for above.

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage (game 1.0.0) ran every step (generate, compile, shaders, warm-up) and ended
  OK.
- The whole setup from the Windows zip (Windows PC, game 1.0.0) ran every step and ended OK.

## 0.1.17

**DLSS and FSR 3.1 upscaling, frame generation and NVIDIA Reflex, by @FIocker (#462).** All of it is off by default
(the console's behaviour), so a normal install plays as before; turn it on in Graphics > Resolution in the F1 menu or
in `mkw.ini` `[display]`. **With it on, it needs testing on your GPU:** the author tried time trials on an RTX 5080
only, so please report what you see (ghosting, a wrong kart, flicker, stutter, a crash) with your `logs/mkw.log`.
Also: a shadow-map skip for 3-4 player split screen and Steam Deck clocks by @andreknieriem, a fix for the vertex
explosions on a dedicated GPU (suspected, not confirmed) by @AngeloAscheri, a shader prewarm that stops when RAM runs
low, and a long list of setup, mod and launcher fixes from outside contributors. Thanks to @FIocker, @andreknieriem,
@AngeloAscheri, @louisdibiasi, @anarqz and @devadobe11-pixel.

### Changes

- **#462 by @FIocker: DLSS and FSR 3.1 upscaling, DLSS and FSR 3.1 frame generation, NVIDIA Reflex. Off by default;
  needs testing when on.** The 3D scene renders at a share of the screen's lines (`MKW_TEMPORAL_QUALITY`) with a
  Halton jitter and motion vectors from the game's own camera, and DLSS (through the driver's NGX) or FSR 3.1 (AMD's
  FidelityFX DLLs) takes the place of the game's upscale pass (or DLAA over the SMAA blend). Frame generation
  (`MKW_FRAMEGEN`, `MKW_FG_ENGINE=flow|dlss|fsr3`) shows the made frames without the HUD and lays the real HUD back.
  Reflex is `MKW_REFLEX=off|on|boost`. Menu rows in all 20 languages. The scene is recorded in order while the
  upscaler is on.
- **#644 by @andreknieriem: `MKW_SHADOW_DRAWS`**, the shadow map left out in 3-4 player split screen (auto).
- **#645 by @andreknieriem: `MKW_GPU_CLOCKS=auto`** holds the standard pstate on the Steam Deck.
- **#692 by @AngeloAscheri: `MKW_FPS=auto`** tries the next faster interval below 30 fps, so a CPU clocked down by
  idle no longer pins the game there.
- **#735 by @AngeloAscheri: the mirror's write-back is merged on the GPU, not copied whole**, for pools without a
  shadow (the Windows default). Suspected cause of the vertex explosions and stretched triangles in #731, #679, #694
  and #646; not confirmed, so please report if they remain.
- **#740 by @AngeloAscheri: a GPU texture smaller than a page goes back to its storage** when only a neighbour on the
  page was written.
- **#710 by @AngeloAscheri: captures taken late in a session replay** (`MapVirtual` of a freed pool unmaps).
- **#713 by @AngeloAscheri: `lift_game_diff.py`** checks every instruction shape in the game's code against Unicorn.
- **#742 by @devadobe11-pixel: `pad_p2`** routes the first controller to player 2, for keyboard plus controller
  local play (#160, #106, #23).
- **#743 by @anarqz: plugin API 4**, a pad filter, the menu, the shown picture, focus and quit.
- **#738 by @anarqz: the setup compiles under Wine and Proton**, where zig cannot use its cache.
- **#739 by @anarqz: no SDL x11 video driver for the Windows build under Proton.**
- **#715 by @louisdibiasi: the setup names the real zig cache folder.**
- **#716 by @louisdibiasi: a test drops unconfirmed prewarm versions.**
- **#717 by @louisdibiasi: mod archives that hold links are refused.**
- **#719 by @louisdibiasi: a damaged exefs patch is reported** instead of crashing the import.
- **#720 by @louisdibiasi: a cut mod archive no longer stops the merge.**
- **#721 by @louisdibiasi: truncated NUP tables are reported.**
- **#724 by @louisdibiasi: unexpected Steam shortcut structures are refused.**
- **#725 by @louisdibiasi: crashes during launcher shutdown are reported.**
- **#726 by @louisdibiasi: the setup falls back on an incomplete compiler probe.**
- **#727 by @louisdibiasi: mod preview images are written atomically.**
- **#728 by @louisdibiasi: the connection race timeout holds.**
- **#729 by @louisdibiasi: the pre-commit checks read UTF-8 files on any code page.**
- **The shader prewarm stops when free RAM runs low (#733):** on an Intel Arc each prewarmed shader library takes
  about 1 MB, 13 684 of them reached 26 GB and the system killed the game; the rest is now built as the game draws.
- **"memory: commit … failed" says what to do (#467, #745, #711):** on Windows without a page file the game could not
  commit memory and closed; the message now says to turn the page file on, and the wiki has the steps.
- **Breadcrumbs for the silent exit 0xC0000409 on Windows 11 (#751, #702, #698, #546, #405, #356, #59):** the log
  now says the hardware stack protection state and when a game thread exits, to find the cause in the next logs.

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage through its `setup/` link (12 threads, game 1.0.0) in about 12 minutes; its
  warm-up built all 13 630 shader libraries and compute pipelines (761 compute) with none failed.
- The whole setup from the Windows zip (Windows PC, game 1.0.0) in about 19 minutes.

## 0.1.16

A package for CPUs without AVX2, a Keyboard and mouse switch and a LAN network row in the settings, less memory in a
race on Linux and faster split-screen frames, and a long list of launcher, setup and mod fixes from outside
contributors. New: RenoDX tone mapping for HDR by @Kendoismebutmaybenot, plugin API 2 and 3 and layered base game plus
updates in `.nup` by @anarqz, blurred NSFW mods on GameBanana by @SavageCore. Thanks to @louisdibiasi, @anarqz,
@SavageCore, @AngeloAscheri, @mjungnickel18 and @Kendoismebutmaybenot.

### Changes

- **#704 by @anarqz: the `.nup` reader takes the base game and its updates layered**, as Eglantine packs them: the
  RomFS is read from the oldest title to the newest and the ExeFS comes whole from the newest; DLC stays out.
- **#659 by @anarqz: plugin API 2.** A mod gets an options page, its settings per player, in-game settings tabs and
  an `on_exit` hook.
- **#660 by @anarqz: plugin API 3.** A plugin fills the images the game uses as native image handles.
- **#580 by @Kendoismebutmaybenot: HDR with RenoDX PsychoV35 tone mapping**, plus peak and paper white settings. The
  game's HDR curve stopped at 1.5x paper white (723 nits on a 1200-nit display, measured); the highlights now roll off
  to the display's peak with the grade untouched.
- **#686 by @SavageCore: GameBanana mods rated NSFW are blurred** unless "NSFW mods" is Show.
- **#683 by @SavageCore: a blackholed IPv6 route no longer stalls the GameBanana requests.**
- **#651 by @SavageCore: the start screen rescans gamepads on hotplug** in the settings.
- **#677 by @AngeloAscheri: a pool whose host memory import fails gets a shadow copy**, not a zero buffer (#438,
  #628).
- **#662 by @mjungnickel18: `MKW_WB_PAR`**, an opt-in setting that writes back a fence's GPU-written ranges on several
  threads (3-player race on an RTX 3090: -2.0 ms a frame, measured by the author).
- **#652 by @louisdibiasi: the setup validates its saved state** before promoting a staged update.
- **#653 by @louisdibiasi: save backup results are reported in UTF-8**, and **#672 by @louisdibiasi:** unreadable save
  folders are reported as backup failures.
- **#654 by @louisdibiasi: game logs stay apart after a launcher restart.**
- **#666 by @louisdibiasi: both AppImages are restored when Undo fails.**
- **#667 by @louisdibiasi: "Check now" works with automatic updates off.**
- **#668 by @louisdibiasi: the setup emits its events to the launcher in UTF-8.**
- **#669 by @louisdibiasi: crashes in Unicode installation folders are detected.**
- **#673 by @louisdibiasi: mod merges are rebuilt when the linked RomFS changes**, and **#674 by @louisdibiasi:**
  "Original" is only offered for conflicts with an original file.
- **#675 by @louisdibiasi: adding Steam shortcuts reports a partial success**, and **#676 by @louisdibiasi:** the
  selected player stays after a failed removal.
- **#688 by @louisdibiasi: a GPU hang the player closed the window on is no longer a clean end** (#382, #206).
- **#689 by @louisdibiasi: the setup says what a zig cache failure means** (#406).
- **#690 by @louisdibiasi: a test that a failed or timed-out prewarm does not fail the setup** (#404, #546).
- **A package for CPUs without AVX2 (#82, #262):** `mkw-windows-x64-noavx2.zip` runs on SSE4.2 and its setup builds
  the game code for x86-64-v2; the AVX2 box in the README points to it.
- **Keyboard and mouse row (#663):** off, the game ignores them and the cursor stays free.
- **LAN network row (#707):** picks the interface LAN play uses (`MKW_LAN_IP`).
- **RecompLauncher (#706):** `recomplauncher.json` sits at the top of the Windows zip.
- **Less memory in a race on Linux:** textures only the runtime reads leave RAM for a file (`MKW_MEM_SPILL`, peak
  4 637 -> 4 241 MiB in a time trial, frames no worse), and the integer shader variants keep only their words (C heap
  820 -> 640 MiB). `MKW_MEM_SPILL=0` turns the first off.
- **Faster split-screen frames (#610):** the chunks of one submission merge each GPU-written range back once
  (diagnosed by @AngeloAscheri: 775 -> 1175 MiB compared per 60 frames).
- **Descriptor set writes on the recorder thread (#643 by @andreknieriem, who reported it):** 4 players, -2 to -3 ms a
  frame in an in-run A/B.
- **`logs/launcher.log` (#634):** the start screen has its own log and crash handler, so a start screen that stops
  before its window shows leaves something on disk.
- **The launcher window opens within the display's usable area (#633):** on a 4K TV at 300 % it was cut at the
  screen's edges.
- **A frame of a race dumps whole (#630 by @Gag21, who reported it):** `MKW_DUMP_INFLIGHT_MIB` and
  `MKW_DUMP_PNG_MIB` lift the dump caps.
- **`MKW_LOGIC_HZ`:** groundwork for a game logic rate other than 60 Hz; off, with no menu row, and the time trial
  stays at 60 Hz whatever it says.

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage through its `setup/` link, as the start screen runs it (12 threads, game
  1.0.0), in about 9 minutes; its warm-up built all 13 630 shader libraries and compute pipelines (761 compute) with
  none failed.
- The whole setup from the Windows zip (6-thread Windows PC, game 1.0.0) in about 19 minutes.

## 0.1.15

A fix for the Linux AppImage: 0.1.14's setup stopped at `check` for every player, new setups and updates alike.

### Changes

- **The setup from the Linux AppImage stopped at `check` (#632).** 0.1.14 compares the files of the setup's keys
  with the package's list, and the AppImage reaches its tools through `setup/`, a link to its mount, while the list's
  folder was the mount's real path: `ValueError: ... is not in the subpath of ...` on every setup. Both are compared
  resolved now, with a test that runs through the link. Our release check ran the setup through the mount's path and
  missed it; it now runs it through the link, as the start screen does. Windows was not affected.
- **`logs/setup.log` no longer fills with thread stacks** in a healthy setup: the watchdog for a stopped setup
  (#251, #506) now writes them only after two minutes without an event, not every two minutes from the start (a
  12-minute setup carried ~1 000 lines of them, which read like an error).

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage through its `setup/` link, as the start screen runs it (12 threads, game
  1.0.0), in about 10 minutes; its warm-up built all 13 630 shader libraries and compute pipelines with none failed.
- The whole setup from the Windows zip (the 6-thread Windows PC, game 1.0.0); its warm-up built the same 13 630 with
  none failed.

## 0.1.14

Races at 60 fps on AMD cards under Linux (42.6 to 16.9 ms a frame on an RX 6700 XT), trees and bushes that no longer
drop out at random, black textures on Intel Iris Xe and a crash on Vega, the setup that now says when the game files
are gone, finds your copies by itself and checks the free space first (also from Steam's Gaming Mode), the game in
Turkish, every controller's battery, an update that sets itself up while you play, and a first start that builds every
shader library in the setup. New: Steam Big Picture and Gaming Mode start by @AngeloAscheri, Cemuhook motion by
@jony25, the HUD at the screen edges by @simonwjackson, a menu shortcut setting by @SavageCore, a 120 fps frame
generation target by @Hampter588, and the README in German by @andreknieriem. Thanks to @AngeloAscheri,
@simonwjackson, @SavageCore, @louisdibiasi, @andreknieriem, @jony25, @Gael50, @Gag21, @Hampter588, @VictorMerk and
@MarcTheFennec.

### Changes

- **The start screen says when the game files are gone, also in Gaming Mode** (#493 by @AngeloAscheri, #486): a Steam
  Deck player linked the game's `.nup` in desktop mode, the package was no longer there, and Play just closed the game
  with nothing said. The start screen now checks once a second that the RomFS and `exefs/` are there; when they are
  not, Play stays off, the state line reads "Game files not found" and the Game files page opens, saying where the
  setup left them and what brings them back (connect the card or drive, or set up again). A card connected while it
  is open is seen within a second. A missing RomFS is also named in the log. In Gaming Mode, where the start screen is
  skipped, it now opens when the files are gone (by us).
- **Each controller's battery** (discussion #516): the Controls tab lists each player's controller and its battery,
  the start screen adds the first one's to its controller line (every one's when hovered), and a notice says once
  when a battery drops to 15 %. A Switch 2 controller over Bluetooth gives its voltage in three bands, as no curve to
  a percentage is known.
- **The game in Turkish** (discussion #593): 1 162 of 1.0.0's 1 328 game texts and 1 309 of 1.8.0's 1 796 are
  translated (song titles and names stay in English), chosen in Settings > Game > Language. The game's fonts lack
  ğ Ğ ş Ş İ, so the setup composes them into each font's own overlay from its breve, dot and cedilla; the composed
  fonts are kept between setups (24 s to 1 s).
- **Trees and bushes stopped dropping out** (#524): four compute programs reset an append counter from the dispatch's
  first invocation while every workgroup adds to it, and nothing ordered workgroup 0 first, so the scenery lists
  lost entries at random from frame to frame. The first invocation's reset now runs on its own before the rest
  (`MKW_FIRST_STORE`, on by default, `0` turns it off); 11 561 of 11 561 programs stay valid and only those four
  change. Found by nxnative, which measured 50 % of a rebuild lost on Apple GPUs.
- **The replay thread no longer takes a core from a hybrid CPU with few P cores** (#497): on 4 P and 4 E cores
  (12 processors, RTX 3050 laptop) 0.1.13's fast-core pin left the game and its three recording chunks on 3 P cores:
  30 fps in 0.1.12 became 18. A fast core is now taken only when 8 fast processors are left besides it; otherwise
  the last physical core, as in 0.1.12. Not measured on a hybrid CPU here; on the i7-14700F nothing changes.
- **The GPU check's texts in every language, and Windows' own advice** (#621): the start screen says when no GPU here
  can run the game (see #621 by @AngeloAscheri below); its eight texts are now in all 20 languages, and Windows
  players are told to install the latest driver from the card's maker (NVIDIA 510 or newer) instead of being sent to
  Mesa, Debian and Ubuntu.
- **Intel Iris Xe: black textures on 0.1.13** (#540): Intel's Windows driver gives ASTC 8x8 sparse granularity as
  64x64 blocks, as it does for BC, and only BC was converted: an Iris Xe left 524 288 tiles without memory. Any ASTC
  block size is converted now.
- **Setup: a copy made in `copy` mode whose source was deleted sets up again** (#501): the setup repeats the last one
  from its recorded source, and a deleted source stopped it with "moved". The game folder, which already holds
  `exefs/main` and `romfs/`, now stands in.
- **Setup on Windows with a non-ASCII path** (#527): zig prints the player's path in UTF-8 ("Área de Trabalho") and
  it was read as cp1252, which failed the `compile` step. zig's and `mkw --unpack`'s output is read as UTF-8 and
  every tool's output replaces a byte it cannot decode instead of failing.
- **Setup: a dead worker fails instead of hanging** (#506): `gen.py` waited forever for a chunk lost with a worker
  (0 % CPU, nothing but stack dumps in `setup.log`). It now exits with an error, and a compiler crash (ICE) is
  retried once for that chunk, with the head of its error in `setup.log`.
- **The pipeline cache autosave waits for the race to end** (#533, #596): each save copied the whole driver cache
  under the driver's lock, which the replay's fast links wait on: 0.3-1.1 s hitches in a race on a Steam Deck. New
  pipeline keys still go every 2 s and the cache follows at the next menu or load; each save logs its size and times.
  On a GTX 1050 Ti (45 s of race, a 498 MB cache) the 4 saves all came in menus and the load, none in the race.
- **HUD position, translated** (#604, #605): the setting's texts are in every language (by us; see the entries by
  @simonwjackson below).
- **The build is attested** (#541): the release now attests the three packages and `mkw.exe` inside the zip, so a
  player can check with `gh attestation verify` that a file came from this repository's workflow (one antivirus
  engine of 70 flags `mkw.exe` by its behaviour during the setup).
- **60 fps races on AMD GPUs under Linux** (#521 by @AngeloAscheri, #496): amdgpu chose a clock by how busy the GPU
  was, and the race frame keeps it half idle: 500 MHz of 2855 on an RX 6700 XT. The kernel's stable pstate is now set
  on a context of our own, with no root: the race median went from 42.6 to 16.9 ms, the GPU's busy time per frame
  from 19 to 5.3 ms. `MKW_GPU_CLOCKS`: `auto` (default: the peak on a discrete AMD GPU; off on an integrated one,
  such as the Steam Deck or the 660M, until measured there), `peak`, `standard`, `off`. Nothing changes on Windows
  or with other vendors. We set it only while the card is at amdgpu's automatic level, so LACT's or CoreCtrl's own
  setting is never lost (by us); `--probe-gpu-clocks` shows on any GPU whether the driver lowers the clock in idle
  gaps.
- **The frame's threads on a hybrid CPU's fast cores** (#490 by @AngeloAscheri, #480): the frame's threads stay on
  the fastest cores while background work keeps the efficiency cores. On an i7-14700F, in-run A/B: -6.3 ms a frame
  (means), B faster in all four runs; the race's heavy first seconds go from 27-30 to about 20 ms. `MKW_FAST_CORES`
  is on by default on Linux with a hybrid CPU that has 8 fast processors to spare, off elsewhere (Windows stays off
  until measured there); `0` turns it off (follow-up #497 by us above).
- **`vk submit` and `vk present` run with the frame's threads** (#584 by @AngeloAscheri): they started on the replay
  thread's own processor. A part's wait for its `vkQueueSubmit2` falls from 34-39 to 11-13 us. `MKW_SUBMIT_APART`
  is on by default (`0` keeps the old placement). The frame did not move on the RX 6700 XT at its 60 fps cap; the
  gain is expected on a CPU-bound machine, not measured.
- **Course loads: the ASTC alpha scan and the texture deswizzle on worker threads** (#581 by @AngeloAscheri): in a
  Grand Prix load the alpha scan on the replay thread goes from 215 to 138 ms and the deswizzle of 1.1 GiB of larger
  textures from 139 to 77 ms, with the same images; the race itself is unchanged. `MKW_TEX_PAR=0` starts no workers.
- **The shadow write-back compares 64 bytes at a time** (#612 by @AngeloAscheri): the byte merge of what the GPU
  changed took 2.6 ms of every frame in a 2-player race on an i7-14700F. With AVX2 masks and whole-run copies it is
  1.5-1.7 ms and the frame gains 0.52 ms (the 60 fps cap hides the rest). `MKW_MERGE_SIMD=0` keeps the old loop.
- **Setup finds your copies in the usual places** (#514 by @AngeloAscheri): Steam's Gaming Mode has no file dialogs,
  so a player with only a controller could not choose the copy. The start screen now lists the `.nup`, `.nx` and
  loose copies it finds in Downloads, Desktop, Documents, Games, EmuDeck's Emulation, Steam's Proton prefixes and
  `/run/media`, `/media` and `/mnt` (on Windows, the profile's folders and each drive's root), with version and path,
  one button each; the first is chosen, so Set up is one press away (the first of a known version, by us).
- **Add to Steam for Big Picture and Gaming Mode** (#518 by @AngeloAscheri): the shortcut gets library art drawn in
  the start screen's look (600x900 capsule, 920x430 wide capsule, 1920x620 hero, logo, icon) instead of a grey tile,
  the button is also on the card offered after the setup, and adding again from another program path replaces the
  shortcut instead of doubling it.
- **Big Picture and Gaming Mode: the game starts straight in** (#525 by @AngeloAscheri), fullscreen and with the
  controller working: the start screen was asking for one more Play, the game opened in a window and the controller
  did nothing. `MKW_START_SCREEN` (Settings > General: Automatic, Always, Skip; default Automatic) skips the start
  screen when Steam started the game, unless it has something to do or say (files not set up, a setup to repeat, a
  code mod to build, a fatal error, or View/Select held in the first 400 ms). On a Wayland desktop the game uses
  X11 so Steam can hand it the controller; we keep native Wayland when a display is in HDR (`MKW_STEAM_X11`, by us).
- **Free space is checked before the RomFS copy** (#519 by @AngeloAscheri): 21.9 GiB in 206 202 files for 1.8.0 plus
  about 3 GiB for the first build. A drive that filled half-way (a 64 GB Deck, a full SD card) failed in English
  after up to 20 GiB. The setup now says in the player's language what is needed and what is free, and suggests
  "Use it where it is".
- **An Xbox controller's sticks get Microsoft's own dead zones** (#523 by @AngeloAscheri): an Xbox Elite 2 through
  `xone` came to rest at 11-21 % and the course select's cursor kept moving. Xbox 360 and One/Series pads now get
  24 % and 26.5 % by default (`MKW_STICK_DEADZONE` still wins; every other pad and Steam's virtual gamepad keep
  8 %). The slider shows the open pad's own default while unset (by us).
- **Audio resamples to the rate the device really drains** (#553 by @AngeloAscheri, #544): a device pulling 44.1 kHz
  while the game wrote 48 000 a second dropped about 8 % of the blocks (102 overruns in 10 s). The rate is measured
  every second and the ratio corrected up to 1 %: with a skewed device, 19-20 overruns, all before the first
  estimate at 5 s, then none. The prefill now covers the device period and SDL's whole request, and underruns are
  logged (by us).
- **The first recording chunk no longer gets a depth target in the wrong layout** (#556 by @AngeloAscheri): one
  validation error in a Grand Prix run, three times, on the race's depth target.
- **Setup shaders and prewarm** (by us): the setup now builds the shader libraries of every vertex and fragment pair
  in the copy and every compute pipeline (753 prewarmed on a Windows PC, 0 left to a dispatch, 18 before; #500), so
  a new place no longer skips draws while its libraries compile. The alpha test reads its reference from the support
  buffer, so its fade steps are no longer pipelines of their own. The prewarm reads one `shaders.pack`: 24.0 to
  2.0 s on the Windows PC with a cold file cache, and the guest starts 27.2 to 11.4 s after the process. Programs
  only the prewarm read are released after it (745 to 417 MiB resident on a 660M). A compute program loaded by key
  keeps its resource table (on a GTX 1050 Ti one dispatch looped 65 536 times: 403-466 ms a frame in the character
  select, 15-17 ms now).
- **An update is set up in the background** (by us, discussion #429): the download no longer replaces the game
  folder at once. `prepare.py --next` sets it up in `setup-next/`, at low priority and with half the memory, Play
  stays the first button and works all along, and the card offers Restart with it. Its warm step runs there too
  (it was 106 s at the first start on the Windows PC). The update's shaders step runs beside generate and compile,
  and the swap waits 10 s instead of 18; 0.1.13 to this version on the 6-thread Windows PC: 390 to 329 s, Linux
  284 to 255 s. The compiler's key leaves out its folder and the host, so an update on Linux or a kernel update no
  longer compiles all ~360 chunks again (a 0.1.13 object is reused). `MKW_UPDATE_API` asks another server for the
  latest release, to try an update before it is released.
- **A faster first setup** (by us): the game's chunks compile on LLVM's own clang with zig's `-cc1` line (a 3.5 MB
  chunk 6.9 to 4.75 s on the 6-thread Windows PC), the translation of the 11 561 shader programs goes from 366 to
  140 s on 12 threads (`glslc -O0`; the frame's GPU time stayed 19.5 to 19.2 ms on a GTX 1050 Ti), `pack.py` reads
  on 16 threads (29.3 to 17.1 s), and `setup.log` gives each tool's time and each step's CPU, also on Windows.
  `MKW_SETUP_CPU=v2` builds the game code for x86-64-v2 for CPUs without AVX2 (#262): FMA3-less CPUs get a correctly
  rounded fma; not yet measured against v3.
- **Racing wheels without a gamepad mapping work as a controller** (#488, by us): SDL knows the MOZA R3/R5 as wheels
  but guesses no mapping, so the game never saw them. The wheel axis goes to the left stick, the first buttons to
  A/B/X/Y, shoulders, Minus, Plus and the first hat to the D-pad; pedals are unmapped, and a `gamecontrollerdb.txt`
  in the game folder is read for them.
- **Knockout Tour's checkpoint rainbow covers the whole width at 21:9** (#425, by us), on 1.0.0 and 1.8.0.
- **Mods can ship native plugins** (by us): a mod's `plugin/*.so|dll` is loaded before the game code with a
  versioned API (overrides by symbol or address, `on_game_loaded`, notices and an overlay); the Mods page warns that
  the mod runs native code. A code request for a number gets an on-screen number pad (D-pad or stick and A, B deletes,
  Plus confirms; also the mouse and keys).
- **The start screen's GitHub and Discord marks** (by us): two icons, lit on hover, replace the GitHub text link.
- **`GetThreadCoreMask` never reports a core outside the thread's mask** (#343 by @Gael50): the game's network
  thread copies its `(core, mask)` pair and `SetThreadCoreMask` refuses a core outside the mask; a thread given
  `SetThreadCoreMask(-1, 0x4)` read back `(0, 0x4)`. It now reads back the ideal core the game set, `-1` there, as
  the console does (the guest's own ideal core rather than our scheduler's hint, by us).
- **LAN play over a VPN** (#345 by @Gael50): `MKW_LAN_PEERS` in `mkw.ini` lists the other PCs for a network with no
  broadcast, such as Tailscale; tested by NoxiousGit with 3 races over Tailscale on two PCs. The 0.1.13 notes already
  listed it, but its code merged after that tag.
- **Character select on a Radeon RX 570 on Windows** (#560 by @VictorMerk): stippled transparent panels
  and broken rounded edges around the character-selection cards, caused by dynamic alpha-to-coverage on Ellesmere
  (`0x67df`) with AMD's Windows driver. Alpha-to-coverage alone is now baked into the pipeline on that GPU;
  `MKW_VK_DYN_A2C=0` picks static and `=1` restores dynamic for comparing.
- **Radeon Vega 7 and older GFX9 on RADV: crash at frame 150** (#385 by @MarcTheFennec): a texture resolving as slot
  337 killed the process inside `vkCreateImage` (an assert in Mesa's addrlib for a block-compressed 3D texture with
  mips). Those images are now made without COLOR_ATTACHMENT, and the usage query's extent, mip, layer and sample
  limits are checked. Confirmed by the reporter on a Vega 7.
- **Window size in pixels on Windows with display scaling** (#575 by @Gag21): at
  125 % scaling a `window_size = 2560x1440` opened at 2048x1152; it now divides by the pixel density, not the display
  scale.
- **Straight to works on a player's install** (#572 by @Gag21): Settings > Hacks > Straight to (`MKW_QUICK_RACE`)
  waits for the game's phases, named by a table only a source checkout made. The setup now writes it from
  `exefs/main` (285 phases on 1.8.0, about 1 s) (an optional table, by us).
- **Setup on Windows defaults to llvm-mingw's clang when there is no `cc`** (#529 by @Gag21): the shader spec step
  failed with a source checkout and no compiler on `PATH`.
- **Source builds detect the game's version** (#585 by @SavageCore, #619 by @SavageCore):
  `make build` and `make generated` pick `build/generated` and the patch list from the exefs version (1.0.0 or
  1.8.0), and `build.py` fails early when the layout does not match; `--out` and `--patches` given by hand no longer
  trigger the detection (duplicate imports fixed by us).
- **Menu shortcut setting with a Guide button option** (#579 by @SavageCore, #563, #613 by @SavageCore): a setting
  for the button that opens the menu, with a dim note under the description pane; the Xbox Game Bar note is in its
  help text.
- **The overlay opens on Continue** (#587 by @SavageCore, #577, #611 by @SavageCore): opening the menu focused the
  first setting, so an accidental D-pad press retuned it. Continue is focused instead, and its description pane is
  cleared while Continue or Quit has the cursor.
- **Xbox battery on Linux with the `xone` driver** (#583 by @SavageCore, #623 by @SavageCore): SDL reports it as
  unknown, so the Controls tab and the start screen showed nothing. The sysfs level band is read instead, shown as
  High, Medium or Low (never a percent), matched by Xbox order (with a non-Xbox pad as player 1 it looked up another
  pad's); the help text names both sources in all 20 languages.
- **Cemuhook / DSU motion for gamepads without a gyro** (#535 by @jony25, discussion #435): a pad in XInput mode can
  have its gyro and accelerometer read from a local DSU server (DS4Windows, BetterJoy, PadForge) so motion steering
  and tricks work. Settings > Controls (`MKW_DSU`, off by default); `MKW_DSU_SERVER` (`127.0.0.1:26760`) and
  `MKW_DSU_SLOT` are in `mkw.ini`. Its own thread, with CRC32-checked packets, never the game's.
- **A 120 fps output target for frame generation** (#491 by @Hampter588): validated without game files or a GPU run;
  not measured in a race.
- **Audio voice updates stay tied to their input slots** (#495 by @Hampter588): an unused voice record can be all
  zero, including its ID, so every one of them reset playing voice 0 instead of its own slot; filter updates also
  hit the ID, not the slot. May contribute to audio dropouts; not claimed to fix the reported movie-audio cuts.
- **1.8.0's picture takes the window's shape** (#601 by @simonwjackson): 1.8.0 sized its
  render targets from the display object, so a window that is not 16:9 got a 2560x1440 picture stretched on one axis:
  2x horizontally at 32:9, 1.28x vertically at 2448x1848. The game now renders the rows or columns the window shows
  (2560x1934 at 2448x1848, 3414x1440 at 21:9, 5120x1440 at 32:9), which costs +34 %, +33 % and +100 % pixels at
  original resolution; `MKW_DISPLAY_PATCH=0` keeps the stretched picture.
- **Character and kart lists on wider outputs** (#602 by @simonwjackson): on a window wider than 16:9 1.8.0's
  character and kart select showed a hard vertical seam at the list's left edge. The two capture masks now sample the
  backdrop under themselves.
- **Race and pause prompts keep their shape** (#603 by @simonwjackson): on 1.8.0 with a window that is not 16:9, the
  "Photo Mode" prompt box was 15.59 wide against its height at 5120x1440 and 5.80 (squashed) at 2448x1848; they now
  sit in the same corners with the 16:9 shape.
- **HUD position** (#604 by @simonwjackson): Settings > Screen > HUD position (`MKW_HUD_POSITION`), **off by default**
  (16:9 area): with Screen edges, the 1-player race HUD of game 1.8.0 goes to the screen's edges and corners (item
  slot top-left, coins and lap bottom-left, place bottom-right, the Time Trial timer top-right, the minimap at the
  right edge).
- **HUD position on every 1.8.0 screen** (#605 by @simonwjackson): with the setting still off by default, a reviewed
  table of 1.8.0's layouts puts the HUD pieces and the menus' chrome of every 1-player screen at their edge (the
  loading bands, the cup and cc band, the face, character and kart select footers, the Knockout Tour, battle, free
  roam, mission, spectate, replay and photo mode pieces) while lists, grids, 3D previews and dialogs stay in the
  middle.
- **The start screen's GPU check** (#621 by @AngeloAscheri): with no GPU able to run the game (Vulkan 1.3, three
  extensions, graphics and compute queues), the window closed at its first frame after a setup of many minutes: the
  case of Debian 11 and Ubuntu 20.04 with their own Mesa (Vulkan 1.2). The start screen now reports each GPU's
  Vulkan version, driver and what it lacks, with a card on the Game files page, and warns about a processor-only
  renderer (llvmpipe) before the setup and Play.
- **Linux x86_64 AppImage draws through Wayland again** (#620 by @AngeloAscheri): the AppImage's SDL had no Wayland
  backend (the Wayland scanner aborted in the build), so every Linux release up to 0.1.13 drew through Xwayland, and
  a session without it could not open the start screen at all ("the game files are not set up").
- **Update on AArch64 Linux** (#492 by @louisdibiasi): `update.py fetch` tried to open the AArch64 AppImage as a
  Windows zip and exited with "File is not a zip file"; both Linux targets now take the AppImage path.
- **Linked RomFS refreshed after setup** (#499 by @louisdibiasi): after setting up with a `.nup` kept outside the
  installation, installing a mod in the same session failed with "is not the game's RomFS".
- **Backups made in the same second** (#565 by @louisdibiasi): two backups of one player within a second overwrote
  each other.
- **Spaces in imported mod names** (#566 by @louisdibiasi): the Mods page stopped the name at the first space.
- **Mod import in UTF-8** (#567 by @louisdibiasi): on Windows with cp1252 output the importer could emit bytes the
  launcher cannot decode.
- **Truncated `shortcuts.vdf`** (#568 by @louisdibiasi) and **missing Steam profiles** (#616 by @louisdibiasi): Add to
  Steam reports an error instead of exiting silently or finding no `userdata`.
- **Switching versions from a loose RomFS** (#569 by @louisdibiasi): a shared file of equal size but other contents
  was kept from the old version; equal-sized files are now compared.
- **A failed staged promotion is rolled back** (#570 by @louisdibiasi): the live installation is restored (our
  first-version backup recovery was dropped, by us).
- **Bounded copy discovery** (#571 by @louisdibiasi): one directory could give more than the 16-result cap or keep
  scanning past the deadline.
- **Lazy pool backing failures are counted** (#574 by @louisdibiasi, #438, #562): the memory census now counts them
  (923 on the AMD log of #438); the rendering cause of #562 is still open.
- **A failed source scan no longer deletes files** (#614 by @louisdibiasi): files missing from a skipped directory
  were treated as stale and removed from the installation.
- **Interrupted package downloads** (#615 by @louisdibiasi): a connection reset reports the failed fetch and removes
  the partial file.
- **Discovered dump paths in UTF-8** (#617 by @louisdibiasi): an accented path reached the launcher with invalid
  bytes and a Chinese name stopped discovery on Windows.
- **Damaged GameBanana cache entries** (#618 by @louisdibiasi): a truncated entry made the Mods page fail every time
  until the cache expired.
- **README in German** (#484 by @andreknieriem, "Deutsch" in every language bar): the button and menu names are the
  German start screen's own.
- **Pipeline cache autosave interval** (#596 by @andreknieriem): `MKW_PIPE_AUTOSAVE_S` (default 20; `0` never while
  running). On a Steam Deck LCD, 9 of 17 default runs had a hitch over 300 ms after frame 1500 (15 hitches) against 0
  in 3 runs with `0`; three runs are not a proof (our fix #533 above makes the wait automatic, by us).
- **1.8.0's run checks** (#487 by @AngeloAscheri): the NVN2 procs new in 1.8.0's SDK are never called, its 11 604
  shader stages translate, and the c24 push constants are passed. Documentation only.
- **Race measurements on a hybrid CPU** (#489 by @AngeloAscheri): the i7-14700F and RX 6700 XT numbers, and two test
  defaults that mislead on a discrete card. Documentation only.
- **Dependabot grouped updates** (#629 by @app/dependabot): numpy 2.5.5 and cogapp.
- **Smaller**: `MKW_STEAM_X11` is a known key of `mkw.ini`, and the X11 switch from Steam is skipped with HDR on;
  the audio underruns of #544 are logged without `MKW_TRACE`; the Xbox pad's own stick default shows on the slider
  (#523); `MKW_REPLAY_PREWARM` makes `MKW_PIPE_SYNC` default to 0, so the replay's prewarm switch is
  no longer silently skipped; the 1.8.0 setup follow-ups of the merged PRs (#572 optional table, #579 note length,
  #596 strict value, #566 names of 64, #560 `MKW_VK_DYN_A2C` known in `mkw.ini`).

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage (12 threads, game 1.0.0) in about 12 minutes; its warm-up built all 13 630
  shader libraries and compute pipelines (761 compute) with none failed.
- The whole setup from the Windows zip (the 6-thread Windows PC, game 1.0.0) in about 15 minutes; its warm-up built
  the same 13 630 with none failed.
- #596's autosave on a GTX 1050 Ti (45 s of race): its 4 saves came in the menus and the load, none in the race.


## 0.1.13

Terrain, roads and trees that drew black on Intel Arc cards, the game's own sharpening and anti-aliasing passes now
getting their values (#423 by @AngeloAscheri, #485 by @FIocker), Automatic frame rate picking 60 or 30 frame by frame
again, race frames recorded in parallel by default (split screen too), a 4 GB card that no longer draws a dark band, a
memory leak that lost the GPU in the title's demo loop, and the split-screen view that drew with the other player's
culling. New: Vert+ for tall windows by @simonwjackson, Discord
Rich Presence by @jony25, Classic VS by @andreknieriem, LAN play over a VPN by @Gael50, and a Windows release built on
Windows itself by @Elenedeath. Thanks to @AngeloAscheri, @FIocker, @VictorMerk, @SavageCore, @simonwjackson, @jony25,
@andreknieriem, @Gael50, @Elenedeath and @guillo1990.

### Changes

- **Intel Arc: ground, roads and trees no longer draw black** (#14, #64, #181, #183, #276, #337, #355, #368, #475,
  #476): Intel's Windows driver reports the sparse block of a compressed format as 64x64 blocks, where NVIDIA and
  Mesa report 256x256 texels (the same 64 KiB). Read as texels, every block took 16 times the tile slots: an Arc B580
  left 1 048 576 terrain tiles without memory against 32 768 on an RTX 3050. The size is now converted to texels.
  Not run on an Intel card here: the reports' logs are the evidence.
- **SMAA's search steps again, 13 ms a frame less** (#485 by @FIocker): the game pushes its constants (`1/w, 1/h, w,
  h`) once, naming the vertex stage, and 1.0.0's anti-aliasing chain (edge detection, blend weights, neighbourhood
  blending) reads them in its fragment shaders too, which saw zeros: the blend-weight pass then searched every edge
  pixel to its end, 13.1 ms of GPU per frame at 2560x1440 on an RTX 5090 and a game at 0.69-0.89x. A graphics push now
  reaches every graphics stage: 0.99 ms and 1.00x, with smoothed edges as on the console. Photo mode's compute push is
  unchanged.
- **The upscale pass gets its constants: sharp, uncropped picture** (#423 by @AngeloAscheri): the calls with which the
  game hands constants to the driver's bank c24 were dropped, so five programs read zeros. The fullscreen upscale pass
  sampled a cropped region, and every docked-mode frame on 1.8.0 was enlarged and blurred; `MKW_PUSH_CONST=0` brings
  the zeros back for comparing.
- **Automatic frame rate picks 60 or 30 frame by frame again** (#442, #446, #436, #448, #427, discussion 432): 0.1.12
  held one whole interval, so a PC at 40-55 fps sat at 30 and came back to 60 only after two seconds under 14.2 ms,
  or ran slowly at a fixed 60. The game's own choice (1 or 2 per frame, as on the console and in 0.1.11) is back while
  30 fps fits; 20 and 15 apply only below 30 and in races.
- **Automatic keeps its interval through stalls** (#461 by @andreknieriem): a stall (a frame past 133 ms after frames
  that fitted) sent Automatic to 15 fps for up to a minute, as on a Steam Deck with two players (interval 3 at full
  speed); a stall now moves nothing for up to 20 s.
- **A full 4 GB card no longer draws a dark band** (#443): a chunk of the game's physical memory that found no video
  memory stayed empty, and what the game placed there drew wrong (a dark band on the road that follows the kart on an
  RTX 3050). After freeing memory and retrying, it now takes any memory type, as sparse tiles do.
- **The title's demo loop no longer loses the GPU** (#468 by @AngeloAscheri): 1.8.0 makes its shadow map again at a
  new place in the buffer pool at each scene, and every released copy overlapped the next and was kept: 10.3 GB held
  until amdgpu ran out of memory and the device was lost after 190 s (7.3 GB after 60 s in a two-player race with
  default settings). A released texture a later image was written over now goes; the demo loop ran its full 415 s.
- **Split screen: each view draws with its own culling** (#430): both players' culling blocks, which share buffers,
  ran before the first view, so every view used the last one's: a parked player 1 lost the crowd and grass the far
  player 2 no longer saw. The two queues' work is ordered by their event waits by default (on a GTX 1050 Ti, 14.8
  against 13.8 fps; `MKW_QUEUE_WAITS=0` turns it off, +3.1 ms a frame on a Radeon 660M without it).
- **Race frames are recorded in parallel by default, split screen included** (#449): with 6 or more physical cores
  (`MKW_REPLAY_PAR`; `=0` turns it off, `=1` forces it) the replay records the frame's big submit in chunks on several
  threads. The replay thread records the first 256 draws itself while the chunks are cut, so the GPU starts 1.5-2.4 ms
  after the game's last submit, as without chunks, instead of 5.4-6.3 ms (+0.28 ms a frame left in one player on an
  i5-8400 with a GTX 1050 Ti, within noise). Where the recording holds the frame it is about a quarter shorter, and
  two-player frames, which used to stay serial, are chunked again: 33-40 to 25-27 ms of recording. Below 6 physical
  cores it stays off (a Steam Deck lost 25.4 to 22 fps in two players: the chunks took the game's CPU).
- **Water courses bounce and trick again** (#441 by @SavageCore, #410, #163, #433): a compute pass wrote the water's
  collision height map to the image only, never to the game's memory, so the CPU physics read a flat road while the
  GPU showed waves. Its writes now reach the game's memory at the fence.
- **Photo mode on game version 1.8.0**: its last step, a compute program that scales the picture to 3840x2160, read
  zeros for its pushed constants and wrote black at 1440 lines (#384, #423 and the compute push by @AngeloAscheri);
  and leaving photo mode in a race crashed (#440) because the second buffer pool had no room for its own shadow map,
  which it now counts (about 96 MiB more RAM; not yet confirmed in a race).
- **The setup survives more machines**: zig's caches go inside the game folder and are kept between setups, where a
  `/home` on one file system still failed with a cross-device rename (#439); a generated C file with NUL bytes is
  generated again instead of failing every retry (#434); the exefs step runs again when its copy has no `main`
  (#419); a Windows certificate store Python cannot read no longer stops the downloads (#456); and a new patch set no
  longer recompiles the game's 359 chunks (9 min on a 6-thread Windows PC).
- **Window mode fills screens taller than 16:9 with Vert+** (#450 by @simonwjackson, 1.8.0 by us): the 16:9
  horizontal field of view is kept and more shows vertically, controls fit without stretching and full-canvas
  backdrops cover the added height. On 1.8.0, where the game's output ignored the window at original resolution, the
  output now follows it and keeps the picture's shape.
- **Discord Rich Presence** (#455 by @jony25): while the game runs, the player's Discord profile shows it, the time
  played and the phase (menus, a race, Grand Prix, Time Trial, Battle...) with the game's own course names in English,
  through Discord's local pipe with no library; without Discord the game never waits. Off by default, as the player's friends see it:
  Settings > General.
- **Classic VS** (#452 by @andreknieriem): Settings > Hacks, off. Every VS race laps on one course, as Classic Grand
  Prix does for cups.
- **LAN play over a VPN** (#345 by @Gael50): a VPN such as Tailscale carries no broadcast, so the LAN lobby never
  found the other PCs. `MKW_LAN_PEERS` in `mkw.ini` lists them (addresses or names): the lobby's broadcasts also go to
  each one, the LAN address is the one on the route to the first, and Tailscale's /32 gets its whole 100.64.0.0/10
  range as the mask. Still local network addresses only. Tested by NoxiousGit: 3 races over Tailscale on two PCs.
- **The replay thread pins itself to a fast core on hybrid CPUs** (#480 by @AngeloAscheri): the thread that records the
  race frame's big submit sat alone on the last physical core, which on an i7-14700F is an efficiency core (4.2 GHz
  against 5.4): +4.0 ms a frame. It now takes the last of the fastest cores (-2.5 ms against unpinned), and the other
  threads get every processor but that core's (AMD's SMT siblings are not numbered together on Linux).
- **UI images without a faint box on GPUs without ASTC** (#464 by @AngeloAscheri, #397): alpha 0 comes back exact when
  textures are re-encoded as BC7, so the lighter rectangle behind the Grand Prix "OK" banner and the cc badges is gone.
- **Radeon RX 570 and older AMD: black paving, grass and buildings** (#458 by @VictorMerk): texture-array sampling,
  integer image types, cube compatibility and wide-subgroup semantics fixed on the tested RX 570.
- **Vulkan teardown and sparse mips** (#459 by @VictorMerk): private sparse mip backing starts zeroed (it showed old
  GPU bytes), and the Vulkan objects are released in order before shutdown (zero validation errors on the RX 570).
- **Replays keep what the screen showed** (#422 by @AngeloAscheri, #447 by @AngeloAscheri): captures saved for testing keep RGB10A2
  presents and decoded ASTC images.
- **The controller reaches every button of the start screen again** (#418 by @guillo1990): since the dark start
  screen, a controller or the arrow keys only reached Play and the profile chip.
- **Windows release built on Windows itself** (#396 by @Elenedeath): `build.py`, `windeps.py` and `dist.py --target
  windows` run on Windows, without Linux, WSL or Wine.
- **CI actions at their latest majors, Dependabot grouped** (#444 by @SavageCore, #453 by @app/dependabot): fewer PRs,
  merged once every CI job is green.
- **Spanish (Latin America) corrected by a native speaker** (#421 by @AngeloAscheri).
- **Smaller**: `ASTC_BC7`, `ASTC_BC1` and `QUEUE_WAITS` are no longer logged as unknown keys of `mkw.ini` (they worked);
  a link to the project's GitHub page on the start screen (#420); `vkCreateInstance failed (-9)` is a
  known error with its wiki section (#426); the setup's warm-up writes `logs/warm.log`; frame captures work on Windows.

### Tested

From the packages Actions built for this tag, before publishing:

- The whole setup from the Linux AppImage (12 threads, game 1.0.0) in about 16 minutes, its warm-up to the end without a
  fault.
- The whole setup from the Windows zip (the 6-thread Windows PC, game 1.0.0) in about 25 minutes, its warm-up to the
  end without a fault.
- #485 replayed on a race capture (RADV): 0 validation errors, the images the same as without it (largest difference
  0.0003). The 1.0.0 SMAA cost is the author's measurement on an RTX 5090, not repeated here.

## 0.1.12

A new start screen and settings by @ViniciusStanula; 20 and 15 fps at the race's real speed, Low latency and frame
generation that splits the screen's refreshes evenly; a second fix for NVIDIA's "instruction pointer invalid" crashes,
with one part by @Elenedeath; Classic Grand Prix, faster audio and Steam Deck fixes by @andreknieriem; the Windows
setup sized by the PC's real memory by @fraustiz; and fixes for the setup's shaders step (cause found by @Talaric0),
the minimap on AMD (diagnosed by @elenotrindade) and game version 1.8.0 (photo mode, Thai, LAN play, button icons).
Thanks to @ViniciusStanula, @andreknieriem, @Elenedeath, @fraustiz, @SavageCore, @Talaric0 and @elenotrindade.

### Changes

- **The start screen's main page, with the update at the top right** (#357 by @ViniciusStanula): the profile that
  plays is a chip beside Play (it opens Profiles) instead of a menu row, the first controller SDL sees sits under
  Play — with how many more, and a click through to Controls, refreshed when a pad is connected or removed — and the
  update is offered as a card in the upper right with the release, the size in use, Update and What's new. The
  desktop shortcut is offered once after setup instead of taking a menu entry, and the game files' state at the
  lower left names the version the last setup installed.
- **Settings in five tabs plus Advanced and Hacks** (#358 by @ViniciusStanula): the eight tabs become Screen,
  Graphics, Sound, Controls and General, with Game and Menu folded into General (both languages, LAN play, the update
  check) — every row kept its setting, only where it lives changed. Graphics opens with the Quality preset and the
  four rows it sets hanging under it, then a Resolution group and a Performance group, and the FSR sharpness row is
  greyed out unless the scaling is AMD FSR 1. The row described on the right is the one the player used last, the
  mouse's or the cursor's, never both; the start screen's rows show a changed value with a dot instead of the
  default and "after restart" notes (nothing there needs a restart), and Graphics gains **Auto-set**, the best preset,
  resolution and FSR for the card and screen in use, only when the player asks for it — the defaults stay the
  console's — with an Undo.
- **The Game files page follows what is installed** (#359 by @ViniciusStanula): with nothing set up it is three
  numbered steps — the player's copy, how its RomFS is kept as two cards saying what each costs, then Set up with the
  folder it installs to — and once installed a card of what is there (game version, the port version that set it up,
  how the RomFS is kept, the copy and the folder) with the steps folded under Set up again. A failed setup gets a red
  card above the steps with the reason, Try again (the steps already done are kept) and the log folder.
- **A Tools page on the start screen** (#360 by @ViniciusStanula): Back up saves zips the profile into the game
  folder's `backups/`, Add to Steam puts the game in every Steam user's `shortcuts.vdf` (the same executable
  replaced, never doubled), Undo update brings back the version the last update replaced (the files it replaced are
  kept for it), and Report a problem copies the system's details to the clipboard and opens the bug form. The
  scripts run off the UI thread, one job at a time. The start screen's 64 new texts come in all 20 menu languages.
- **The Windows setup sizes its jobs by the PC's memory** (#416 by @fraustiz): it read the memory size from
  `/proc/meminfo`, which only Linux has, so every Windows PC was taken for one with 8 GB (a 24-thread PC with 31 GB
  logged `machine: 24 threads, 8.0 GB, 9 compile and 6 generate jobs, win32`). The size now comes from Windows
  (`GlobalMemoryStatusEx`). With it alone, 24 generate workers held 26.6 GB (1.1 GB each, 0.42 on Linux) and left
  0.13 GB free, so a Windows generate worker now counts 1.2 GB, and on every system the jobs also fit in the memory
  free when the setup starts: 17 compiles and 7 generate workers on that PC, the setup in 222 s instead of 300 s.
- **NVIDIA "instruction pointer invalid": the particles' integer abs** (#395 by @Elenedeath, #22): NVIDIA's shader
  compiler mis-compiles an integer `abs` of a small select result followed by an add or xor, and the GPU jumps to an
  invalid address; in 1.8.0 it hits the title screen's and the Souk's particle programs on their first draw. The
  translator now writes that `abs` as `x * ((x >> 31) | 1)`, the one form the driver does not turn back into it
  (bit-exact for every 32-bit input). It goes with the second fix below.
- **LAN play on game version 1.8.0** (#394 by @Elenedeath, #309): 1.8.0's patch table had no `lan` set, so its title
  menu kept Wireless Play (the console's radio, which a PC does not have) and picking it ended in 2203-0022, the game
  never asking for a local network. The set is ported, and with LAN play on the menu opens with LAN Play chosen, as
  on 1.0.0.
- **Classic Grand Prix** (#402 by @andreknieriem): a new switch in Settings > Hacks (`MKW_CLASSIC_GP`, off). With it
  on, every race of a Grand Prix cup is laps on one course: the intermissions, one lap on the road to the next
  course, become that course for its laps (Mushroom Cup: Mario Bros. Circuit, then Crown City for 3 laps, and so on).
  Knockout Tour is left as it is. Turned on during play, it applies to races started after its scan (a few seconds).
- **Audio decodes each sample once** (#331 by @andreknieriem): a DSP-ADPCM voice decoded each sample about three
  times; now about once, 24 % fewer cycles in the mixer. Two errors in the history carried from one buffer to the next
  (at a buffer change, and at a pitch above 1) are fixed along the way, checked against an exact decode.
- **Dynamic state recorded only when it changes** (#349 by @andreknieriem): the 12 to 18 dynamic-state commands of a
  draw were recorded again after every pipeline bind; now only the ones whose value changed, 10.6 % fewer Vulkan calls
  on a Steam Deck's Grand Prix (no measurable change in frame time there, which the replay thread bounds).
- **Out of video memory for a pool chunk, memory is freed first** (#326 by @andreknieriem): on the Steam Deck (1 GB
  carve-out) a pool chunk that found no video memory failed outright; it now frees idle textures and waits for the
  GPU, as an image already did, and tries again (a wait of 1.9 ms at the median and 17.5 ms at most on the Deck).
- **The GPU hang report comes before amdgpu resets the GPU** (#327 by @andreknieriem): on the Steam Deck the kernel
  resets a GPU job after 5 s (SteamOS's `amdgpu.lockup_timeout`), as soon as the report of #297 was due, so three hangs
  ended with no line in `mkw.log`. On amdgpu the report now comes after two fifths of that timeout (2 s on the Deck);
  an unset or unavailable kernel timeout uses 1 s (the documented default has been as short as 2 s), elsewhere it stays
  at 5 s, and `MKW_GPU_HANG_MS` sets it. Each stuck episode reports once, not only the first, and one the GPU finishes
  after all says so ("it was slow, not hung").
- **"Straight to" a Grand Prix** (#348 by @andreknieriem): Settings > Hacks > Straight to gains Grand Prix (24 karts,
  through the menus by phase, skipping the course's flyover), beside time trial and free roam.
- **Makefile shortcuts** (#362 by @SavageCore): for building from source, `make build`, `check`, `dist`, `appimage`,
  `windows` and `clean` run the commands `tools/build/README.md` documents (`make help` lists them).
- **The Steam Deck renders the race at 720 lines** (#317 by @andreknieriem): the Deck's picture is 1280x720 on its
  screen, but the 3D scene still rendered at the console's docked 2560x1440. @andreknieriem measured it on a Deck: those
  passes took 16 of the GPU's 42 ms a frame. The Deck's profile now sets Resolution to 720, and races went from about
  36 to 24 ms a frame. The menu or `mkw.ini` still pick another one (a Deck on a TV, for instance).
- **The start screen says how the last game ended**: when it stopped with a known problem, it names the issue that
  follows it (no need to report it again) or the release that fixes it; an unknown error gets a button to the bug
  form, asking for `logs/mkw.log`.
- **20 and 15 fps, at the race's real speed, and Low latency**: Settings > Graphics > Frame rate gains 20 and 15, and
  Automatic now drops to them (it stopped at 30) when frames take too long, so a slow graphics card no longer plays
  the race in slow motion: at 15 the time trial's clock runs at 0.998x real time and the karts drive as at 60. With
  Frame generation at 2x, 15 fps shows as 30. New **Low latency** (on): the game used to prepare up to two frames
  ahead of the screen; now it starts each one only as early as its work needs, measured frame by frame. On a Radeon
  660M at 15 fps a controller read reached its frame's display time in about 115 ms instead of 200. 20 and 15 apply
  only in races: menus and loading screens go at 30 at most, as on the console, and a cup's opening movie plays at
  60 from its first frame, so it can always be skipped (opened at 30 or 15 fps it was not skipped in 7 of 9 runs).
  Frame generation pauses while a movie plays: the movie keeps its own rate instead of repeated frames. At 15 fps
  with 2x the made frame and the game's now go out evenly, 33 ms apart (they went 25 and 42 ms apart), and the full
  performance overlay shows the game's frames and the screen's ("20/40 fps") instead of only the game's.
  Frame generation's **Automatic** now makes only as many frames as split the screen's refreshes evenly: on 60 Hz,
  2x at 30 fps, 3x at 20 and 4x at 15, all 60, where 2x at 20 (40 fps) held frames 1, 2, 1, 2 refreshes and
  juddered. A 75 Hz screen, where no game rate fits, shows the game's own frames. New **Variable refresh screen**
  (off): with FreeSync or G-Sync on, Automatic makes as many as fit in time instead. A fixed 2x, 3x or 4x that
  does not fit the screen shows a note under it.
- **Scaling to the window is bilinear by default**: AMD FSR 1 is on only when picked in Settings > Graphics or by
  Auto-set.
- **Less copying of game memory on dedicated graphics cards**: with the memory in `mirror` (what Automatic picks on a
  dedicated card), a page only the GPU wrote was uploaded again from the game's copy, and the shadow took back in what
  the GPU had just written out; neither does now. On a GTX 1050 Ti, 2.1 ms less per frame on average.
- **Updating keeps the setup's choices**: the setup that runs by itself after an update copied the whole RomFS
  (23 GB) even when the player had chosen to link it, and an update that found a leftover of the one before in
  `update-previous/` stopped with an error instead of retrying.
- **Issues**: a report of a known error is closed at once as its duplicate (a reply from its author reopens it), and
  a report on an older release, quiet for 3 days, is asked to try the latest and closed after 7 days without a reply.
- **Motion controls for every player** (discussion 302): the gyroscope and accelerometer were read from player 1's
  controller only, so in local multiplayer players 2 to 8 had no motion; each player's controller now feeds its own.
- **Thai no longer crashes on game version 1.8.0** (discussion 193): with the game in Thai, loading closed the game
  (`no function at guest pc main+0x1bb0b34`). Its text code leaves an error with the C library's `longjmp`, which
  goes back to where `setjmp` saved its place: in translated code that place is the middle of a function. A function
  that calls `setjmp` now keeps a host return point that the `longjmp` comes back to.
- **Xbox, PlayStation and keyboard button icons on game version 1.8.0** (#19): 1.8.0's button sheet has two more
  icons, so the runtime did not recognise it and the prompts kept Nintendo's buttons. The other icons sit where
  1.0.0 has them, and both sheets are redrawn now.
- **LAN play picks the home network's address** (discussion 148): with several network adapters, the game could take
  one that leads nowhere, such as a VirtualBox host-only adapter (192.168.56.1) or one without a DHCP server
  (169.254.x.x), and two PCs on the same network never saw each other. The address on the network with the default
  route now comes first, then other local networks, then 169.254.x.x, and VPN /32 addresses last. The log lists the
  candidates (`nifm: LAN candidate`); `lan_ip` in `mkw.ini` still picks one by hand.
- **"Choose game folder" in every menu language**: its four texts came in English only in 0.1.11.
- **Photo mode no longer crashes on game version 1.8.0** (#305): pressing Minus in free roam at 1440 lines closed the
  game (`main+0xa66e0`): 1.8.0's photo mode, with its stickers, needs render targets the game's buffer pool has no room
  for. The pool gets a second part of the runtime's own memory for them, as it did at 2160 lines (#255).
- **No more silent exits in the C runtime on Windows** (#310): a date past the year 3000 given to the game's time
  service ended the process with no message (code 0xC0000409 in `ucrtbase.dll`); it is now refused as on Linux, and any
  other call the Windows C runtime rejects writes a crash report with the game's frames to `logs/mkw.log`.
- **The setup refuses `exefs` and `romfs` from different game versions** (#315): 1.0.0's program with 1.8.0's game
  files passed the checks and the game crashed while warming up; the setup now says which version each one is.
- **Unlock everything opens Mirror** (discussion 292): Settings > Hacks > Unlock everything now also offers Mirror in
  the class select, as the game does after its "Mirror Mode has been unlocked!" notice.
- **NVIDIA "instruction pointer invalid" crashes, second fix** (#22, #231): 0.1.11's change did not cover Moo Moo
  Meadows. Every logged case was a pass stuck for 1-1.5 s whose draw has a fragment shader that discards pixels
  midway (8 of 8, against 30 % of the game's fragment shaders). A discarded pixel now stays as a helper to the end of
  the shader (Vulkan's demote, as Switch emulators and DXVK do) instead of ending in the middle of it. Verified on the
  captures (same images) and not on an NVIDIA card.
- **A setup that failed once in the shaders step no longer fails every time after** (#325, cause and fix by
  @Talaric0): when NVIDIA's disassembler gave a garbled capture, the rejected spec was already in `sm86/`, and every
  later setup reused it and stopped in `translate.py` (`KeyError: 'BITS_…'` or `classes carry no Opcode constant`). A
  capture is now parsed aside and kept only when accepted, and a spec left broken by an earlier release is built
  again. Before 0.1.12: delete the game folder's `sm86` folder and run Set up again.
- **The minimap without garbage on AMD** (#365, diagnosed by @elenotrindade): AMD lays out some depth buffers larger
  than the Switch 2 does (the minimap's 676x676 one takes 0x2e0170 bytes for 0x204000), and bound at the game's address
  its extra bytes overwrote the minimap's colour target right after it. A depth or stencil buffer that does not fit its
  space now gets its own memory (`MKW_POOL_SPILL=1` restores the old binding). Same picture on the race and title
  captures on a Radeon 660M, where 7 depth buffers did not fit.
- **A processor without AVX2 gets a message instead of nothing** (#262): the game is still built for AVX2 (a build
  without it is planned in discussion 82), and on an AMD FX or an Intel Core older than the 4th generation `mkw.exe`
  closed before writing any log. It now says so in a box before anything else runs.

### Tested

From these packages, before publishing:

- The whole setup from the Linux AppImage (Radeon 660M, RADV, game 1.0.0) in 16 minutes (generate 57 s, compile 8 min,
  shaders 6 min), its warm-up to the title without a fault.
- The whole setup from the Windows zip (Windows 11, GTX 1050 Ti, 6 threads) in 23 minutes, its warm-up to the end
  without a fault; its log now names the PC's real memory (`machine: 6 threads, 15.9 GB, 10.9 GB free`, where 0.1.11
  said 8.0 GB).
- Before the tag, on `main`: the race and title captures replayed on the Radeon 660M with the minimap's depth change
  (the same images as without it: 0.053 and 0.0015 against the game), the shaders step's spec built and rejected on
  purpose (a rejected capture leaves no spec behind), and the setup's tests (40 passed).

### Known issues

- NVIDIA "instruction pointer invalid" (#22): the second fix is checked on the captures (same images), not on an
  NVIDIA card yet; `skip_programs = 1c7a765b` in `mkw.ini` still avoids the Shell Cup's crash if it comes back.
- Some AMD cards on Linux still hang later on, in a race or a menu, with the compute path (#50).
- Black ground on Intel Arc and AMD Polaris (#319, #314): the terrain's texture tiles past the 768 MiB budget stay
  empty there.
- A processor without AVX2 cannot run the game yet (discussion 82); it now says so instead of closing silently.

## 0.1.11

Choose where the game is installed, by @innateessence; @EdouardSence's fixes for the menu labels, the Linux taskbar
icon and LAN Play over a VPN; @guillo1990's free roam hitches and GPU hang reports; the Shy Guy Bazaar triangles by
@flavio-silva; @tibor-stick's AMD GPU resets on Linux; @andreknieriem's Steam Deck memory; @SavageCore's game folder
updates; handheld resolution by @titooo7; and a faster start on AMD cards on Linux.

### Changes

- **Choose where the game is installed** (#224 by @innateessence, #284): the game files always went beside the
  launcher (on Linux `~/.local/share/mkw-recomp`), and a folder moved elsewhere was set up again in the old place.
  @innateessence added "Choose game folder" to the files page: the game files, saves, mods, logs and shader caches go
  to the folder you pick (a new one is set up there; an existing installation is used as it is), the launcher's own
  `mkw.ini` only remembers which folder, and `MKW_GAME_DIR` overrides it. With no folder picked everything stays
  where it was.
- **Frame hitches in free roam from a pass rendered one layer at a time** (#296 by @guillo1990): a draw whose
  pipeline is still being built is skipped when its target was rendered recently, and the frame waits for it when it
  was not (a volume or table drawn only once). @guillo1990 found a free roam pass that renders one of its 12 layers
  each frame, so every layer looked like a one-shot draw and the frame waited 36 to 43 ms for the pipeline. Rendered
  within the last 16 frames now counts as recent.
- **GPU hangs that the driver never reports now leave a report in the log** (#297 by @guillo1990): on NVIDIA 620.70.06
  (Linux) the GPU stopped with Xid 109 while the game stayed open and the log said nothing (#13 and #206 looked the
  same). @guillo1990 added a check: when the GPU has not finished a submission in 5 s, the log names what it had
  started and not finished, with every step between them and the shader programs involved.
- **GPU memory left empty when video memory runs low** (#295 by @andreknieriem): on a Steam Deck (1 GB of video
  memory, low preset, 1.8.0 time trial) the game's GPU memory pools got their memory in 4 MiB pieces, and a piece
  that did not fit was left empty while released render targets still held 2 601 MiB. @andreknieriem found that this
  was the only allocation that gave up at once; it now drops released and idle textures first and tries again, as
  textures and upload buffers already did.
- **AMD GPU resets with "Illegal opcode in command stream" on Linux** (#281 by @tibor-stick; #43, #50): the thread
  that records the GPU commands told the submitting thread it had finished while its last commands could still be in
  the CPU's write-combining buffers, so the GPU sometimes ran leftovers of an earlier recording and the driver reset
  it. @tibor-stick found it with a patched RADV that checks every command buffer when it is recorded and again when
  it is submitted (108 broken in a 106 s run); the recorder now flushes those buffers before it says it is done.
- **About 6 fps at the title on Intel Meteor Lake** (#283, #289): the Intel driver there (Mesa 25.3 and 26.0) has no
  memory that is both cached and coherent, so the copies of game memory the GPU reads, kept in sync every frame, went
  into uncached memory and the CPU read them at about 0.25 GB/s. They now use the cached memory and write it out and
  read it back explicitly (`MKW_SHADOW_CACHED=0` restores the old choice). Not yet confirmed on that hardware.
- **Profiles in the launcher** (discussion #288): the name the game showed was always "Local". The start screen now
  has a Profiles page, opened from the "Profile: name" row under Play: each profile has its own name (up to 10
  characters, as on the console; also what LAN players see) and its own save, and the one marked Playing is the one
  the next start plays. The save you already have is the first profile, named "Player" until you rename it; removing
  a profile takes it off the list and keeps its save in `profile/players/deleted`.
- **Crash at 2160p on game version 1.8.0** (#255, #210): with the internal resolution at 2160 the game's render-buffer
  pool (250 MiB, sized for the console's 1440-line targets) ran out at the title screen and the game died in
  `ShadowPrePass`. The second pool now comes from memory the runtime reserves beside the game's heap, sized by the
  resolution and the shadow map, so it fits at any resolution without taking memory from the game. The game logic is
  checked; the 2160 picture itself still needs a GPU with memory for it (the developer's Radeon 660M runs out).
- **Play no longer hangs after many mod changes**: before the first start with a new set of mods the launcher copies
  the save to `save-before-mods` and keeps the newest 10 copies, but it was not allowed to delete the older ones and
  tried again forever, so the 11th change of mods froze the launcher on Play. The old copies are now deleted (only
  those dated folders), and the launcher goes on if one cannot be.
- **Reset all settings keeps your mods**: it also emptied the list of enabled mods.
- **Giant triangles over Shy Guy Bazaar** (#291 by @flavio-silva, #72): for single frames the 3D scene was covered by
  huge triangles there. MKW fills its instanced characters' animations on the GPU into pitch textures of 70-190 KiB
  and its CPU code reads their bytes in place every frame; only targets up to 64 KiB went back to memory at a fence
  wait, so the bones read zeros or stale bytes. @flavio-silva traced it down to the two game functions and the
  textures; pitch textures now go back at the fence whatever their size: 0 wrong frames in his Flower Cup, from 16-75
  per 600.
- **NVIDIA: the device loss with "instruction pointer invalid"** (#22, also #112 #133 #137 #142 #166 #189 #203 #208
  #212 #219 #221 #230 #231 and discussion #139): the Shell Cup after its video, Star High Sundae's lap 2, Moo Moo
  Meadows after the cows and the Special Cup's unlock animation stopped the GPU on drivers 616-621, Turing to
  Blackwell. The draws that fault use vertex shaders that read a constant bank at an address computed from a vertex
  attribute; the shader that faults and its twin that does not differ only in one such read (`c74a0d4e` and
  `852f48d6`). Those reads went through a second uniform block declared on the same binding as the bank, the only
  aliased binding of the translation; they now go through a read-only storage view of their own binding, bounded by
  its range, as the console's bank. Verified on the captures (same images) and not on an NVIDIA card: the
  `skip_programs` workaround stays, and this is the version to try without it.
- **Internal resolution in handheld mode** (#248 by @titooo7, #195): with Settings > Graphics > Operation mode on
  Handheld, the 3D scene rendered well above the chosen resolution (1476x828 for 540p), as the game draws all of its
  3D lines there and only 65 % of them docked. @titooo7 measured both modes on an AYN Odin 2 and the setting now
  gives the chosen lines in either; the log line names the mode.
- **Menu labels no longer mix with other labels' letters** (#250 by @EdouardSence, #61): on AMD cards on Linux,
  menu texts drew another frame's glyphs for a frame. @EdouardSence traced it, on an RX 9070 XT, to pages of game
  memory the GPU copy took from a shadow that did not have them yet, and measured each step: 2 947 stale pages before
  the fix, 8 after, and no swapped labels on screen.
- **The game's icon in the Linux taskbar** (#252 by @EdouardSence): on Wayland (KDE Plasma and other compositors with
  window icons) the game's and the start screen's windows showed a generic icon; they now carry the chequered flag.
- **Updating a game folder to another version no longer keeps the old version's files** (#261 by @SavageCore): a
  folder set up from 1.0.0 and then from 1.8.0 kept 1.0.0's files next to 1.8.0's, and the internal resolution was
  built from 1.0.0's `general_format` archive. @SavageCore found it on a 23 GB install, where the setup now removed
  203 files 1.8.0 does not have; the same cleanup also runs for `.nup` and `.nx` copies, and never in a linked folder.
- A setup that stops before doing anything leaves a log now (#251): `logs/setup.log` is opened first, and while the
  setup runs it writes there every two minutes where it is waiting.
- The setup compiles with more jobs where memory held it back: a compile was given 1 GB and takes at most 0.4 (a
  12-thread PC with 13 GB went from 8 to 12 jobs, 330 s to 302 s for the game's code; an 8 GB PC with 8 threads from
  4 to 8). `logs/setup.log` now says how long each step took.
- **LAN Play with a VPN such as Tailscale** (#245 by @EdouardSence, discussion #148): entering LAN Play went straight
  back to the menu (error 2318-0007) when the VPN's adapter came first, as the game took its /32 address. @EdouardSence
  found it in the reporter's log and reproduced it on Linux; the port now takes an address with a real network first,
  and says in the log when only a /32 one is left.
- 48:9 for three screens side by side (discussion #264): Settings > Graphics > Aspect ratio now offers 48:9 (5760x1080,
  7680x1440 on NVIDIA Surround or AMD Eyefinity) beside 21:9 and 32:9. Races show more at the sides and the menus and
  HUD keep their shape; "window" already took that shape from a full-screen window.
- The start screen in Thai, Japanese, Korean or Chinese (discussion #193): its title, Play button and page names showed
  `?` for every letter, as only the small text took the system font with that script; they all do now. The log also
  says which language the game was given and whether the setting or the system's locale chose it.
- With Settings > Game > Language on Automatic, the game follows the language chosen in Settings > Menu > Language
  when the game has it (discussion #193): picking Thai there gives the game in Thai too after a restart, instead of
  the system's language. A menu language the game lacks (Turkish, Ukrainian) still leaves it to the system.
- **Terrain on GPUs whose sparse textures take other memory than buffers** (#215, GTX 750 Ti): the terrain's texture
  tiles came from memory shared with a buffer used to clear them, and on that card no memory type serves both, so not
  one tile could be made and the driver then lost the device at the loading screen. Those tiles now take the
  texture's own memory type, without the clearing buffer. Checked on our cards by forcing that path (same images).
- **The picture fills the window when the driver's surface is larger** (#140, ROG Ally with Windows at 1280x720): the
  driver gave a 1920x1080 surface for the 1280x720 window, the picture was fitted to 1920x1080 and Windows showed its
  top-left part, off-centre and cut. The picture now goes in the part the window shows.
- **The HDR setting is kept** (#168): Settings > Screen > HDR was written to `mkw.ini` but dropped at the next start
  ("unknown key 'HDR'" in the log).
- **A faster start, and a smoother loading screen, on AMD cards on Linux**: the terrain's sparse textures were bound to
  their memory one 64 KiB block at a time, 11 471 driver calls in one frame of the logo (a hitch of 1.5 s) and about
  20 000 more while the loading screen ran at about 10 fps. The blocks of a row now bind as one; on a Radeon 660M the
  logo hitch is 0.5 s shorter, the loading screen goes from 6-7 s to 5 s and the title comes 1.7 s earlier.

### Tested

From these packages, before publishing:

- The whole setup on Linux (Radeon 660M, RADV) in 15 minutes, its warm-up 1 087 frames without a fault, and on
  Windows 11 (GTX 1050 Ti) in 25 minutes, its warm-up to the end without a fault.
- Before the tag, on `main`: the sparse bind change against the title capture (same images as the reference), and
  boot runs to the title on the Radeon 660M.

## 0.1.10

Mods in the start screen, from @SavageCore's work, with GameBanana's mods a click away; Unlock everything on 1.8.0 by
@IgorLomba; @flavio-silva's fix for the slowdown of 8 GB cards and the video memory diagnostics that found it; Switch 2
controllers over Bluetooth, AMD cards on Linux past the title, Intel GPUs past the warm-up, and less memory on Windows.

### Changes

- **Mods** (#218 by @SavageCore): the start screen's Mods page, by @SavageCore, installs a mod from a `.zip` or folder
  and enables it for the next start, merges enabled mods that change the same game archive, and builds code mods into
  the game with patches that skip a region of code, not only replace an instruction. On top of it: `.rar` and `.7z`, a
  GameBanana tab that searches and browses the game's mods there, with their pictures, and installs one with a click
  (or with GameBanana's 1-Click button), and GameBanana's code mods (`.ips`, such as 200cc or Classic Grand Prix)
  taken as they are published.
  Before the first install the page says what a mod can do (crashes, broken saves, graphics mods that cost frame rate),
  the save is copied to `profile/save-before-mods` before a start with new mods, and the log names the mods in use.
  Mods are their authors' work; this project is not affiliated with GameBanana or with any mod (README, Mods).
- **Unlock everything on game version 1.8.0** (#211 by @IgorLomba): Settings > Hacks > Unlock everything did nothing on
  1.8.0, whose save has another layout than 1.0.0's; @IgorLomba's fix finds the lists by their key in the save itself.
  It also sets the Special Cup as seen, so the cup select skips its opening animation, where NVIDIA cards faulted after
  unlocking (#142, not yet confirmed on one).
- **8 GB cards no longer slow down after a few menus** (#200 by @flavio-silva): textures the game released were capped
  in count only and could hold 1.6 GB; Windows then moved memory out of the GPU and the game fell to 0.07x speed on the
  trophy screen of an 8 GB RTX 4070 laptop. Their memory is now bounded too (a twelfth of the video memory budget,
  `tex_released_mib`), and @flavio-silva's two cups in a row on that laptop stayed at full speed.
- **Video memory diagnostics** (#199 by @flavio-silva): `vram_log = <frames>` logs the video memory census without the
  other traces, and the commands `vram` and `trim [MiB]` show it, or free memory as a failed allocation would, in a
  running game. This is how the slowdown above was found.
- **Switch 2 controllers over Bluetooth** (discussion #113): Settings > Controls > Switch 2 controllers (Bluetooth),
  off by default, pairs a Pro Controller or Joy-Con 2 without other software, on Linux (BlueZ) and Windows. On
  Windows 11 it asks for the shortest Bluetooth connection interval, against the input lag a first tester saw, and the
  log says how many reports a second the controller sends. Its Bluetooth LE protocol is from mkw-neo.
- **Less memory on Windows** (#198): the game's 8 GB heap is committed as the game touches it instead of at start, so
  Windows no longer charges it all against RAM and the page file (a race at 10.6 GB private instead of 15.7), which
  is what a 16 GB PC ran out of at the intro loading screen.
- Below 3 GB of video memory the texture tiles take a quarter of it instead of 768 MB (#215), and integrated GPUs may
  use 40 % of the RAM instead of a quarter (#174).
- On game version 1.8.0: the internal resolution setting takes effect (#195), and so do the ultrawide menus, the shadow
  map size and the fixed seed, and the game's own texts of 1.8.0 are in Catalan, Galician and Basque as well.
- In a container that refuses `userfaultfd` (Docker's and Podman's default), textures are no longer uploaded again
  every frame: ~20 fps there instead of ~6 (#241); the log says how to allow it for full speed (README).
- **Polish and Thai in the game** (discussion #193): the languages the game's own updates added (Polish in 1.5.0, Thai
  in 1.7.0) are listed in Settings > Game > Language when the dump has them (1.8.0), and a system set to one of them
  picks it; a 1.0.0 dump stays as before. Thai is also a menu and launcher language (the 20th; our first translation,
  corrections welcome).
- Settings > Sound > Mute in background: no sound while the game window is not in front (off by default).
- Settings > Controls > Stick dead zone (8 % by default): round instead of per axis, and the tilt past it starts from
  zero, so small moves just outside it are no longer lost; raise it if the kart drifts with the stick at rest.
- The setup no longer fails at "generate" with "Module use of python312.dll conflicts with this version of Python"
  (#177) when another Python's `PYTHONPATH` or `PYTHONHOME` is set on the machine.
- An update whose changes only touch how the game code is compiled no longer stops the setup at "compile" with
  `generated/layout.json` missing: the code is generated again first.
- The setup no longer fails at the shaders on Windows PCs with more than 61 CPU threads ("max_workers must be <= 61",
  #222): it uses up to 61 there.
- Moving or renaming the folder of your game files no longer stops the update's setup with "no exefs/main and romfs/"
  (#188): the start screen says the files are no longer there and asks for the folder again, and choosing it does not
  redo the game code and the shaders, since the setup now recognises the same game by its version, not its folder.
- 21:9 at 2160p (5040x2160) no longer gives a black screen with sound (#213): the game's output pool did not fit its
  memory at that size, and the port now gives it its own.
- Intel GPUs no longer hang at the title or in the setup's warm-up (#174, #184, #223): in the game's compute programs
  with barriers, a thread that leaves early now goes on through the barriers without writing anything, as on the
  console, instead of leaving the rest of its group waiting for it forever.
- Images whose usages the driver refuses together are created without the optional ones (#174: an `R8G8_UNORM` image
  on Intel's Linux driver was made with a combination it does not support).
- The setup also takes a folder with a loose `exefs/` and `romfs` as a `.nup` package (or a link to one).
- NVIDIA's shader tools are downloaded again when they arrive cut or damaged (#207), and if they keep arriving damaged
  the setup says so (an antivirus, proxy, VPN or unstable connection) instead of only showing two checksums.
- AMD GPUs on Linux (RADV) no longer lose the device at the title as soon as the game draws its first task and mesh
  programs (#4, #43, #50, #225): they are drawn as compute passes there by default, as `mesh_compute = 1` in `mkw.ini`
  did (`mesh_compute = 0` goes back to the mesh shaders). A later hang some of these cards still have is in #50.
- For NVIDIA's "instruction pointer invalid" (#22): `skip_programs = <key>[,<key>...]` in `mkw.ini` leaves out the
  draws of the programs whose key starts with those hex digits (the `vs`/`fs` keys of the breadcrumb lines), so a
  reporter can tell whether the program named at the fault is the one that faults. A diagnosis: those draws are missing.

### Tested

From these packages, before publishing:

- The whole setup on Linux (Radeon 660M, RADV) in 16 minutes, its warm-up 993 frames with the task and mesh programs
  drawn as compute passes (the new default on RADV), and on Windows 11 (GTX 1050 Ti) in 31 minutes, its warm-up to
  the end without a fault.
- Before the tag, on `main`: a mod of each kind on Windows, a skin from GameBanana's tab and Classic Grand Prix
  (`.ips`), built into the game and raced; the GameBanana tab and its 1-Click link on Windows.
- The AArch64 AppImage on an AYN Odin 2 (Adreno 740, Turnip) by @titooo7, with 0.1.9 (#176).

### Known issues

- NVIDIA cards can still lose the device in some races and menus ("instruction pointer invalid", #22); `skip_programs`
  above helps us find the program at fault.
- Some AMD cards on Linux still hang later on, in a race or a menu, with the compute path (#50).
- Switch 2 controllers over Bluetooth: tested by one player on Windows, where they worked with noticeable input lag;
  the shorter connection interval above is not confirmed yet to remove it, and no one has tried them on Linux yet
  (discussion #113). Over USB-C they are not recognised on Windows.

## 0.1.9

Mario Kart World 1.8.0 as well as 1.0.0, HDR on HDR screens, the menus in 19 languages and the game itself in Catalan,
Galician and Basque, 5.1 sound, and fixes for crashes and freezes reported since 0.1.8.

### Changes

- **Game version 1.8.0** (#19, #172 by @flavio-silva): the setup takes a 1.8.0 dump as well as 1.0.0, recognises it by
  its `exefs/main` and builds that version. Tested by its author on Windows up to the title and a race in Toad Harbor;
  on 1.8.0 the ultrawide menus, the shadow map size and the fixed seed have no effect yet.
- **A dump as one file** (discussion #8, #167 by @Robert-Hoffman04): Game files > Choose .nup or .nx file takes a
  `.nup` package or a `.nx` (NXFormat) archive where the setup took the `exefs/` and `romfs/` folders; with "Use it
  where it is" the game reads its files straight from the package, without the 23 GB copy.
- **HDR** (#168): Settings > Screen > HDR: Automatic (default) or Off. On a display in HDR the game shows its own HDR
  picture, as the console does, with the system's peak and paper white; it follows the system's HDR setting live.
- **Languages**: the menu (F1), the start screen and the setup page in English, Japanese, French, German, Italian,
  Spanish (Spain and Latin America), Dutch, Portuguese (Portugal and Brazil), Russian, Simplified and Traditional
  Chinese, Korean, Catalan, Galician, Basque, Polish, Turkish and Ukrainian; Automatic follows the system's language.
  These first translations are ours: corrections from native speakers are very welcome (`i18n/ui/*.po`, by pull request).
  The setup's errors (a folder without the game, an encrypted or other version, an incomplete copy) are shown in the
  menu language.
- **The game in Catalan, Galician and Basque**: Settings > Game > Language. The game's own texts are rebuilt from your
  copy at setup (`i18n/game/`); the rest of the game stays in Spanish. A system set to one of them picks it. On 1.8.0,
  81 texts that changed since 1.0.0 stay in Spanish (#178 by @flavio-silva: the setup of a 1.8.0 dump stopped there).
- Brazilian Portuguese: a Brazilian system picks the game's Brazilian Portuguese (discussion #42, #134 by
  @GabrielAndrade419).
- **5.1 surround sound** when the system's output has 6 channels (discussion #90).
- **LAN play** (discussion #148, #144 by @EdouardSence): Settings > Game > LAN play turns the title menu's Wireless
  Play into the game's hidden LAN Play, which joins games on the same local network over UDP (ports 49152 and 35000).
  It only reaches local network addresses, never the internet. Off by default: so far it has been played between two
  instances on one Linux PC, not yet between two PCs or on Windows. If you have two PCs on one network, please try it
  and tell us in discussion #148.
- A new start screen: dark, with the port's logo and no game art (#70, by @ViniciusStanula); the F1 menu keeps its look.
- A notice on screen when the players chosen lack controllers (#106, #160).
- The game stopped when swapping two controllers' players (#123).
- 16 GB machines keep their pipeline workers (#132).
- The game stopped on some error screens (#147): they are logged instead of opening the console's error applet.
- Long freezes on the title or at start (#111 and others): shaders the translator now structures instead of running
  them as a slow switch (after updating, the setup's shader step runs again); a start that died building pipelines, or a failed present, no longer breaks every next start.
- Starting on Windows takes 20 s less (#128): the game files are indexed per folder.
- Game files set up by another version are set up again, also after updating by hand (#50).
- Saves survive an antivirus or OneDrive holding the file, and only one copy of the game runs per profile.
- Windows with the window minimized or hidden keeps its timing (no slowdown in the background).
- Fixes in threads and fibers inherited from the Switch 1 port (core masks, waits on 64-bit values, fibers resumed on
  another thread).
- From contributors: the window's picture takes the lines it is shown at (#130), the start no longer waits forever for
  a pipeline the driver never returns (#131), and a faster shader lookup (#129), by @guillo1990; replay chunks ended on
  their own thread (#141, by @riyadhHDA); development runs capped and stoppable (#145, by @EdouardSence); Adreno
  GPUs (Turnip) reach the menus and races without blue lines, and Linux on AArch64 (#170, #171, #173, #176, by
  @titooo7): this release has its own AppImage, `mkw-recomp-0.1.9-aarch64.AppImage` (ARMv8.2, Snapdragon 8 Gen 1 and
  newer).
- Diagnostics: a log line when the game waits too long for its frame, saying what the submission was doing (#138), and
  GPU breadcrumbs on more commands (#43); `MKW_RTSTATS` and `MKW_DUMP_DRAWS` for rendering bugs that log no error (#80,
  by @guillo1990).

### Tested

From these packages, before publishing:

- The whole setup on Linux (Radeon 660M, RADV) and on Windows 11 (GTX 1050 Ti), with its one-minute warm-up: about 16
  minutes on Linux and 31 on Windows, where the shader step took 10 minutes (14 with 0.1.8).
- The game from the Linux package reading its files straight from a `.nup` and from a `.nx` dump.
- The AArch64 AppImage is built by the same release workflow but has not been run yet: we have no ARM machine. If you
  play on one, please tell us how far it gets (#176).

## 0.1.8

Frame generation, races that render again on Intel, Adreno and (likely) AMD's Windows driver, a first take on
ultrawide screens, and a faster setup.

### Changes

- **Ultrawide** (#77, #40): Settings > Screen > Aspect ratio: 16:9 (the console's, default), the window's, 21:9 or
  32:9. Races and the title's 3D show more at the sides instead of stretching; the menus and the HUD keep their shape
  in the middle 16:9, and full-screen backdrops and fades reach the edges. What is still missing is under Known issues.
- **Frame generation** (#101, by @guillo1990): Settings > Screen > Frame generation: Off (default), Automatic, 2x, 3x,
  4x. Frames made between the game's own from the pictures (optical flow), so a race at 30 fps is shown at 60; the
  FPS overlay shows game / shown frames. It makes the picture smoother, not the game faster.
- Races black, and menus cut along a diagonal, on Intel (ANV) and Adreno (Turnip) (#26, found and fixed by
  @titooo7): full-screen passes left the position's w undefined. The black 3D with the HUD visible on AMD's Windows
  driver 26.10 (#105) looks like the same cause. After updating, the setup's shader step runs again
  (it now does whenever the translator changes).
- Black terrain on cards whose own memory filled up (#63): sparse tiles fall back to system memory.
- The game stopped when it started its network (#63, after a while in free roam): its sockets now answer as a
  console with no network, so it stays offline.
- A crash pressing HOME or switching windows during the startup logo (#83, #89, #92).
- AMD on Windows: the race's mesh draws run as compute passes, where AMD's driver lost the device (#88).
- Intel Arc drew the race black (#64): integer images and integer colour targets are read and written as integers.
- Big AMD cards ran out of video memory on the title (#43, #68): the texture pool starts at 8 blocks.
- **Faster setup**: the shader step compiles each shader inside its own worker instead of starting a compiler for
  each of the ~11 600 (3.4x faster for that part, same output), and decodes the console's shader code 40 % faster:
  the whole step takes about 43 % less processor time. Generating the game code is 13 % faster. The compiled game
  code now stays in `setup-work/obj`, so from the next update on only the parts that changed are compiled again
  (seconds instead of 8-12 minutes).
- Integrated GPUs: the memory cap counts the firmware carve-out (#50).
- The setup's downloads failed certificate checks on systems without the usual CA file (#102, NixOS).
- Diagnostics: GPU breadcrumbs around the present (#43, #50).

### Tested

From these packages, before publishing:

- The whole setup on Linux (Radeon 660M, RADV) and on Windows 11 (GTX 1050 Ti), with its one-minute warm-up and no
  shader left behind: about 15.5 minutes on Linux (22 with 0.1.7) and 30 on Windows (45), where the shader step went
  from 23 to 14 minutes.

### Known issues

- Ultrawide (#77, #40): during the cup movie the "Skip" prompt is not shown (pressing the button still skips it); in
  two-player split screen the coin and lap numbers sit beside their frames; three and four players are not checked
  yet. 16:9, the default, is not affected.

## 0.1.7

The game starts on AMD graphics cards under Windows, where the window did not open or the title froze.

### Changes

- On AMD's Windows drivers the window did not open after Play, or opened minutes later and froze on the title (#36,
  #38, #54, #20). Some of the game's shaders hold a `switch`, and our translation gave every instruction of them an
  entry point; AMD's compiler took minutes on those (with AMD's own offline compiler, 50 of 81 did not finish in 30 s;
  now none, 84 s for the 81). The translation now takes the switch's own cases. After updating, the setup's shader
  step runs again. Also: a shader the driver does not return holds the game at most 30 s, once, and the start no
  longer waits minutes for the whole prewarm. `GPL=0` in `mkw.ini` is not needed: remove it.
- The window opens black at once instead of after the first image (#36, #20).
- A crash in a race, `no function at guest pc main+0x35bdf8` (#40): the recompiler took an address loaded into a
  register that was overwritten in between, and split a game function in 67 pieces.
- A crash after choosing the character with a 4096 shadow map at 1440p (#48): when that map does not fit, it keeps
  the game's size.
- 2160p in Graphics > Resolution (#55).
- A 64-bit integer compare in 6 shaders was done on 32 bits.
- Diagnostics for graphics-card crashes: the log names the clear, copy or blit after the frame's last pass (#43), and
  `GPU_CRUMBS_DRAW=1` in `mkw.ini` names the shader of each draw (#37, #40, NVIDIA's "instruction pointer invalid").

### Tested

From these packages, before publishing:

- The whole setup on Linux (Radeon 660M, RADV) and on Windows 11 (GTX 1050 Ti), with its one-minute warm-up and no
  shader left behind. We have no AMD card on Windows: the shader fix was checked with AMD's own offline compiler.

## 0.1.6

Graphics cards with more video memory now get more of it for the course's textures.

### Changes

- On a graphics card with lots of video memory the course's ground came out flat and some textures plain (#31): the
  memory for the large tiled textures was capped at 768 MiB on every PC, the figure of the integrated GPU we develop
  on. It now comes from the card: a quarter of its video memory, from 768 MiB to 3 GiB (an 8 GB card gets 1792 MiB;
  uncapped, the title screen took 1472 MiB in our tests). Integrated GPUs keep 768 MiB. `SPARSE_MIB` in `mkw.ini` still sets it by hand.
- `GPU_MEM_LIMIT` in `mkw.ini` on a dedicated graphics card capped the video memory at a small share of it (#28: 6400
  left an 8 GB card 1040 MiB), since it was split with the system memory: it now caps the video memory alone. Without
  it, an integrated GPU on a PC with more than 16 GB of RAM may use a quarter of it instead of 4 GiB.
- `GPU_MEM_LIMIT`, `SPARSE_MIB` and `VRAM_MARGIN` in `mkw.ini` no longer log "unknown key".

### Tested

From these packages, before publishing:

- The whole setup on Linux (Radeon 660M, RADV) and the warm-up step on Windows 11 (GTX 1050 Ti), where the tile memory
  stays at 768 MiB as before (a 4 GB card). The caps for larger cards are checked by the tests on the GPUs players
  reported; we have no card of 6 GB or more to run them on.

## 0.1.5

Local multiplayer, the game no longer runs in slow motion below 60 fps, and the start screen now updates itself.

### Changes

- Local multiplayer with one controller per player (#23): each connected controller is its own player (the first one
  and the keyboard are player 1), the console's controller screen gets the number connected, and rumble goes to each
  player's own controller. Before, Multiplayer went back to the home screen.
- Below 60 fps the race ran in slow motion with Frame rate on Automatic: the game picks 30 or 60 fps from the time the
  GPU reports for each frame, and ours reported the time the work was sent, so it kept choosing 60. It now reports when
  the GPU finishes, and the game stays at 30 (on a Radeon 660M: 110 switches between 30 and 60 in 20 s of race to 0).
- The start screen offers a newer release and installs it (Settings > Menu > Check for updates turns it off).
- "Translate the shaders" failed with `FileNotFoundError` when the game folder's path had a space (#29): the compiler's
  path was split at the space on its way to the shader step.
- The 4096 shadow map (Settings > Graphics) no longer crashes at the kart screen (#9).
- On scaled displays the mouse no longer lands off its place on the start screen (#27).

### Tested

From these packages, before publishing:

- The whole setup on Linux (Radeon 660M, RADV) and on Windows 11 (GTX 1050 Ti), and the update from the start screen on
  both.

## 0.1.4

Fixes the setup that stopped at 359/360 on many Windows PCs, and the shader step failing when a worker runs out of
memory.

### Changes

- "Compile the game code" stopped at 359/360 on Windows (#2, #12): zig, the C compiler in the package, builds its own C
  runtime the first time it links, and on those PCs that build never ended (`setup.log` had no `link probe` line). The
  package now carries that runtime already built and the setup links with it, so zig builds nothing of its own on the
  player's PC, neither for the game library nor for the shader step's helper DLL, where #24 stopped after 360/360.
- The shader step failed with `BrokenProcessPool` when the system ended a worker, usually when memory ran out (#24): it
  now goes on with half the workers, down to one, and `setup.log` says so.

### Tested

From these packages, before publishing:

- The whole setup (generate, compile, translate the shaders, the first run of the game) on Linux (Radeon 660M, RADV)
  with no system tools on PATH, and on Windows 11 (GTX 1050 Ti) with zig's cache emptied first.

## 0.1.3

Fixes two ways the setup could fail or look stuck and a GPU crash on NVIDIA under Linux, keeps a log of the setup, and
makes a GPU crash say where it happened.

### Changes

- "Compile the game code" sat at 359/359 with no sign of life (#2): after the last file the game library is linked,
  and on its first link zig also builds its C runtime for the target (76 s on a 6-thread Windows PC, more on a slow
  disk or with an antivirus scanning). That now runs while the files compile, the link counts in the progress bar,
  and a link that takes over 30 minutes stops with an error instead of waiting forever.
- `unable to find zig installation directory`: zig now gets its `lib/` folder named, so it no longer depends on the
  path a launcher or sandbox gives its executable.
- The setup writes `logs/setup.log`: every tool's output and how long each step took; a failed setup points to it.
- NVIDIA on Linux lost the device as soon as sparse textures were in use (at boot or when a race started): a texture
  was destroyed while a bind of its memory was still queued (#7, thanks to @guillo1990; likely #6).
- When the GPU is lost (#4, #5: AMD discrete cards that went black after the startup logo), `logs/mkw.log` now says
  what the driver knows (the faulting address, `VK_EXT_device_fault`) and which upload batch, render pass or dispatch
  the GPU had started and finished last (`VK_AMD_buffer_marker` marks). Nothing to set: attach the log.

### Tested

From these packages, before publishing:

- The whole setup (generate, compile, translate the 11 561 shaders, the first run of the game) on Linux (Radeon 660M,
  RADV) with no system tools on PATH, and on Windows 11 (GTX 1050 Ti).
- Races on both with the GPU marks on and off (no measurable cost), and #7's fix on AMD (a 60 s race, no GPU
  faults).

## 0.1.2

Fixes the setup, which could not build the game in 0.1.0 and 0.1.1.

### Changes

- It stopped right after "Generate the game code" with `fatal error: 'gamelib.h' file not found` (#1), on Linux and
  Windows.
- Translating the shaders needed `glslc` and `spirv-val` installed on the system.

### Tested

The whole setup (generate, compile, shaders and the first run of the game) from these packages on Linux, with no
system tools on PATH, and on Windows.

## 0.1.1

The Windows zip; its setup builds the shader spec too.

### Changes

- Windows 10/11 x64 package.

### Tested

The start screen on Linux and Windows.

## 0.1.0

First release: the start screen for Linux as an AppImage.

### Changes

- Linux AppImage of the start screen and its setup tools.

### Tested

The start screen on Linux.
