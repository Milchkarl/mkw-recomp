# runtime/ui/shell

The native UI's shell: what is on screen and who put it there. The registry of what the runtime and the mods
registered, and the native start screen that draws it with [ui/kit](../kit/README.md): the window, the page stack
with the launcher's transitions, the header and the hint bar, the routing of page ids to the core pages
([ui/pages](../pages/README.md)) and to the mods' pages, and the one Play sequence. The in-game overlay
([ui/overlay](../overlay/README.md)) draws the same registry with the same renderer of a mod's page.

Which start screen runs: `MKW_UI=native|classic` in the environment, else `shell` under `[ui]` in `mkw.ini`
(`MKW_SHELL`), `classic` by default: the start screen as it was (`ui/launcher/launcher.cpp`), whose files
stay as they were; `core/boot/main.c` picks one. The look is `ui_theme` (`light`, `dark`) and `ui_contrast`
(`low`, `normal`, `high`, `higher`) in the same section.

Page ids (`pages/common/pages.h` `ShellCtx.open`): `home`, `settings[/<tab>]`, `mods[/<mod folder>]`, `setup`, `update`,
`profiles`, `whats_new`, `about`, `tools`, and `mod:<mod folder>/<page>` for a page a mod registered through
`plugin/mkw_ui.h` (Mods > a mod > Options opens `mod:<folder>/options`). The home is always the bottom of the stack:
opening `home` goes back to it. A mod's page that says `MKW_UI_PRESENT_DRAWER` (`mkw_ui.h`) is not put on the stack:
it opens as the drawer from the right over the page on top, which stays drawn, dimmed and without input, until Back
(or a click beside it, or `MkwUiApi.open(NULL)`) closes it; a page opened while it is up closes it first.

| Folder | What it holds |
|---|---|
| [registry/](registry/README.md) | The UI registry the runtime and the mods register into, and whose each mod's texture is |
| [host/](host/README.md) | The start screen's process side: its entry (`host/shell.h`), the SDL window and input, Play, textures and its look |
| [view/](view/README.md) | What is drawn: the frame, the page stack, a mod's page and drawer, toasts and questions |

Tests: `tests/ui/shell/` (the routes, the stack, the view and a fake mod on a headless context, golden images of the
home and a mod's page), `tests/runtime/test_ui_registry.py` (the registry).

Not here yet: the desktop shortcut's card of the classic main page (the Tools page has the button).
