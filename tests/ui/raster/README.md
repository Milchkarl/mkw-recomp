# tests/ui/raster

The rasteriser's own test.

| File | What it checks |
|---|---|
| `test_ui_raster.py` | Builds `t_ui_raster.cpp` with ImGui's four `.cpp` files and `../harness/` (compiler from `$CXX`, else `clang++`, `g++`, `zig c++`) and runs it against `../golden/`; `UPDATE_GOLDEN=1` rewrites the goldens |
| `t_ui_raster.cpp` | Draws four images with `ImDrawList` in a headless ImGui context, renders each twice (same bytes), compares with its golden and checks that two half-alpha triangles sharing an edge blend that edge once; `t_ui_raster GOLDEN_DIR OUT_DIR` |