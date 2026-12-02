# tests/ui/kit

The UI kit's test (`runtime/ui/kit`): its logic on a headless ImGui context, and its gallery against golden images.

| File | What it checks |
|---|---|
| `test_ui_kit.py` | Builds `t_ui_kit.cpp` with the kit's sources, ImGui's four `.cpp` files and `../harness/` (compiler from `$CXX`, else `clang++`, `g++`, `zig c++`), requires the kit to build without a warning under `-Wall -Wextra`, and runs it against `../golden/`; `UPDATE_GOLDEN=1` rewrites the `kit_*.png` goldens (and compresses them), `MKW_UI_KIT_FULL=<folder>` also writes every page at 1920 x 1080 to look at |
| `t_ui_kit.cpp` | The theme's contrast rule (text at 4.5:1 on every surface, 8 palettes) and stage fit; easings, spring, tween and toast timing; wrap and trim with the embedded Nunito; focus and navigation (rows, groups, sidebar, dock, held-direction repeat, focus memory), pointer taps and drags, the choice row's modal, a stack of two modals, the on-screen keyboard with typed keys, the number pad a request for digits opens (controller, typed digits, taps, its limits, Enter and Esc); controllers (the family of each SDL3 gamepad type, the button of a role in either layout, glyph widths, the family the hint bar draws, the vertex count of the two pages); then every gallery page at 960 x 540 against its golden (`rows`, `home`, `modal`, `pads` and `glyphs` also in the dark theme, `rows` at the highest contrast), each rendered twice to the same bytes; `t_ui_kit GOLDEN_DIR OUT_DIR [--full]` |
