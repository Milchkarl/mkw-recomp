# runtime/ui/pages/common

What every page shares: the contract (`pages.h`), the layout helpers, what the glue asks the machine and the pages' header titles.

| File | What it is |
|---|---|
| `pages.h` | The contract: what a page gets from the shell and the page functions |
| `pages_titles.cpp` | `pages::title`: the translated header title of every page id (NULL for a mod's own page and unknown ids) |
| `pages_layout.h` | What the pages above share: the content column, scroll helpers, cards in a tone, wrapped text measured before it is drawn, a progress bar, a state line |
| `pages_env.h` | What their glue asks the machine: the program's folder, the releases' repository, opening a link |
