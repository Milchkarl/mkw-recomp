# runtime/ui/kit/theme

The look's tokens: palettes, contrast steps, metrics, type scale and motion (`kit::Theme`); a new look starts here.

| File | What it is |
|---|---|
| `kit_theme.h`, `kit_theme.cpp` | `kit::Theme`: palettes (light, dark), contrast steps 0.6 / 1.0 / 1.5 / 2.0 with text held at 4.5:1, metrics, type scale, motion; `FitStage` (scale = height / 1080); tile gradients |
| `kit_theme_file.h`, `kit_theme_file.cpp` | A community theme's text into a palette and shapes over the light or dark base: our `theme.ini` (`[theme]` name, author, base; `[colors]` any palette field; `[shape]` radii, ring, outline, rule within a range) and Base16 schemes (`theme.yaml`, its 16 colours spread over the palette). Pure; what a file gets wrong is skipped and told in `warnings`; the contrast steps still apply on top. Guide for authors: `docs/themes/README.md`. Test: `tests/ui/kit` (`test_theme_file`) |
