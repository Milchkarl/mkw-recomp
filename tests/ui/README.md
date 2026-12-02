# tests/ui

The native UI's headless tests: its drawings are rasterised on the CPU and compared with golden images, with no
window, GPU or back end.

| Folder | What it holds |
|---|---|
| [harness/](harness/README.md) | The CPU rasteriser of Dear ImGui draw data and the golden-image comparison the tests share |
| [raster/](raster/README.md) | The rasteriser's own test: shapes, text, clip rects and the fill rule |
| [kit/](kit/README.md) | The UI kit's test: its logic (focus, navigation, pointer, modals, keyboard, theme) and its gallery against golden images |
| [pages/](pages/README.md) | The core pages' tests: the smaller pages (setup, update, profiles, what's new, about, tools) with fake states, and Settings, Mods and Get Mods over fake sources, with golden images |
| [shell/](shell/README.md) | The start screen's shell and home: page ids, the page stack and its transition, the view with stub pages and a fake mod in the real registry, with golden images |
| [overlay/](overlay/README.md) | The in-game overlay's view: the picture's way into its tile, the tabs, a fake mod's tab in the real registry, with golden images |
| [golden/](golden/README.md) | The golden PNGs the tests compare with |