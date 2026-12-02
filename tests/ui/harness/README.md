# tests/ui/harness

Golden-image test harness for Dear ImGui drawings, with no window, GPU or back end: a draw function runs in a headless context, its `ImDrawData` is rasterised on the CPU into an RGBA8 image and compared with a PNG in `tests/ui/golden/`. Test-only code; nothing here is linked into `mkw`.

| File | What it is |
|---|---|
| `raster.h`, `raster.cpp` | `uitest::raster_draw_data`: triangles with per-vertex colour, bilinear samples of the font atlas, per-command clip rects (as the Vulkan back end sets its scissor), top-left fill rule and the back ends' "source alpha, one minus source alpha" blend, rounded to 8 bits per draw. Single thread, plain float math (build with `-ffp-contract=off`), no SIMD: the same bytes on every compiler. `uitest::render_frame` makes a context with no back end, builds the default font atlas, runs the draw function for two frames (the first lets windows size themselves) and returns the second one's image |
| `golden.h`, `golden.cpp` | `uitest::golden_check(golden_dir, out_dir, name, image, options)`: PNG writer (stored deflate, no library) and reader (`runtime/third_party/stb/stb_image.h`), a per-channel tolerance (default 2) and a ratio of differing pixels (default 0.004: the C library's sinf/cosf moves a few anti-aliased edge pixels between compilers). On failure it writes `<name>.actual.png` and `<name>.diff.png` (differing pixels in red) to `out_dir`. With `UPDATE_GOLDEN=1` in the environment it rewrites the golden and passes |
| `ui_sources.py` | `tree(top)` and `src(top, name)`: the include folders of `runtime/ui/kit`, `pages` and `shell` (split into subfolders) and a source found by its name in them, for the tests' Python that builds them |

The rasteriser's own test is `tests/ui/raster/t_ui_raster.cpp`, run by `tests/ui/raster/test_ui_raster.py` (compiler from `$CXX`, else `clang++`, `g++`, `zig c++`). Regenerate goldens with `UPDATE_GOLDEN=1 uv run pytest tests/ui/raster/test_ui_raster.py` and look at the PNGs before committing them.

## A test for the kit's gallery

A second driver, `tests/runtime/t_ui_kit_gallery.cpp`, goes beside `t_ui_raster.cpp` and `test_ui_kit_gallery.py` copies `test_ui_raster.py` with the kit's sources added to the compile line. The driver is a `main` that, for each gallery page, calls

```cpp
uitest::Image img = uitest::render_frame(w, h, bg, [](void* p) { kit_gallery_draw(*(int*)p); }, &page);
uitest::golden_check(golden_dir, out_dir, "kit_<page>", img);
```

so the kit only has to provide `void kit_gallery_draw(int page)` (windows and widgets drawn in the current ImGui frame, no backend calls) and `int kit_gallery_pages()`. Text should use the default font (`render_frame` adds it when `setup` adds none), or a font the `setup` callback loads from `runtime/ui/fonts/`.
