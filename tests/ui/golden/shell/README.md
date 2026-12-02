# tests/ui/golden/shell

The start screen's shell's images.

| File | Drawn by |
|---|---|
| `shell_*.png` | `../../shell/t_ui_shell.cpp`: the start screen's home with a fake mod's items (`shell_home`, `_dark` in the dark theme with the mod's dock icon focused), without a mod and without game files (`_plain`), the mod's `[sidebar \| content]` page (`shell_mod_page`) and a core page's header and hint bar around a stub (`shell_page`), a page of laps by people (avatars, a time, a second line), a name's field, bars and a document (`shell_mod_extras`), the home with a count on a dock icon, pictures as icons and a toast that can be pressed (`shell_home_badges`; the font atlas stands in for the mod's picture), a mod's welcome step as the start screen opens it (`shell_welcome`), and a mod's page in Brazilian Portuguese, every text from the mod's catalogs (`shell_mod_lang`; the frame around it stays English, the only language the test has of the runtime's own text), at 960 x 540 |
