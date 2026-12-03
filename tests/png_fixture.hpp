#pragma once

// Generated PNG fixture for the image-decoder tests (no third-party assets, see
// REQUIREMENTS N7): builds a PNG file from raw sample values — every color type and bit
// depth the decoder supports, every filter type, optional palette + tRNS — together with
// the RGBA8 expansion the decoder must produce.
//
// Deliberate limitation: this writer stores the pixel stream with *uncompressed* DEFLATE
// blocks (BTYPE 0). That keeps the fixture independent of any compressor, and the
// dynamic-Huffman path is covered by a checked-in zlib-compressed PNG in test_io_image.cpp.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace fuhglgraphicstest {

/// @brief Description of a PNG to generate (samples are raw source values, not RGBA).
struct PngSampleImage {
    int width = 0;
    int height = 0;
    int colorType = 6;                          ///< 0 gray, 2 RGB, 3 palette, 4 gray+alpha, 6 RGBA
    int bitDepth = 8;                           ///< 1/2/4/8 for gray + palette, 8 for the rest
    std::vector<int> samples;                   ///< width*height*channels values, row-major
    std::vector<unsigned char> palette;         ///< PLTE payload (3 bytes per entry)
    std::vector<unsigned char> paletteAlpha;    ///< tRNS payload for color type 3
    std::vector<unsigned char> colorKey;        ///< tRNS payload for color type 0/2
    int filterType = 0;                         ///< row filter applied to every row (0..4)

    /// @brief Channels per pixel of the source format.
    int channels() const {
        switch (colorType) {
            case 0: return 1;
            case 2: return 3;
            case 3: return 1;
            case 4: return 2;
            default: return 4;
        }
    }
};

namespace detail {

inline void appendUint32(std::vector<unsigned char>& out, std::uint32_t value) {
    out.push_back(static_cast<unsigned char>((value >> 24) & 0xFFu));
    out.push_back(static_cast<unsigned char>((value >> 16) & 0xFFu));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFFu));
    out.push_back(static_cast<unsigned char>(value & 0xFFu));
}

inline std::uint32_t crc32Of(const std::vector<unsigned char>& data) {
    static std::uint32_t table[16] = {};
    static bool ready = false;
    if (!ready) {
        for (std::uint32_t index = 0; index < 16; ++index) {
            std::uint32_t value = index;
            for (int bit = 0; bit < 4; ++bit)
                value = (value & 1u) != 0u ? (value >> 1) ^ 0xEDB88320u : value >> 1;
            table[index] = value;
        }
        ready = true;
    }
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const unsigned char byte : data) {
        crc ^= byte;
        crc = table[crc & 0x0Fu] ^ (crc >> 4);
        crc = table[crc & 0x0Fu] ^ (crc >> 4);
    }
    return crc ^ 0xFFFFFFFFu;
}

inline void appendChunk(std::vector<unsigned char>& png, const char* type,
                        const std::vector<unsigned char>& payload) {
    appendUint32(png, static_cast<std::uint32_t>(payload.size()));
    std::vector<unsigned char> typed(type, type + 4);
    typed.insert(typed.end(), payload.begin(), payload.end());
    png.insert(png.end(), typed.begin(), typed.end());
    appendUint32(png, crc32Of(typed));
}

/// @brief zlib stream with uncompressed DEFLATE blocks (BTYPE 0) + Adler-32.
inline std::vector<unsigned char> storedZlib(const std::vector<unsigned char>& raw) {
    std::vector<unsigned char> stream = {0x78, 0x01}; // CMF/FLG: deflate, no dictionary
    std::size_t offset = 0;
    while (offset < raw.size()) {
        const std::size_t count = std::min<std::size_t>(65535, raw.size() - offset);
        stream.push_back(offset + count >= raw.size() ? 1 : 0); // BFINAL
        stream.push_back(static_cast<unsigned char>(count & 0xFFu));
        stream.push_back(static_cast<unsigned char>((count >> 8) & 0xFFu));
        stream.push_back(static_cast<unsigned char>((~count) & 0xFFu));
        stream.push_back(static_cast<unsigned char>(((~count) >> 8) & 0xFFu));
        stream.insert(stream.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                      raw.begin() + static_cast<std::ptrdiff_t>(offset + count));
        offset += count;
    }
    std::uint32_t low = 1, high = 0;
    for (const unsigned char byte : raw) {
        low = (low + byte) % 65521u;
        high = (high + low) % 65521u;
    }
    appendUint32(stream, (high << 16) | low);
    return stream;
}

/// @brief Packs one row of samples MSB-first at the given bit depth.
inline std::vector<unsigned char> packRow(const std::vector<int>& values, int bitDepth) {
    std::vector<unsigned char> packed;
    if (bitDepth == 16) { // big-endian samples
        for (const int value : values) {
            packed.push_back(static_cast<unsigned char>((value >> 8) & 0xFF));
            packed.push_back(static_cast<unsigned char>(value & 0xFF));
        }
        return packed;
    }
    if (bitDepth == 8) {
        for (const int value : values) packed.push_back(static_cast<unsigned char>(value));
        return packed;
    }
    int accumulator = 0, bits = 0;
    for (const int value : values) {
        accumulator = (accumulator << bitDepth) | (value & ((1 << bitDepth) - 1));
        bits += bitDepth;
        if (bits == 8) {
            packed.push_back(static_cast<unsigned char>(accumulator));
            accumulator = 0;
            bits = 0;
        }
    }
    if (bits > 0) packed.push_back(static_cast<unsigned char>(accumulator << (8 - bits)));
    return packed;
}

inline int paeth(int left, int above, int upperLeft) {
    const int estimate = left + above - upperLeft;
    const int distanceLeft = std::abs(estimate - left);
    const int distanceAbove = std::abs(estimate - above);
    const int distanceUpperLeft = std::abs(estimate - upperLeft);
    if (distanceLeft <= distanceAbove && distanceLeft <= distanceUpperLeft) return left;
    return distanceAbove <= distanceUpperLeft ? above : upperLeft;
}

} // namespace detail

/// @brief Builds the PNG file bytes for `image`.
inline std::vector<unsigned char> buildPng(const PngSampleImage& image) {
    const int channels = image.channels();
    const int bytesPerPixel = std::max(1, (channels * image.bitDepth + 7) / 8);
    std::vector<unsigned char> raw;
    std::vector<unsigned char> previous;
    for (int y = 0; y < image.height; ++y) {
        const std::vector<int> rowSamples(
            image.samples.begin() + static_cast<std::ptrdiff_t>(y) * image.width * channels,
            image.samples.begin() + static_cast<std::ptrdiff_t>((y + 1) * image.width * channels));
        const std::vector<unsigned char> packed = detail::packRow(rowSamples, image.bitDepth);
        raw.push_back(static_cast<unsigned char>(image.filterType));
        for (std::size_t index = 0; index < packed.size(); ++index) {
            const int left = index >= static_cast<std::size_t>(bytesPerPixel)
                                 ? packed[index - static_cast<std::size_t>(bytesPerPixel)]
                                 : 0;
            const int above = previous.empty() ? 0 : previous[index];
            const int upperLeft = previous.empty() || index < static_cast<std::size_t>(bytesPerPixel)
                                      ? 0
                                      : previous[index - static_cast<std::size_t>(bytesPerPixel)];
            int filtered = packed[index];
            switch (image.filterType) {
                case 1: filtered -= left; break;
                case 2: filtered -= above; break;
                case 3: filtered -= (left + above) >> 1; break;
                case 4: filtered -= detail::paeth(left, above, upperLeft); break;
                default: break;
            }
            raw.push_back(static_cast<unsigned char>(filtered & 0xFF));
        }
        previous = packed;
    }

    std::vector<unsigned char> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<unsigned char> header;
    detail::appendUint32(header, static_cast<std::uint32_t>(image.width));
    detail::appendUint32(header, static_cast<std::uint32_t>(image.height));
    header.push_back(static_cast<unsigned char>(image.bitDepth));
    header.push_back(static_cast<unsigned char>(image.colorType));
    header.push_back(0); // compression: deflate
    header.push_back(0); // filter method 0
    header.push_back(0); // no interlacing
    detail::appendChunk(png, "IHDR", header);
    if (!image.palette.empty()) detail::appendChunk(png, "PLTE", image.palette);
    if (!image.paletteAlpha.empty()) detail::appendChunk(png, "tRNS", image.paletteAlpha);
    if (!image.colorKey.empty()) detail::appendChunk(png, "tRNS", image.colorKey);
    detail::appendChunk(png, "IDAT", detail::storedZlib(raw));
    detail::appendChunk(png, "IEND", {});
    return png;
}

/// @brief The RGBA8 expansion of `image` (what the decoder must return).
inline std::vector<unsigned char> expectedRgba(const PngSampleImage& image) {
    const int channels = image.channels();
    const int maximum = image.bitDepth == 16 ? 1 : (1 << image.bitDepth) - 1;
    auto scale = [&](int value) {
        if (image.bitDepth == 8) return value;
        if (image.bitDepth == 16) return value >> 8; // 16 bit -> high byte
        return value * 255 / maximum;                // 1/2/4 bit gray ramps to the full range
    };
    std::vector<unsigned char> out;
    out.reserve(static_cast<std::size_t>(image.width) * image.height * 4u);
    for (int index = 0; index < image.width * image.height; ++index) {
        const int* pixel = &image.samples[static_cast<std::size_t>(index) * channels];
        switch (image.colorType) {
            case 0: {
                const int gray = scale(pixel[0]);
                const int key = image.colorKey.size() >= 2
                                    ? (image.colorKey[0] << 8) | image.colorKey[1]
                                    : -1;
                out.push_back(static_cast<unsigned char>(gray));
                out.push_back(static_cast<unsigned char>(gray));
                out.push_back(static_cast<unsigned char>(gray));
                out.push_back(pixel[0] == key ? 0 : 255);
                break;
            }
            case 2: {
                const int keyRed = image.colorKey.size() >= 6
                                       ? (image.colorKey[0] << 8) | image.colorKey[1] : -1;
                const int keyGreen = image.colorKey.size() >= 6
                                         ? (image.colorKey[2] << 8) | image.colorKey[3] : -1;
                const int keyBlue = image.colorKey.size() >= 6
                                        ? (image.colorKey[4] << 8) | image.colorKey[5] : -1;
                const bool keyHit = image.colorKey.size() >= 6 && pixel[0] == keyRed &&
                                    pixel[1] == keyGreen && pixel[2] == keyBlue;
                out.push_back(static_cast<unsigned char>(scale(pixel[0])));
                out.push_back(static_cast<unsigned char>(scale(pixel[1])));
                out.push_back(static_cast<unsigned char>(scale(pixel[2])));
                out.push_back(keyHit ? 0 : 255);
                break;
            }
            case 3: {
                const std::size_t entry = static_cast<std::size_t>(pixel[0]);
                if (entry * 3u + 2u < image.palette.size()) {
                    out.push_back(image.palette[entry * 3u + 0]);
                    out.push_back(image.palette[entry * 3u + 1]);
                    out.push_back(image.palette[entry * 3u + 2]);
                    out.push_back(entry < image.paletteAlpha.size() ? image.paletteAlpha[entry] : 255);
                } else { // out-of-range index decodes as transparent black
                    out.insert(out.end(), {0, 0, 0, 0});
                }
                break;
            }
            case 4: {
                const int gray = scale(pixel[0]);
                out.push_back(static_cast<unsigned char>(gray));
                out.push_back(static_cast<unsigned char>(gray));
                out.push_back(static_cast<unsigned char>(gray));
                out.push_back(static_cast<unsigned char>(scale(pixel[1])));
                break;
            }
            default: {
                out.push_back(static_cast<unsigned char>(scale(pixel[0])));
                out.push_back(static_cast<unsigned char>(scale(pixel[1])));
                out.push_back(static_cast<unsigned char>(scale(pixel[2])));
                out.push_back(static_cast<unsigned char>(scale(pixel[3])));
                break;
            }
        }
    }
    return out;
}

} // namespace fuhglgraphicstest
