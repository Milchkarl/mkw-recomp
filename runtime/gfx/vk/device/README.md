# runtime/gfx/vk/device

Device and submits of the Vulkan back end: instance and capabilities, VMA, command recording on its own thread,
submits and fences, present.

| File | What it is |
|---|---|
| `vk.h`, `vk_backend.c` | Internal header and back end: ties memory, textures, submits and present together |
| `vk_place.c` | Where the frame's threads run, from the replay thread at each present: the replay thread alone on a core (`MKW_REPLAY_CORE`), a hybrid CPU's fast cores (`MKW_FAST_CORES`), or with few of them only the frame's chain there (`MKW_CHAIN_FAST`, #1081, off by default), the recording chunks by L3 (`MKW_REPLAY_L3`), the submit and present threads (`MKW_SUBMIT_APART`) |
| `vk_device.c`, `vk_caps.c`, `vk_vma.cpp` | Instance, device, VMA (the only C++), and what the runtime decides from the GPU |
| `vk_gpu_check.h` | Whether a GPU here can run the game, by `pick_device`'s rules (`vk_gpu_report` in `vk_device.c`), asked by the start screen before the setup and Play: each GPU's Vulkan version, driver and what it lacks (C and C++) |
| `vk_gpu_check.c` | The GPU and driver the pipeline caches belong to (`vk_gpu_cache_key`, `mkw --gpu-key`): the setup's warm step keys on it, and the start screen warms again when the driver changed |
| `vk_pstate.c` | An AMD GPU's clocks (`MKW_GPU_CLOCKS`, default peak on a discrete GPU, standard on the Steam Deck: 1100 MHz held instead of 200-1040 in split screen): amdgpu's automatic choice left the race frame's half-busy GPU at its lowest clock (500 of 2855 MHz on an RX 6700 XT, races at 42.6 ms a frame); a stable pstate set on a context of our own through `libdrm_amdgpu` (loaded at run time, no root) holds them for the run (16.9 ms), only from amdgpu's automatic level (a manual one from LACT, CoreCtrl or SteamOS is left alone). `ab` switches it with the A/B blocks. It also logs the GPU's power caps (hwmon `power1_cap`/`power2_cap`) when they change, and says when one is below its default (a TDP limit such as Steam's: 8 of 15 W gave a Steam Deck 0.34-0.82x). On Windows, which has no such switch, a discrete AMD GPU's clock is kept up with short compute pulses on a dedicated async compute queue while the game submits nothing for 1.5 ms, and none after 100 ms without a submission (#937, RX 6600M: GPU time 9.51 -> 7.24 ms a frame, fence wait -43.9 %) |
| `vk_defaults.h`, `vk_defaults.c` | Memory caps with nothing set, from the player's GPU and RAM (`MKW_SPARSE_MIB`, `MKW_GPU_MEM_LIMIT` on an integrated GPU, `MKW_VK_TEX_POOL_MIN`); pure, checked by `tests/runtime/test_defaults.py` |
| `vk_destroy_count.h` | Routes every buffer, view or sampler destruction through `vk_destroy_note`: the draw cache is flushed when a stored set named that handle |
| `vk_rec.h`, `vk_rec.c`, `vk_rec_cmds.c`, `vk_rec_int.h` | Recorder thread: the replay's `vkCmd*` calls are made by another thread in the same order; `vk_rec.c` holds the ring, the thread and the fixed-size commands, `vk_rec_cmds.c` the ones with arrays and the extension ones, and the descriptor set writes by update template the replay hands over (`MKW_REC_SET_WRITE`), and the internal header what they share |
| `vk_rec_reuse.h`, `vk_rec_reuse.c` | `MKW_REUSE`: the command buffer's bound state by slots, capture of a draw's packets and their re-emission to the ring |
| `vk_rec_diff.h`, `vk_rec_diff.c` | `MKW_REC_DIFF=1` (measurement): how much of each submit's resolved commands repeats an earlier one, per packet and per draw span |
| `vk_sync.c` | Submits, fences, timeline semaphore and completion thread |
| `vk_gpu_sim.c`, `vk_gpu_sim.h` | `MKW_GPU_SIM=<ms per 1000 draws>` (measurement): a GPU of a chosen speed in place of this machine's. The game and the replay run as always, the recorded command buffers are not executed, and a submission is done when a simulated GPU (one job at a time, its draws x the given time) would have finished it; fence waits and completion callbacks follow that clock. For comparing the waits between game, replay and GPU with a player's GPU time on our CPU; the picture is not valid |
| `vk_sync_ts.c`, `vk_sync_ts.h` | GPU time of each part of a submit (`MKW_TRACE=perf`), for `vk_sync.c` |
| `vk_fsr.c` | AMD FSR 1 at present time when the window is larger than the game's output |
| `vk_hdr_ui.c` | The F1 menu on an HDR10 swapchain: drawn into an RGBA8 image and blended onto the game's PQ picture at the system's paper white (`runtime/shaders/hdr/hdr_ui.frag`; from totk-pc-recomp, MIT) |
| `vk_latency.c` | `MKW_LATENCY=1` (diagnosis): controller read to the game's present, its display slot, the host presents and (with `VK_KHR_present_wait`, a visible window) the screen; a `latency:` line every 5 s; with `MKW_PROBE`, every frame event with its thread and time |
| `vk_framegen.c` | Frame generation (`MKW_FRAMEGEN`): frames made between the game's from its last two (optical flow), on the present thread and the GPU; the present thread spaces them over the game's frame time; paused while a full-screen movie plays. Optional `120` targets 120 shown fps (60 game fps x2 or 30 x4), limited by the engine, display refresh and swapchain slots |
| `vk_oflow.c`, `vk_oflow.h` | `VK_NV_optical_flow` hardware engine for FSR generation when supported (`MKW_FG_NVOF=0` opts out): resolved-image luma conversion, a dedicated optical-flow queue, packed vectors and timeline ordering. Hardware flow supplies driver/object image motion that camera-only reconstruction cannot represent |
| `vk_guard.c` | `MKW_GPU_GUARD=1`: stops with `rt_fatal` before submitting what would fault the GPU (an object destroyed or queued for destruction before the last part that names it, a bind skipped by a cache the command buffer does not have, a pushed buffer address of 0); `MKW_GPU_GUARD_TEST=bind\|free` commits one on purpose |
| `vk_reflex.h`, `vk_reflex.c`, `vk_reflex_frame.h`, `vk_reflex_frame.c` | NVIDIA Reflex (`MKW_REFLEX=off\|on\|boost`, live) through `VK_NV_low_latency2`: `vk_reflex.c` the extension's calls, `vk_reflex_frame.c` the runtime's side (the sleep before the game's frame update, the source frame's markers and present id, and out-of-band present markers that assign generated frames to that source) |

To target 120 displayed fps, select **Frame generation: 120 fps** under Graphics / Performance, or set
`framegen = 120` in the installation's `mkw.ini`. Keep `fps = auto` so the game can choose 60 or 30 without running
in slow motion. Reaching the target requires a 120 Hz or faster display and either 60 game fps with 2x generation or
30 game fps with an engine that supports 4x. FSR 3.1 generates one frame per game frame, so it reaches 60 displayed
fps from 30 game fps. With a 4x engine, 20 game fps produces at most 80 displayed fps and 15 produces at most 60.
Display refresh and available swapchain slots can lower these rates further. On fixed-refresh screens where the output
does not divide the refresh evenly (for example 120 fps at 144 Hz), the menu warns about uneven motion.
Frame generation adds latency and can smear fast motion. This option is an output target, not a measured GPU preset.
