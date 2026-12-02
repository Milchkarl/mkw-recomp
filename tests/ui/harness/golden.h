// Golden-image files for the UI kit's tests: PNG write/read and a tolerant comparison with a diff image.
#pragma once

#include <string>

#include "raster.h"

namespace uitest {

bool png_write(const std::string& path, const Image& img); // 8-bit RGBA, stored (uncompressed) deflate
bool png_read(const std::string& path, Image& img);        // through stb_image

struct GoldenOptions {
    int tolerance = 2;          // a pixel differs when any channel is off by more than this (0..255)
    double max_ratio = 0.004;   // fraction of pixels allowed to differ: ImGui's arcs use sinf/cosf, whose last bits differ
                                // between C libraries, moving a few anti-aliased edge pixels (g++/glibc against zig on Windows:
                                // 66 of 46 592 in raster_shapes, 29/11/2026)
};

// Compares `actual` with <golden_dir>/<name>.png.
// - UPDATE_GOLDEN set to anything but "" or "0" in the environment: writes the golden and returns true.
// - golden missing or of another size: writes <out_dir>/<name>.actual.png, returns false.
// - too many differing pixels: writes <out_dir>/<name>.actual.png and <name>.diff.png (differences amplified,
//   differing pixels in red over a dimmed actual), returns false.
// Prints one line per call to stdout; `msg` (if not null) receives the reason on failure.
bool golden_check(const std::string& golden_dir, const std::string& out_dir, const std::string& name,
                  const Image& actual, const GoldenOptions& opt = GoldenOptions(), std::string* msg = nullptr);

} // namespace uitest
