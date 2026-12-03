# runtime/ui/overlay

The native UI's in-game overlay: with `MKW_UI=native` (opt-in: `classic` is the default) F1, Esc and the controller's menu
shortcut show this instead of the classic menu, in the look of the start screen ([ui/kit](../kit/README.md)). With
`MKW_UI=classic` nothing here draws and the classic menu ([ui/menu](../menu/README.md)) is as it was.

It is drawn inside the menu's own frame: the open state, the game's idle pad while it is open and until every button
is up after it closes (`input_menu`), the Dear ImGui context, its Vulkan back end and the HDR composition are
`ui/menu/menu.cpp`'s, which calls in at four places (the fonts, "is there something to draw", the layout, the
window's events) and draws the classic menu when this one cannot (its fonts could not be made).

Tabs, left to right (LB / RB, or the focus along the bar): **Game** (the game's picture, live, in a tile that goes
back to it; Continue; Restart game, after a question: the game ends as with Quit game and starts again at once,
straight in, so the settings read at start apply (`rt_restart_game`, `core/boot/main.c`); Quit game, after a question:
when a start screen started the game it offers Close game, which
ends the game and brings the start screen back, and Quit application, which ends everything as the window's close
button does; else Quit game alone), every tab a mod registered for the overlay (`mkw_ui.h`
`MKW_UI_TAB_OVERLAY`: there while its registration is, so it comes and goes with the mod), **Settings** (the start
screen's page, [ui/pages](../pages/README.md) `pages::settings`, with "after restart" under a setting the game reads at
start, and the mods' own tabs of the classic menu), **Mods** (what is installed, read only; a mod's Options page opens
over the list). A mod's tab and pages are drawn by the start screen's renderer of descriptors
([ui/shell](../shell/README.md) `shell_modpage`); one that says `MKW_UI_PRESENT_DRAWER` opens as the start screen's
drawer over the tab (or the page over it), which gets no button while it is up, and Back closes it. The mods' toasts
are drawn at the top right whether the overlay is
open or not; one that can be pressed (`mkw_ui.h` `MkwUiToast`) is pressed while the overlay is open (a click on its
card, or the button it names), since the input is the game's while it is closed. A mod's question (`MkwUiApi.ask`)
shows over the overlay while it is open and waits while it is closed.

The game's own text entry: when the game asks for text (`nn::swkbd`, [sdk/swkbd](../../sdk/swkbd/README.md); the request
waits in `ui/menu/text_entry.h`) the overlay shows the kit's number pad, for a number or a code, or its keyboard, for
any other text, over the game or over the open overlay, with all of the input (controller, keys, mouse, a finger)
until it is answered. With `MKW_UI=classic`, or when the overlay's fonts could not be made, the menu's own keypad is
drawn as before.

The picture behind: opening, the game's picture shrinks into the Game tab's tile in 480 ms and the page comes in under
it; closing, it grows back in 350 ms (MKWMP's launcher's recipe). It is the picture the present path already copies
for a plugin's overlay (`plugin/plugin_overlay.cpp`), whole while it moves and at the tile's size afterwards. On an
HDR10 swapchain there is no such copy: the overlay fades in over the game, dimmed to 8 %.

| File | What it is |
|---|---|
| `overlay.h` | The calls of `ui/menu/menu.cpp`, `ui/menu/menu_sdl.cpp` and `plugin/plugin_overlay.cpp` into the overlay, and the two it makes back into the plugins' overlay (the picture's and a mod's texture as Dear ImGui's ids) |
| `overlay_host.cpp` | The host: the kit's fonts for the menu language added to the menu's atlas (baked at 1080 lines at most), the theme from the settings, the input of a frame (keyboard, mouse and a finger from the window's events through the start screen's `InputMap`; the controller from the game's own input by its layout), the view driven on the context's background list, the toasts' own `kit::Ui` (which gets the press on a card and the card's button while the overlay is open), the registry's questions, the game's text entry (the request taken from `ui/menu/text_entry.h` each frame, given all of the input while it is up, its answer handed back), and what the view asks (close, quit, restart, back to the start screen when one started the game: `rt_from_start_screen`, `core/boot/main.c`; the list of mods, the picture) |
| `overlay_view.h`, `overlay_view.cpp` | A frame between the kit's `BeginFrame` and `EndFrame`, without SDL or Vulkan: the tab bar, the tab shown and its transition, the hint bar, Back (a page may take it, a capture of the settings holds it), the pages a tab or a mod asks to open over a tab, and the picture on its way. A test drives it on a headless context |
| `overlay_entry.h`, `overlay_entry.cpp` | The game's text entry without SDL, Vulkan or the runtime: a request (digits or text, the prompt, the starting text, the lengths, a password) opened as the kit's keyboard on a `kit::Ui` of its own, and what closed it as the request's answer. A test drives it on a headless context |
| `overlay_anim.h` | The opening and the closing as pure functions of one number: where the picture is and how round, how opaque the ground, the tab bar, the content and the hint bar are |

Tests: `tests/ui/overlay/` (the animation's numbers, the view with a fake mod's tab in the real registry, the text
entry's number pad and keyboard, golden images). The host needs the running game.

Not here yet: a way back to the start screen without closing the game (the menu has none either), the mods
turned on and off in the game.
