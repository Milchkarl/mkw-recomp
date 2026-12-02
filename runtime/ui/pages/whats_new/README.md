# runtime/ui/pages/whats_new

What's new: the releases' notes.

| File | What it is |
|---|---|
| `whats_new_view.h`, `whats_new_view.cpp`, `whats_new.cpp` | `pages::whats_new` (the home's bell): the releases' notes as MKWMP's What's New page, one card a release (version, date or Not released, This version, Pre-release, the notes through `kit::Doc`, each block a stop), under the update on offer (its button and the new release's highlights); the notes come from `tools/prepare/update.py releases` (GitHub's releases of the fork, asked when the page opens) through the cache `<game>/release-notes.txt`, so the page opens at once and offline |
| `whats_new_notes.h`, `whats_new_notes.cpp`, `whats_new_changelog.cpp` | The page's releases without a window, process or file: the cache's reading, `CHANGELOG.md`'s sections (built in with `#embed`: the notes before the first answer and those of a build that is no release), a release's own part (without the template's Install, Updating, Reporting and the tests), its highlights (the bold lead-ins of its items), the release in use (git describe's version too) and the list shown |
