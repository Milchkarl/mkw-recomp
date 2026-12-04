# i18n/game/1.9.0

The game texts that version 1.9.0 retagged (12 per language: the Spanish rally names' control tag went from `005F` to
`0052`), in the same `label<TAB>text` format as `../base/<lang>.tsv`. `tools/i18n/game_texts.py` reads them over
`../base/<lang>.tsv` and `../1.8.0/<lang>.tsv` when the game copy is 1.9.0 or later, so an older copy keeps its own tags.
The British English the other languages are over did not change them.

| File | Language |
|---|---|
| `ca.tsv` | Catalan |
| `gl.tsv` | Galician |
| `eu.tsv` | Basque |
