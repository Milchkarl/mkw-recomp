# runtime/ui/pages/get_mods

The Get Mods page (GameBanana): its data, its view, its network side and its glue.

| File | What it is |
|---|---|
| `get_mods_parse.h`, `get_mods_parse.cpp` | The Get Mods page's data (a card, a mod's page and files, the list, an install's state) and the reading of `tools/mod/gamebanana.py`'s event lines, a 1-Click link, the categories of a page and a size's text; no window, process or file |
| `get_mods_view.h`, `get_mods_view.cpp` | The Get Mods page over a `GetModsSource`: search with the on-screen keyboard, the orders (most downloaded, newest, most liked) and the page's categories as chips, a grid of cards with the mod's picture (the kit's tile), pages (buttons, LB / RB), the NSFW choice (Y; the pictures of a mature mod are asked blurred), a mod's page in a drawer (author, license, rating, screenshots enlarged with A, files with Install behind a question and the risk to accept, GameBanana's page, the description), the install's progress card and its result as a toast, a failed list with Try again |
| `get_mods_gb.h`, `get_mods_gb.cpp` | The page's network side: `tools/mod/gamebanana.py` as one child process at a time with a queue (list, a mod's page, a download into `<game>/mods/.downloads`) read by a thread of ours, and the preview pictures (a second process fetches them into `<game>/mods/.gamebanana/img`; they are decoded here, blurred as a dozen pixels when asked, and made textures by the shell's texture service) |
| `get_mods.cpp` | `pages::get_mods` (id `get_mods`, `get_mods/<GameBanana mod id>`): the source over `get_mods_gb.cpp`; an install hands the downloaded file to the Mods page's own import (`mods_pick`, `mods_import_start`) and tells the shell when it is done (`shell_mods_changed`); an archive of several mods goes on in the Mods page; NSFW mods are `MKW_GB_MATURE`; `shell_gb_install` keeps a 1-Click link (`--gb-install`) for the page to open |
