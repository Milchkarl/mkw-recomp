# tests/ui/overlay

The native in-game overlay ([runtime/ui/overlay](../../../runtime/ui/overlay/README.md)) without the game.

| File | What it is |
|---|---|
| `t_ui_overlay.cpp` | The driver: the picture's way into its tile and back (`overlay_anim.h`), the view on a headless context (opening with the picture and without, closing, the tabs with LB / RB and the focus, Continue, Back, Quit game and its question, Restart game and its question, the question's two answers when a start screen started the game (Close game, Quit application), the Settings page's `ShellCtx`, the Mods tab and a mod's Options page over it), a fake mod in the real registry (its overlay tab coming and going while the overlay is open, its build for the game's host, pages it asks to open, a tab that names a page, a hidden and a disabled one, a page of the runtime's own it asks for, a build's question that goes with the overlay and comes back with it, a tab of laps by people with avatars and a bar, a page that opens as a drawer over the tab or over a page: every button its own, Back, `open(NULL)`, a click beside it, a page opened from it, the overlay's next opening, its page gone), the game's text entry (`overlay_entry.h`: a number typed on the kit's number pad with the controller and the keys, cancelled, withdrawn, and a text on the kit's keyboard), and the golden pictures `tests/ui/golden/overlay_*.png` |
| `t_imgui_vk_alloc.cpp`, `test_imgui_vk_alloc.py` | ImGui's Vulkan back end on fake Vulkan functions: a failed vertex buffer allocation when the menu opens skips that frame, maps no freed memory and draws again on the next one (#950, #1103; the code before the fix crashes on it). Needs the Vulkan headers (`VULKAN_SDK` or the system's) |
| `test_ui_overlay.py` | Builds the driver with `overlay_view.cpp`, `overlay_entry.cpp`, `shell_modpage.cpp`, `shell_stack.cpp`, `registry.c`, the kit, ImGui and [the harness](../harness/README.md), and runs it. `uv run pytest tests/ui/overlay/test_ui_overlay.py`; `UPDATE_GOLDEN=1` rewrites the goldens |

Not covered: `overlay_host.cpp` (the menu's frame, Vulkan, the window's events, the game's pad, the text entry's
request and its waiting thread in `ui/menu/text_entry.cpp`), which needs the running game.
