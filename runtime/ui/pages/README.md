# runtime/ui/pages

The native start screen's core pages (owner 0 of the UI registry), drawn through [ui/kit](../kit/README.md) inside the
[shell](../shell/README.md)'s content area. The contract is `common/pages.h` (`ShellCtx`, `PageRect`, one function per page,
`pages::title`). A page reads and changes state only through the runtime's UI-free logic, never with ImGui windows.

The smaller pages (setup, update, profiles, whats_new, about, tools) are each two files: `<page>_view.cpp` draws from a
plain snapshot struct and answers with what the player asked for, and never calls the runtime, so `tests/ui/pages`
rasterises it with fake states; `<page>.cpp` is the glue that fills the snapshot every frame and makes the calls
(`setup_start`, `update_fetch_start`, `players_list`, `tool_start`, `lastrun_state`... the same as ui/launcher does).

| Folder | What it holds |
|---|---|
| [common/](common/README.md) | What every page shares: the contract (`common/pages.h`), the layout helpers, what the glue asks the machine and the pages' header titles |
| [about/](about/README.md) | The About page |
| [explorer/](explorer/README.md) | The file explorer: its drawer and its machine side |
| [get_mods/](get_mods/README.md) | The Get Mods page (GameBanana): its data, its view, its network side and its glue |
| [home/](home/README.md) | The home: tiles, dock, top bar and hint bar |
| [mods/](mods/README.md) | The Mods page and what GameBanana said of an installed mod |
| [profiles/](profiles/README.md) | The Profiles page |
| [settings/](settings/README.md) | The Settings page over the menu's settings recorder |
| [setup/](setup/README.md) | The game files' setup page |
| [tools/](tools/README.md) | The Tools page |
| [update/](update/README.md) | The Update page |
| [whats_new/](whats_new/README.md) | What's new: the releases' notes |

Settings and Mods are split the same way, with a source class instead of a snapshot (`SettingsSource`, `ModsSource`):
the view asks it for the rows and tells it what the player did. Their only Dear ImGui windows are the ones a mod's
older pages need (a mod's tab of the in-game menu's settings, a mod's `MkwPage` options), which the runtime draws with
Dear ImGui's own widgets. Get Mods is split the same way (`GetModsSource`), with the network side in its own file. Not in
the Mods page yet: updates of a mod (the runtime's logic knows none).

Not carried over from the start screen's pages yet: choosing another game folder (it restarts the start screen), Add to
Steam (it draws the library images with the start screen's renderer) and the GPU warning card; see the TODOs in each file's header.

Tests: `tests/ui/pages/`.
