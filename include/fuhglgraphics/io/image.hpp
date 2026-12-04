#pragma once

/// @file image.hpp
/// @brief G2b: glTF texture decoding without Qt — one entry point for PNG and JPEG.
///
/// glTF assets reference textures as PNG or JPEG. Until now the core delegated that to
/// `QImage`, so a Qt-free build (Linux Qt-free CI job, the planned editor 2.0) could not
/// show any textured asset — it logged "image not decoded" and fell back to the material's
/// color factor. `decodeImage()` closes that gap with the in-tree decoders
/// (`io/png.hpp`, `io/jpeg.hpp`), both built on `io/inflate.hpp` where needed.
///
/// Everything here is pure CPU: no GL context, no Qt, no exceptions — fallible calls
/// return `false` and describe the reason.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::io {

/// @brief Hard size limits of the decoders — checked on the *header*, before any buffer is
/// allocated, so a few bytes claiming 65535 x 65535 cannot demand gigabytes (decompression /
/// allocation bomb). 16384 matches the largest common `GL_MAX_TEXTURE_SIZE`; 2^27 pixels is
/// 512 MiB of RGBA8 (e.g. 16384 x 8192).
constexpr int kMaxImageSide = 16384;
constexpr std::size_t kMaxImagePixels = std::size_t{1} << 27;

/// @brief True when a `width` x `height` image is within the decoder limits (and non-empty).
inline bool imageSizeAllowed(std::size_t width, std::size_t height) {
    return width > 0 && height > 0 && width <= static_cast<std::size_t>(kMaxImageSide) &&
           height <= static_cast<std::size_t>(kMaxImageSide) && width * height <= kMaxImagePixels;
}

/// @brief Decoded image in the one layout the renderer consumes: 8-bit RGBA, top-down
/// rows, `rgba.size() == width * height * 4`. Transparent = alpha 0 where the source
/// format has transparency (PNG alpha/tRNS; JPEG has none and yields alpha 255).
struct ImageData {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;

    /// @brief True when the buffers describe a complete image.
    bool valid() const {
        return width > 0 && height > 0 &&
               rgba.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    }
    /// @brief Pixel `(x, y)` as a 4-byte pointer (`nullptr` outside the image).
    const unsigned char* pixel(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) return nullptr;
        return &rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                      static_cast<std::size_t>(x)) * 4u];
    }
};

/// @brief Which container the bytes hold, decided by magic bytes (not by file extension —
/// glTF `mimeType` and `uri` are frequently wrong in the wild).
enum class ImageFormat { Unknown, Png, Jpeg };

/// @brief Sniffs the container format of `bytes`.
ImageFormat sniffImageFormat(const unsigned char* bytes, std::size_t size);

/// @brief Decodes PNG or JPEG bytes to RGBA8, choosing the decoder by magic bytes.
/// @param bytes Image container; @param size Size in bytes.
/// @param image Receives the decoded pixels on success.
/// @param error Optional: reason on failure.
bool decodeImage(const unsigned char* bytes, std::size_t size, ImageData& image,
                 std::string* error = nullptr);

/// @brief Convenience overload for `std::vector<unsigned char>` callers (glTF buffers).
bool decodeImage(const std::vector<unsigned char>& bytes, ImageData& image,
                 std::string* error = nullptr);

} // namespace fuhglgraphics::io
