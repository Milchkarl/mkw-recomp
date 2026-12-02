# runtime/ui

Menu (F1) and performance overlay (F10) with Dear ImGui, drawn on the present path (`gfx_present.c`), and the start
screen, before the game. Every subfolder with headers is on the include path (`tools/build/build.py`): `#include` goes
by name.

| Folder | Contents |
|---|---|
| [menu/](menu/README.md) | Menu core, look, settings tabs and rows, control remapping |
| [launcher/](launcher/README.md) | Start screen and setup of the game files |
| [glyphs/](glyphs/README.md) | Button icons matching the controller, in the game and in the menu |
| [kit/](kit/README.md) | The native UI's widget kit (MKWMP's look on ImGui draw lists: theme, fonts, icons, widgets, focus and navigation), for its start screen and overlay |
| [shell/](shell/README.md) | The native UI's shell: the registry of pages, tabs, home items and toasts (the runtime's and the mods' plugins') with the build pass that turns a page into descriptors for the kit, and the native start screen (`MKW_UI=native`, opt-in: `classic` is the default): its window, page stack, routing, the mods' pages drawn from their descriptors, and the Play sequence |
| [pages/](pages/README.md) | The native start screen's core pages (Settings is the overlay's too) |
| [overlay/](overlay/README.md) | The native in-game overlay (`MKW_UI=native`): in the menu's frame instead of the classic menu, tabs Game, the mods' own, Settings and Mods, the game's picture shrinking into the Game tab's tile, and the mods' toasts over the game |
| `fonts/` | Nunito in four weights (SIL OFL 1.1, the kit's), Roboto (Apache-2.0), Noto Sans Arabic cut to its joined letters (SIL OFL 1.1, `tools/i18n/arabic_font.py`) and the Hindi syllables drawn from Noto Sans Devanagari (SIL OFL 1.1, `tools/i18n/devanagari_font.py`), licenses next to them |
