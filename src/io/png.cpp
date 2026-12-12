/// @file png.cpp
/// @brief G2b: PNG decoder — see png.hpp for the supported subset.

#include "fuhglgraphics/io/png.hpp"

#include "fuhglgraphics/io/inflate.hpp"

#include <algorithm>
#include <cstring>

namespace fuhglgraphics::io {

namespace {

constexpr unsigned char kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};

/// @brief CRC-32 (PNG §5.3) over a 16-entry nibble table (two steps per byte) — small,
/// allocation-free and fast enough for asset loading.
std::uint32_t crc32Of(const unsigned char* data, std::size_t size) {
    static std::uint32_t table[16] = {};
    static bool tableReady = false;
    if (!tableReady) {
        for (std::uint32_t index = 0; index < 16; ++index) {
            std::uint32_t value = index;
            for (int bit = 0; bit < 4; ++bit)
                value = (value & 1u) != 0u ? (value >> 1) ^ 0xEDB88320u : value >> 1;
            table[index] = value;
        }
        tableReady = true;
    }
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t index = 0; index < size; ++index) {
        const unsigned char byte = data[index];
        crc ^= byte;
        crc = table[crc & 0x0Fu] ^ (crc >> 4);        // low nibble
        crc = table[crc & 0x0Fu] ^ (crc >> 4);        // high nibble
    }
    return crc ^ 0xFFFFFFFFu;
}

std::uint32_t readBigEndian32(const unsigned char* bytes) {
    return (static_cast<std::uint32_t>(bytes[0]) << 24) | (static_cast<std::uint32_t>(bytes[1]) << 16) |
           (static_cast<std::uint32_t>(bytes[2]) << 8) | static_cast<std::uint32_t>(bytes[3]);
}

/// @brief Paeth predictor (PNG §9.4) — the filter that keeps edges sharp.
int paethPredictor(int left, int above, int upperLeft) {
    const int estimate = left + above - upperLeft;
    const int distanceLeft = std::abs(estimate - left);
    const int distanceAbove = std::abs(estimate - above);
    const int distanceUpperLeft = std::abs(estimate - upperLeft);
    if (distanceLeft <= distanceAbove && distanceLeft <= distanceUpperLeft) return left;
    return distanceAbove <= distanceUpperLeft ? above : upperLeft;
}

/// @brief Valid bit depth per color type (PNG table 11.1).
bool bitDepthAllowed(int colorType, int bitDepth) {
    switch (colorType) {
        case 0: return bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8 || bitDepth == 16;
        case 3: return bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8;
        case 2:
        case 4:
        case 6: return bitDepth == 8 || bitDepth == 16;
        default: return false;
    }
}

} // namespace

int PngDecoder::channelsOf(int colorType) {
    switch (colorType) {
        case 0: return 1; // gray
        case 2: return 3; // RGB
        case 3: return 1; // palette index
        case 4: return 2; // gray + alpha
        case 6: return 4; // RGBA
        default: return 0;
    }
}

std::size_t PngDecoder::rowBytes() const {
    const std::size_t bitsPerPixel =
        static_cast<std::size_t>(channelsOf(header_.colorType)) * static_cast<std::size_t>(header_.bitDepth);
    return (static_cast<std::size_t>(header_.width) * bitsPerPixel + 7u) / 8u;
}

int PngDecoder::filterUnit() const {
    const int bitsPerPixel = channelsOf(header_.colorType) * header_.bitDepth;
    return std::max(1, (bitsPerPixel + 7) / 8);
}

void PngDecoder::reset() {
    image_ = ImageData{};
    gray16_.clear();
    error_.clear();
    header_ = Header{};
    compressed_.clear();
    palette_.clear();
    paletteAlpha_.clear();
    hasTransparentKey_ = false;
    std::memset(transparentKey_, 0, sizeof transparentKey_);
}

bool PngDecoder::fail(const std::string& reason) {
    error_ = reason;
    image_ = ImageData{};
    return false;
}

bool PngDecoder::decode(const unsigned char* data, std::size_t size) {
    reset();
    if (data == nullptr || size < sizeof kSignature) return fail("png: file too small");
    if (std::memcmp(data, kSignature, sizeof kSignature) != 0) return fail("png: bad signature");

    std::size_t offset = sizeof kSignature;
    if (!readHeader(data, offset, size)) return false;
    if (!readChunks(data, offset, size)) return false;
    if (compressed_.empty()) return fail("png: no IDAT data");

    const std::size_t expected = (rowBytes() + 1u) * static_cast<std::size_t>(header_.height);
    InflateDecoder inflater;
    inflater.setOutputLimit(expected);
    if (!inflater.zlib(compressed_.data(), compressed_.size()))
        return fail("png: idat inflate failed: " + inflater.error());
    std::vector<unsigned char> rows = inflater.out();
    if (rows.size() < expected)
        return fail("png: truncated pixel stream (" + std::to_string(rows.size()) + " of " +
                    std::to_string(expected) + " bytes)");

    if (!unfilter(rows)) return fail("png: invalid row filter type");
    return expandToRgba(rows);
}

bool PngDecoder::readHeader(const unsigned char* data, std::size_t& offset, std::size_t size) {
    if (offset + 8 > size) return fail("png: truncated IHDR chunk");
    const std::uint32_t length = readBigEndian32(data + offset);
    if (length != 13) return fail("png: first chunk is not a valid IHDR");
    if (offset + 12 + length > size) return fail("png: truncated IHDR chunk");
    if (std::memcmp(data + offset + 4, "IHDR", 4) != 0) return fail("png: first chunk is not IHDR");
    const std::uint32_t crc = readBigEndian32(data + offset + 8 + length);
    if (crc32Of(data + offset + 4, 4 + length) != crc) return fail("png: IHDR checksum mismatch");

    const unsigned char* header = data + offset + 8;
    header_.width = readBigEndian32(header);
    header_.height = readBigEndian32(header + 4);
    header_.bitDepth = header[8];
    header_.colorType = header[9];
    header_.compression = header[10];
    header_.filter = header[11];
    header_.interlace = header[12];

    if (header_.width == 0 || header_.height == 0) return fail("png: zero image size");
    if (header_.width > 65535u || header_.height > 65535u) return fail("png: image too large");
    if (header_.colorType != 0 && header_.colorType != 2 && header_.colorType != 3 &&
        header_.colorType != 4 && header_.colorType != 6)
        return fail("png: unsupported color type " + std::to_string(header_.colorType));
    if (!bitDepthAllowed(header_.colorType, header_.bitDepth))
        return fail("png: unsupported bit depth " + std::to_string(header_.bitDepth) + " for color type " +
                    std::to_string(header_.colorType));
    if (header_.compression != 0) return fail("png: unsupported compression method");
    if (header_.filter != 0) return fail("png: unsupported filter method");
    if (header_.interlace != 0) return fail("png: Adam7 interlacing is not supported");

    offset += 12 + length;
    return true;
}

bool PngDecoder::readChunks(const unsigned char* data, std::size_t& offset, std::size_t size) {
    bool sawEnd = false;
    while (offset + 12 <= size) {
        const std::uint32_t length = readBigEndian32(data + offset);
        const unsigned char* type = data + offset + 4;
        if (offset + 12 + length > size) return fail("png: truncated chunk");
        const unsigned char* payload = data + offset + 8;
        const std::uint32_t crc = readBigEndian32(data + offset + 8 + length);
        if (crc32Of(type, 4 + length) != crc)
            return fail("png: chunk checksum mismatch in '" +
                        std::string(reinterpret_cast<const char*>(type), 4) + "'");

        if (std::memcmp(type, "IDAT", 4) == 0) {
            compressed_.insert(compressed_.end(), payload, payload + length);
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            if (length == 0 || length % 3 != 0 || length > 256 * 3) return fail("png: invalid PLTE length");
            palette_.assign(payload, payload + length);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            if (header_.colorType == 3) {
                paletteAlpha_.assign(payload, payload + length);
            } else if (header_.colorType == 0 && length >= 2) { // gray color key
                hasTransparentKey_ = true;
                transparentKey_[0] = (static_cast<unsigned>(payload[0]) << 8) | payload[1];
                transparentKey_[1] = transparentKey_[2] = transparentKey_[0];
            } else if (header_.colorType == 2 && length >= 6) { // RGB color key
                hasTransparentKey_ = true;
                for (int channel = 0; channel < 3; ++channel) {
                    const unsigned char* key = payload + channel * 2;
                    transparentKey_[channel] = (static_cast<unsigned>(key[0]) << 8) | key[1];
                }
            }
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            sawEnd = true;
            offset += 12 + length;
            break;
        } else if ((type[0] & 0x20u) == 0u) {
            // critical chunk we do not implement: rendering it as if it were not there
            // would silently produce a wrong image, so refuse the file
            return fail("png: unsupported critical chunk '" +
                        std::string(reinterpret_cast<const char*>(type), 4) + "'");
        }
        offset += 12 + length;
    }
    if (!sawEnd) return fail("png: missing IEND chunk");
    if (header_.colorType == 3 && palette_.empty()) return fail("png: palette image without PLTE");
    return true;
}

bool PngDecoder::unfilter(std::vector<unsigned char>& raw) const {
    const std::size_t bytesPerRow = rowBytes();
    const std::size_t stride = bytesPerRow + 1u; // filter byte + row
    const int unit = filterUnit();
    std::vector<unsigned char> previous(bytesPerRow, 0); // row above; zeros for row 0
    for (std::size_t row = 0; row < static_cast<std::size_t>(header_.height); ++row) {
        unsigned char* line = raw.data() + row * stride;
        const int filterType = line[0];
        unsigned char* pixels = line + 1;
        switch (filterType) {
            case 0: // None
                break;
            case 1: // Sub
                for (std::size_t index = static_cast<std::size_t>(unit); index < bytesPerRow; ++index)
                    pixels[index] = static_cast<unsigned char>(pixels[index] + pixels[index - unit]);
                break;
            case 2: // Up
                for (std::size_t index = 0; index < bytesPerRow; ++index)
                    pixels[index] = static_cast<unsigned char>(pixels[index] + previous[index]);
                break;
            case 3: // Average
                for (std::size_t index = 0; index < bytesPerRow; ++index) {
                    const int left = index >= static_cast<std::size_t>(unit) ? pixels[index - unit] : 0;
                    pixels[index] = static_cast<unsigned char>(pixels[index] + ((left + previous[index]) >> 1));
                }
                break;
            case 4: // Paeth
                for (std::size_t index = 0; index < bytesPerRow; ++index) {
                    const int left = index >= static_cast<std::size_t>(unit) ? pixels[index - unit] : 0;
                    const int upperLeft = index >= static_cast<std::size_t>(unit) ? previous[index - unit] : 0;
                    pixels[index] = static_cast<unsigned char>(
                        pixels[index] + paethPredictor(left, previous[index], upperLeft));
                }
                break;
            default:
                return false; // invalid filter type: the caller reports it
        }
        std::memcpy(previous.data(), pixels, bytesPerRow);
    }
    return true;
}

bool PngDecoder::expandToRgba(const std::vector<unsigned char>& raw) {
    const std::size_t bytesPerRow = rowBytes();
    const std::size_t stride = bytesPerRow + 1u;
    const int bitDepth = header_.bitDepth;

    image_.width = static_cast<int>(header_.width);
    image_.height = static_cast<int>(header_.height);
    image_.rgba.assign(static_cast<std::size_t>(header_.width) * header_.height * 4u, 255);
    const bool keepGray16 = header_.colorType == 0 && bitDepth == 16;
    if (keepGray16) gray16_.resize(static_cast<std::size_t>(header_.width) * header_.height);

    /// Reads sample `index` of a row at the source bit depth, scaled to 8 bit.
    auto sampleAt = [&](const unsigned char* pixels, std::size_t index) -> int {
        if (bitDepth == 8) return pixels[index];
        if (bitDepth == 16) return pixels[index * 2]; // high byte: the 8-bit reduction
        const std::size_t bitOffset = index * static_cast<std::size_t>(bitDepth);
        const std::size_t byteOffset = bitOffset / 8u;
        const int shift = 8 - bitDepth - static_cast<int>(bitOffset % 8u);
        const int value = (pixels[byteOffset] >> shift) & ((1 << bitDepth) - 1);
        return value * 255 / ((1 << bitDepth) - 1); // 1/2/4 bit -> full range
    };
    /// Raw (unscaled) sample value, needed for tRNS color-key comparisons.
    auto rawSampleAt = [&](const unsigned char* pixels, std::size_t index) -> int {
        if (bitDepth == 8) return pixels[index];
        if (bitDepth == 16) return (pixels[index * 2] << 8) | pixels[index * 2 + 1];
        const std::size_t bitOffset = index * static_cast<std::size_t>(bitDepth);
        const std::size_t byteOffset = bitOffset / 8u;
        const int shift = 8 - bitDepth - static_cast<int>(bitOffset % 8u);
        return (pixels[byteOffset] >> shift) & ((1 << bitDepth) - 1);
    };

    for (std::size_t row = 0; row < static_cast<std::size_t>(header_.height); ++row) {
        const unsigned char* pixels = raw.data() + row * stride + 1;
        unsigned char* out = image_.rgba.data() + row * header_.width * 4u;
        for (std::size_t column = 0; column < header_.width; ++column) {
            unsigned char* target = out + column * 4u;
            switch (header_.colorType) {
                case 0: { // gray
                    const int gray = sampleAt(pixels, column);
                    if (keepGray16)
                        gray16_[row * header_.width + column] =
                            static_cast<std::uint16_t>(rawSampleAt(pixels, column));
                    target[0] = target[1] = target[2] = static_cast<unsigned char>(gray);
                    const bool keyHit = hasTransparentKey_ &&
                                        static_cast<unsigned>(rawSampleAt(pixels, column)) == transparentKey_[0];
                    target[3] = keyHit ? 0 : 255;
                    break;
                }
                case 2: { // RGB
                    target[0] = static_cast<unsigned char>(sampleAt(pixels, column * 3 + 0));
                    target[1] = static_cast<unsigned char>(sampleAt(pixels, column * 3 + 1));
                    target[2] = static_cast<unsigned char>(sampleAt(pixels, column * 3 + 2));
                    const bool keyHit = hasTransparentKey_ &&
                                        static_cast<unsigned>(rawSampleAt(pixels, column * 3 + 0)) == transparentKey_[0] &&
                                        static_cast<unsigned>(rawSampleAt(pixels, column * 3 + 1)) == transparentKey_[1] &&
                                        static_cast<unsigned>(rawSampleAt(pixels, column * 3 + 2)) == transparentKey_[2];
                    target[3] = keyHit ? 0 : 255;
                    break;
                }
                case 3: { // palette index
                    const std::size_t paletteIndex = static_cast<std::size_t>(rawSampleAt(pixels, column));
                    const std::size_t entries = palette_.size() / 3u;
                    if (paletteIndex < entries) {
                        target[0] = palette_[paletteIndex * 3 + 0];
                        target[1] = palette_[paletteIndex * 3 + 1];
                        target[2] = palette_[paletteIndex * 3 + 2];
                        target[3] = paletteIndex < paletteAlpha_.size() ? paletteAlpha_[paletteIndex] : 255;
                    } else { // out-of-range index: transparent black instead of garbage
                        target[0] = target[1] = target[2] = target[3] = 0;
                    }
                    break;
                }
                case 4: { // gray + alpha
                    const int gray = sampleAt(pixels, column * 2 + 0);
                    target[0] = target[1] = target[2] = static_cast<unsigned char>(gray);
                    target[3] = static_cast<unsigned char>(sampleAt(pixels, column * 2 + 1));
                    break;
                }
                default: { // 6: RGBA
                    target[0] = static_cast<unsigned char>(sampleAt(pixels, column * 4 + 0));
                    target[1] = static_cast<unsigned char>(sampleAt(pixels, column * 4 + 1));
                    target[2] = static_cast<unsigned char>(sampleAt(pixels, column * 4 + 2));
                    target[3] = static_cast<unsigned char>(sampleAt(pixels, column * 4 + 3));
                    break;
                }
            }
        }
    }
    return image_.valid();
}

} // namespace fuhglgraphics::io
