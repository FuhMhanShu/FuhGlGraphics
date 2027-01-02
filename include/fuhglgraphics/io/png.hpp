#pragma once

/// @file png.hpp
/// @brief G2b: PNG decoder for glTF textures (RGB/RGBA/gray/palette, 1/2/4/8/16 bit), and an encoder for RGB(A)8.
///
/// Reference: PNG specification (ISO/IEC 15948). The decoder walks the chunk stream,
/// concatenates the IDAT payloads, inflates them with `io/inflate.hpp`, reverses the
/// per-row filters (None/Sub/Up/Average/Paeth) and expands to the single output layout of
/// `io/image.hpp` (RGBA8, top-down). CRC values are validated; unknown *critical* chunks
/// and interlaced files are rejected with a clear message instead of producing garbage.
///
/// Supported: color types 0 (gray), 2 (RGB), 3 (palette), 4 (gray+alpha), 6 (RGBA);
/// bit depths 1/2/4/8/16 (16-bit samples are reduced to their high byte, which is what an
/// 8-bit RGBA target can hold); tRNS transparency for gray/RGB/palette; chunks in any
/// order after IHDR.
/// Not supported: Adam7 interlacing (glTF exporters do not emit it) — rejected explicitly.

#include "image.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::io {

/// @brief One-shot PNG decoder.
///
/// ```cpp
/// io::PngDecoder decoder;
/// if (decoder.decode(bytes, size)) use(decoder.image());
/// else log(decoder.error());
/// ```
class PngDecoder {
public:
    /// @brief Decodes a complete PNG file image.
    bool decode(const unsigned char* data, std::size_t size);

    /// @brief The decoded image (valid after a successful `decode()`).
    const ImageData& image() const { return image_; }
    /// @brief Full-precision samples of a 16-bit grayscale PNG (color type 0, bit depth 16):
    /// width*height values, top-down rows. Empty for every other format. Heightmaps (DEM
    /// exports) need these; `image()` only keeps the high byte.
    const std::vector<std::uint16_t>& gray16() const { return gray16_; }
    /// @brief Human-readable reason of the last failure (empty on success).
    const std::string& error() const { return error_; }

private:
    /// @brief IHDR fields (PNG §11.2.2).
    struct Header {
        unsigned width = 0;
        unsigned height = 0;
        int bitDepth = 8;
        int colorType = 6;
        int compression = 0;
        int filter = 0;
        int interlace = 0;
    };

    bool readHeader(const unsigned char* data, std::size_t& offset, std::size_t size);
    /// @brief Walks all chunks: fills the IDAT buffer, the palette and the tRNS data.
    bool readChunks(const unsigned char* data, std::size_t& offset, std::size_t size);

    /// @brief Reverses the row filters in place (`raw` is the inflated IDAT stream).
    bool unfilter(std::vector<unsigned char>& raw) const;
    /// @brief Expands the unfiltered rows into `image_` (RGBA8).
    bool expandToRgba(const std::vector<unsigned char>& raw);

    /// @brief Channels per pixel of the source format (PNG table 11.1).
    static int channelsOf(int colorType);
    /// @brief Bytes per unfiltered row of the source format.
    std::size_t rowBytes() const;
    /// @brief Bytes per pixel used by the Sub/Paeth filters (min 1, PNG §9.2).
    int filterUnit() const;

    void reset();
    bool fail(const std::string& reason);

    ImageData image_;
    std::vector<std::uint16_t> gray16_;          ///< 16-bit gray samples (see gray16())
    std::string error_;

    Header header_;
    std::vector<unsigned char> compressed_;      ///< concatenated IDAT payloads
    std::vector<unsigned char> palette_;         ///< PLTE, 3 bytes per entry (RGB)
    std::vector<unsigned char> paletteAlpha_;    ///< tRNS alpha for color type 3
    bool hasTransparentKey_ = false;         ///< tRNS color key valid for gray/RGB
    unsigned transparentKey_[3] = {0, 0, 0}; ///< the key as raw sample values (RGB order)
};

/// @brief Encodes 8-bit RGBA pixels as a PNG file image; RGB when every alpha is 255. Lossless and deterministic.
/// First row = top, or = bottom with `bottomUp` (frame buffers). Empty for a missing picture.
std::vector<unsigned char> encodePng(const unsigned char* rgba, int width, int height, bool bottomUp = false);

} // namespace fuhglgraphics::io
