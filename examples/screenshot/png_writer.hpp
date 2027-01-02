#pragma once

// PNG files for the doc/CI screenshots, written with io::encodePng (no libpng/zlib).
//
// Lossless: the pixels are byte-identical to the frame buffer, so the CI perceptual
// diff (docs/screenshot_diff.py) is unaffected. A 1280x720 render is typically
// 0.1-1 MB instead of the 3.7 MB of uncompressed ("stored") blocks this file used to emit.
//
// Every successful write prints one uniform line, so each demo reports how long it took:
//   [demo] wrote out.png  1280x720  412 KB  after 3.85 s
// (time since process start: scene build + bake + render + encode).

#include <fuhglgraphics/io/png.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace fuhglgraphics::screenshot {

namespace detail {

/// Process start (static initialisation happens before main), for the timing line.
inline const std::chrono::steady_clock::time_point kProcessStart = std::chrono::steady_clock::now();

} // namespace detail

/// @brief Writes an 8-bit RGBA image as PNG (bottom-up `rgba` buffer, row 0 = bottom).
/// Stored as RGB when the image is fully opaque. Returns false on I/O error.
inline bool writePng(const char* path, const unsigned char* rgba, int width, int height) {
    if (!path || !rgba || width <= 0 || height <= 0) return false;
    const std::vector<unsigned char> png = io::encodePng(rgba, width, height, true);
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    if (ok) {
        const double secs =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - detail::kProcessStart).count();
        std::printf("[demo] wrote %s  %dx%d  %zu KB  after %.2f s\n", path, width, height, png.size() / 1024, secs);
        std::fflush(stdout);
    }
    return ok;
}

} // namespace fuhglgraphics::screenshot
