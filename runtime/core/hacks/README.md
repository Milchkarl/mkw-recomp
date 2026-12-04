# runtime/core/hacks

Shortcuts the console does not have, for playing and above all for developing faster. All off by default, each with
its `MKW_*` and its row in the "Hacks" tab (`ui/menu/settings_tabs.cpp`), but the pause key, which does nothing until
it is pressed.

| File | What it is |
|---|---|
| `hacks.h` | The hacks' interface |
| `turbo.c` | Turbo (`MKW_TURBO` off/hold/toggle/on/until, `MKW_TURBO_SPEED`, F2 key or Minus + ZR on the controller, `MKW_HACK_PAD`): the pacer, the vsync thread and the guest clock (`rt_ticks`) run N times faster; the window shows at most 60 frames per second |
| `skip.c` | Skip movies (`MKW_SKIP_MOVIES`): presses A while a cup intro plays (`*Op.webm`), until the game closes its decoder; and, skipped or not, tells `core/boot/game.c` an intro is on (it runs at 60 then, so it can be skipped) |
| `seed.c` | Same randomness (`MKW_SEED=<number>`): the system entropy (svc `GetInfo 11`) and the 21 clock seedings of sead's generator (patch set `seed`) come from that seed: the title screen always shows the same course |
| `unlock.c`, `unlock.h`, `unlock_ids.c` | Unlock everything (`MKW_UNLOCK_ALL`): edits `Play/account.sav` when it is opened, like Ca1nM's save editor (MIT) |
| `freeze.c` | Freeze (`MKW_FREEZE_KEYS`, F3/F4 or Minus + ZL/R on the controller; `ctl.sh NAME pause`, `step [N]`, `resume`): the game thread waits in its present |
| `pause.c` | Pause (F5, always on): the console's HOME button to the game (`gfx_present.c` `gfx_window_pause`, `ov_system.c` `oe_hold_focus`), suspended in its present through `freeze.c` with the audio renderer stopped (`audio/audren.c`); online, where the game asks to be only notified, it runs on out of focus and silent |
| `lock.c` | The hacks' lock (plugin API 6 `hacks_lock`): while a plugin holds it, turbo, freeze (keys and controller pairs) and the input script's playback are ignored where each is read, whatever `mkw.ini` or the environment says, and the Hacks tab greys Turbo, Turbo speed, Same randomness and Freeze out; from API 7 the frame rate is Automatic too, whatever it is set to (`core/boot/game.c` `fps_setting`; the Screen tab greys Frame rate out), as a fixed rate the PC does not hold runs the race slower than real time; it tells the plugin when the seed, a logic rate other than 60 or (API 7) mods' `exefs/` code changes built into the game's code (`core/boot/gamelib.c` `rt_game_code_mods`), which apply at start only, are on |
| `classic.c` | Classic Grand Prix (`MKW_CLASSIC_GP`): every race of the 8 Grand Prix cups is laps on one course; Classic VS (`MKW_CLASSIC_VS`): so is every VS race, each area's routes (CourseEx) becoming their destinations' courses; each intermission's CourseId becomes its destination's course, in the `general_format` archive as the host zstd decoder writes it (on at start) and, switched in the menu, in the game's own copies of the cups after a background scan; races started before it finishes keep their course |
