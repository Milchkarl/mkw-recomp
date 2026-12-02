# docs/themes

Themes for the new interface (Settings > General > Interface: New): how to make one, and an example. A theme is a mod
like any other: a folder in the game folder's `mods/` with a `theme.ini` (ours) or a `theme.yaml` (a Base16 scheme).
It is picked in Settings > General > Theme, where it shows by its name beside Light and Dark, or by turning it on in
the Mods page (shown with its colours and a Theme mark; off goes back to Light or Dark); it changes the start screen
and the in-game menu at once. A zip with that folder installs from the Mods page or GameBanana as any mod does.

| Folder | What it holds |
|---|---|
| [midnight/](midnight/README.md) | An example `theme.ini` over the dark base |

## theme.ini

```ini
[theme]
name = Midnight       ; shown in the Theme row (the folder's name if left out)
author = you
base = dark           ; light or dark: every colour and shape left out comes from it

[colors]
accent = #FF5C7A      ; #RRGGBB, or #AARRGGBB with transparency

[shape]
radius_card = 8       ; corner radii and lines, in units of a 1080-line screen
```

Every key is optional. `[colors]`: `background`, `surface` (cards, text boxes), `surface_alt` (quiet cards, the
dock), `modal`, `text`, `text_muted`, `text_faint`, `accent`, `accent_soft`, `on_accent` (text on the accent),
`rule`, `bar`, `good`, `warn`, `bad`, `dim` (the veil behind dialogs), `focus_fill` (under the focus ring), `track`,
`knob`, `hover`, `pressed`, `glyph`, `on_glyph` (the controller's button discs), `toast`, `outline`.
`[shape]` (allowed range): `radius_control` (0-44), `radius_card` (0-44), `radius_tile` (0-80), `radius_toast`
(0-44), `radius_sheet` (0-60), `radius_ring_tile` (0-88), `radius_dock` (0-70), `ring` (2-12), `ring_tile` (2-14),
`outline` (1-6), `rule` (1-4). The layout (rows, tiles, margins, text sizes) is not a theme's: it stays the same.

The player's Contrast setting still applies over a theme, and text is always pushed to at least 4.5:1 against what
it sits on, so a theme cannot make the menus unreadable. A key the runtime does not know, a colour that is not one
or a size out of range is skipped and named in the log (`ui: theme <folder> ...`).

## Base16

A [Base16](https://github.com/tinted-theming/home) scheme works as it is: save it as `theme.yaml` in the mod's
folder. Its sixteen colours are spread over the palette (base00 the background, base01 the cards, base02 the focus
and tracks, base03-05 the text, base0D the accent, base08 / 0A / 0B bad, warning and good); dark or light from its
`variant:`, else from how dark base00 is.

The code: `runtime/ui/kit/theme/kit_theme_file.cpp` (reading) and `runtime/ui/shell/host/shell_themes.cpp` (finding).
