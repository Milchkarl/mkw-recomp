# runtime/ui/pages/home

The home: tiles, dock, top bar and hint bar.

| File | What it is |
|---|---|
| `home.cpp` | `pages::home` (declared in the shell's `shell_view.h`): the player's chip, the update on offer and the mods' cards and side entries as chips at the top, the three tiles (Play, Get Mods, Game files) with the focused one's title above, the state line (the game files, the GPU, the last run's end), the dock (Play, the mods' icons, Mods, Settings, What's new, Tools, Fullscreen, Quit), and the mods' shortcuts in the hint bar (a mod's `Y` entry with its count: the button, a click or a tap opens its page, as a drawer when the page is one; the home has no use of its own for Y and X). The mods' items come from the UI registry (`mkw_ui.h` home items); nothing about any mod is written in it. Test: `tests/ui/shell` |
