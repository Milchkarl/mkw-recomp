# runtime/ui/kit

The native UI's widget kit: the MKWMP launcher's look (tokens, Nunito, line icons, focus ring, rows, tiles, dock,
modals, toasts, on-screen keyboard and number pad) drawn on a Dear ImGui draw list, with its state in one instance (`kit::Ui`). Dear
ImGui is the drawing layer only: no ImGui windows, widgets or input. The start screen (SDL_Renderer) and the in-game
overlay (Vulkan) are meant to share it; nothing draws with it yet (phase 0 of the native UI).

Pure by rule: no SDL, no Vulkan, no files, no `cfg`, no plugin API, no globals. A host gives it a draw list, the
target's size, the time and a `kit::Input` every frame. Sizes are stage units (1080 high whatever the window).

Ported from [MKWMP](https://github.com/anarqz/mkwmp) (`native/probe/src/ingame`, `launcher/src/Mkwmp.App/Themes` and
`Controls`, commit 77bbef6), released under MIT in this repo by its author; each file's header names what it came from.

| Folder | What it holds |
|---|---|
| [theme/](theme/README.md) | The look's tokens: palettes, contrast steps, metrics, type scale and motion (`kit::Theme`); a new look starts here |
| [text/](text/README.md) | Text and pictures: the embedded fonts, text layout, line icons and the document renderer |
| [pads/](pads/README.md) | The controllers' pictures and their buttons' glyphs |
| [widgets/](widgets/README.md) | The kit's interface (`widgets/kit.h`) and its core: frame, focus, widgets, layers, input, animation, toasts and the gallery |

The hint bar and a binding's controller cell draw the glyphs of the controller in use: the host calls
`Ui::SetPadFamily(family, layout)` from the device used last, as `MKW_BUTTON_ICONS` = auto and `MKW_PAD_LAYOUT` decide
(`PadFamily::Keyboard` for key caps whatever is held; after a key or the mouse the kit shows key caps by itself). The
default is `Generic` with the bottom button accepting: Xbox letters.

Tests: `tests/ui/kit/` (logic checks and the gallery against golden images, no window or GPU).

Not here yet (later phases): layout containers, page stack and transitions, a text field with caret / IME / clipboard,
CJK and Arabic fallback fonts (the hook is `FontSpec.fallbacks`), images and thumbnails beyond a tile's picture,
virtualised lists, drop-downs, tooltips, flick scrolling.
