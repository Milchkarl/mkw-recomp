# runtime/ui/pages/mods

The Mods page and what GameBanana said of an installed mod.

| File | What it is |
|---|---|
| `mods_meta.h`, `mods_meta.cpp` | What GameBanana said of a mod installed from there: `<mod>/.gamebanana/info.json` (written by `tools/mod/import.py` from what `gamebanana.py` left beside the download) read into a `ModMeta` |
| `mods_view.h`, `mods_view.cpp` | The Mods page over a `ModsSource`: import a zip or a folder (picked in the file explorer; pick, name, the risk to accept, progress, result, an archive's variants), "Installed" with the All / On / Off / Updates filters, a line a mod (A: its details in a drawer; Update, Options and the switch as stops; X on / off, Y all off and back on), the conflicts' question, the drawer (a GameBanana mod's picture, author, version and category; switch, warnings, Options, Contents: its files in the file explorer; the file installed and when, its counts, its page and description; Delete behind a question) |
| `mods.cpp` | `pages::mods`: the source over the runtime's mods logic (`ui/launcher/mods.h`); Options opens `mod:<folder>/options` when the mod registered that page through `mkw_ui.h`, else the older `MkwPage` options (`ui/launcher/mod_page.h`) in a Dear ImGui window over the page; tells the shell when the set of enabled mods changed (`shell_mods_changed`) |
