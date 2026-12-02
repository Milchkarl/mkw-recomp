# runtime/ui/pages/explorer

The file explorer: its drawer and its machine side.

| File | What it is |
|---|---|
| `explorer.h`, `explorer.cpp` | The file explorer, a drawer from the right over a `FileSource` (after MKWMP's picker): the places (home, Downloads, Desktop, Documents, cards and drives with their free space, Steam's libraries, `This computer`), Up, the path's box (the on-screen keyboard) and Go, the path's steps, the open folder's list (folders first, natural order, date and size), the footer's note, Open in file manager and Use this folder; three modes: browse a folder and what is under it (a mod's files), pick a file by its extensions, pick a folder; A, B, X, Y, LB / RB, Start; and the path rules it goes by |
| `explorer_fs.h`, `explorer_fs.cpp` | The explorer's machine side: the places, the listings and the system's file manager through `runtime/platform` (`plat_dir_list`, `plat_volumes`, `plat_open_folder`; none in Steam's Gaming Mode) and SDL's user folders; the explorer's words in the menu language |
