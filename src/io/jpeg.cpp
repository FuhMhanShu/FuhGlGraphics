/// @file jpeg.cpp
/// @brief G2b: baseline JPEG decoder — see jpeg.hpp for the supported subset.
///
/// Structure: a marker walk (`parse`) fills the quantisation/Huffman tables and the frame
/// header, then `decodeScan` runs the entropy decoder MCU by MCU (Huffman → dequantise →
/// inverse DCT into the component planes), and `buildImage` upsamples the planes and
/// converts YCbCr to the RGBA8 output.

#include "fuhglgraphics/io/jpeg.hpp"

#include "fuhglgraphics/math/deterministic.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fuhglgraphics::io {

namespace dmath = fuhglgraphics::math::dmath;

namespace {

/// @brief Zig-zag position → natural (row-major) coefficient index (T.81 Annex A).
constexpr int kZigZag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

/// @brief cos((2x+1)u*pi/16) * (u == 0 ? 1/sqrt(2) : 1) * 0.5 — the separable IDCT basis.
const float* idctBasis() {
    static float basis[8][8];
    static bool ready = false;
    if (!ready) {
        for (int x = 0; x < 8; ++x)
            for (int u = 0; u < 8; ++u) {
                const float scale = u == 0 ? 0.35355339059327378f : 0.5f; // (1/sqrt2)/2 or 1/2
                basis[x][u] = scale * dmath::cos(static_cast<float>(2 * x + 1) * static_cast<float>(u) * dmath::kPi / 16.f);
            }
        ready = true;
    }
    return &basis[0][0];
}

/// @brief Reads a marker code from a byte stream (0 when the input ends).
unsigned readMarkerAt(const std::vector<unsigned char>& bytes, std::size_t& position) {
    while (position + 1 < bytes.size()) {
        if (bytes[position] != 0xFF) { // resynchronise: skip garbage between markers
            ++position;
            continue;
        }
        std::size_t next = position + 1;
        while (next < bytes.size() && bytes[next] == 0xFF) ++next; // fill bytes
        if (next >= bytes.size()) break;
        const unsigned marker = bytes[next];
        position = next + 1;
        if (marker == 0x00) continue; // stuffed byte, not a marker
        return marker;
    }
    position = bytes.size();
    return 0;
}

} // namespace

// --- bit reader -------------------------------------------------------------------------

void JpegDecoder::BitReader::refill() {
    while (bitCount <= 24) {
        if (markerHit || position >= size) return;
        unsigned value = data[position];
        if (value == 0xFF) {
            // 0xFF00 is a stuffed data byte; any other 0xFFxx is a marker → scan is over
            if (position + 1 >= size || data[position + 1] != 0x00) {
                markerHit = true;
                return;
            }
            ++position; // skip the stuffed 0x00, keep value 0xFF
        }
        ++position;
        bitBuffer = (bitBuffer << 8) | value;
        bitCount += 8;
    }
}

bool JpegDecoder::BitReader::bits(int count, std::uint32_t& value) {
    if (count == 0) {
        value = 0;
        return true;
    }
    if (bitCount < count) refill();
    if (bitCount < count) {
        // The scan may end a few bits before the last MCU (libjpeg omits trailing zero
        // blocks and every decoder zero-pads there) — pad instead of failing, so a legal
        // file never gets rejected for a missing final EOB.
        bitBuffer <<= (count - bitCount);
        value = bitBuffer & ((1u << count) - 1u);
        bitBuffer = 0;
        bitCount = 0;
        markerHit = true;
        return true;
    }
    value = (bitBuffer >> (bitCount - count)) & ((1u << count) - 1u);
    bitCount -= count;
    return true;
}

void JpegDecoder::BitReader::alignToByte() {
    bitCount -= bitCount % 8;
}

// --- Huffman tables ---------------------------------------------------------------------

bool JpegDecoder::HuffmanTable::build(const unsigned char* countsPerLength,
                                      const unsigned char* symbols, int symbolCount) {
    std::memcpy(counts, countsPerLength, 17);
    values.assign(symbols, symbols + symbolCount);
    valid = false;

    // canonical codes (T.81 Annex C): code = (code + count[length-1]) << 1
    int code = 0;
    int symbolIndex = 0;
    for (int length = 1; length <= 16; ++length) {
        valueOffset[length] = symbolIndex - code;
        maxCode[length] = static_cast<std::uint32_t>(code + counts[length] - 1);
        if (counts[length] > 0 && maxCode[length] >= (1u << length)) return false; // oversubscribed
        symbolIndex += counts[length];
        code = (code + counts[length]) << 1;
    }
    maxCode[17] = 0xFFFFFFFFu; // sentinel: never matched
    valid = symbolIndex == symbolCount && symbolCount > 0;
    return valid;
}

bool JpegDecoder::HuffmanTable::decode(BitReader& reader, int& symbol) const {
    if (!valid) return false;
    std::uint32_t code = 0;
    for (int length = 1; length <= 16; ++length) {
        std::uint32_t bit = 0;
        if (!reader.bits(1, bit)) return false;
        code = (code << 1) | bit;
        // lengths without codes must be skipped explicitly: maxCode[] would be the
        // "all ones" sentinel of the previous length and match spuriously
        if (counts[length] != 0 && code <= maxCode[length]) {
            const int index = valueOffset[length] + static_cast<int>(code);
            if (index < 0 || index >= static_cast<int>(values.size())) return false;
            symbol = values[static_cast<std::size_t>(index)];
            return true;
        }
    }
    return false;
}

// --- helpers ----------------------------------------------------------------------------

void JpegDecoder::reset() {
    image_ = ImageData{};
    error_.clear();
    bytes_.clear();
    position_ = 0;
    for (Component& component : components_) component = Component{};
    componentCount_ = 0;
    width_ = height_ = 0;
    maxHorizontal_ = maxVertical_ = 1;
    restartInterval_ = 0;
    adobeTransform_ = -1;
    for (QuantTable& table : quant_) table = QuantTable{};
    for (auto& kind : huffman_)
        for (HuffmanTable& table : kind) table = HuffmanTable{};
    sawFrame_ = false;
    sawScan_ = false;
    hasExplicitRgb_ = false;
}

bool JpegDecoder::fail(const std::string& reason) {
    error_ = reason;
    image_ = ImageData{};
    return false;
}

unsigned JpegDecoder::readMarker() { return readMarkerAt(bytes_, position_); }

int JpegDecoder::sampleAt(const Component& component, int x, int y) const {
    // Centre-aligned bilinear upsampling: a component plane is coarser by
    // maxHorizontal/horizontal (and vertically likewise). For a factor of 2 this
    // reproduces the 3/4 + 1/4 weights libjpeg's "fancy upsampling" uses, which is what
    // browsers and the reference encoder produce; for other factors it degrades to a
    // sensible weighted average instead of blocky replication.
    auto at = [&](int sx, int sy) -> float {
        const int clampedX = std::min(component.stride - 1, std::max(0, sx));
        const int clampedY = std::min(component.rows - 1, std::max(0, sy));
        return static_cast<float>(component.plane[static_cast<std::size_t>(clampedY) *
                                                      static_cast<std::size_t>(component.stride) +
                                                  static_cast<std::size_t>(clampedX)]);
    };
    const float factorX = static_cast<float>(maxHorizontal_) / static_cast<float>(component.horizontal);
    const float factorY = static_cast<float>(maxVertical_) / static_cast<float>(component.vertical);
    const float sourceX = (static_cast<float>(x) + 0.5f) / factorX - 0.5f;
    const float sourceY = (static_cast<float>(y) + 0.5f) / factorY - 0.5f;
    const int x0 = static_cast<int>(std::floor(sourceX));
    const int y0 = static_cast<int>(std::floor(sourceY));
    const float tx = sourceX - static_cast<float>(x0);
    const float ty = sourceY - static_cast<float>(y0);
    const float top = at(x0, y0) * (1.f - tx) + at(x0 + 1, y0) * tx;
    const float bottom = at(x0, y0 + 1) * (1.f - tx) + at(x0 + 1, y0 + 1) * tx;
    const float value = top * (1.f - ty) + bottom * ty;
    return static_cast<int>(std::min(255.f, std::max(0.f, value + 0.5f)));
}

void JpegDecoder::inverseDct(const int coefficients[64], unsigned char* out, int stride) const {
    const float* basis = idctBasis();
    float intermediate[64];
    // rows: dequantise and transform, then columns — the classic separable float IDCT
    for (int v = 0; v < 8; ++v) {
        const float* rowBasis = basis;
        for (int x = 0; x < 8; ++x) {
            float sum = 0.f;
            for (int u = 0; u < 8; ++u) sum += static_cast<float>(coefficients[v * 8 + u]) * rowBasis[u];
            intermediate[v * 8 + x] = sum;
            rowBasis += 8;
        }
    }
    for (int x = 0; x < 8; ++x) {
        for (int y = 0; y < 8; ++y) {
            float sum = 0.f;
            for (int v = 0; v < 8; ++v) sum += intermediate[v * 8 + x] * basis[y * 8 + v];
            const int value = static_cast<int>(sum + 128.5f); // level shift + round
            out[static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + x] =
                static_cast<unsigned char>(std::min(255, std::max(0, value)));
        }
    }
}

// --- segments ---------------------------------------------------------------------------

bool JpegDecoder::defineQuantTable(const unsigned char* payload, int payloadLength) {
    int position = 0;
    while (position < payloadLength) {
        const int spec = payload[position++];
        const int precision = spec >> 4; // 0 = 8 bit, 1 = 16 bit
        const int tableIndex = spec & 0x0F;
        if (tableIndex > 3) return fail("jpeg: invalid quantisation table index");
        if (precision > 1) return fail("jpeg: invalid quantisation table precision");
        const int bytesPerValue = precision == 1 ? 2 : 1;
        if (position + bytesPerValue * 64 > payloadLength) return fail("jpeg: truncated DQT segment");
        QuantTable& table = quant_[tableIndex];
        for (int zigzagIndex = 0; zigzagIndex < 64; ++zigzagIndex) {
            const int naturalIndex = kZigZag[zigzagIndex];
            int value = payload[position];
            if (bytesPerValue == 2) value = (value << 8) | payload[position + 1];
            position += bytesPerValue;
            table.value[naturalIndex] = static_cast<unsigned short>(value);
        }
        table.valid = true;
    }
    return true;
}

bool JpegDecoder::defineHuffmanTable(const unsigned char* payload, int payloadLength) {
    int position = 0;
    while (position < payloadLength) {
        if (position + 17 > payloadLength) return fail("jpeg: truncated DHT segment");
        const int spec = payload[position++];
        const int tableClass = spec >> 4; // 0 = DC, 1 = AC
        const int tableIndex = spec & 0x0F;
        if (tableClass > 1 || tableIndex > 3) return fail("jpeg: invalid Huffman table selector");
        unsigned char countsPerLength[17] = {};
        int symbolCount = 0;
        for (int lengthIndex = 1; lengthIndex <= 16; ++lengthIndex) {
            countsPerLength[lengthIndex] = payload[position++];
            symbolCount += countsPerLength[lengthIndex];
        }
        if (symbolCount > 256) return fail("jpeg: too many Huffman symbols");
        if (position + symbolCount > payloadLength) return fail("jpeg: truncated DHT symbol list");
        if (!huffman_[tableClass][tableIndex].build(countsPerLength, payload + position, symbolCount))
            return fail("jpeg: invalid Huffman table");
        position += symbolCount;
    }
    return true;
}

bool JpegDecoder::startOfFrame(const unsigned char* payload, int payloadLength) {
    if (payloadLength < 6) return fail("jpeg: truncated SOF segment");
    const int precision = payload[0];
    if (precision != 8) return fail("jpeg: only 8-bit sample precision is supported");
    height_ = (payload[1] << 8) | payload[2];
    width_ = (payload[3] << 8) | payload[4];
    componentCount_ = payload[5];
    if (width_ <= 0 || height_ <= 0) return fail("jpeg: zero image size");
    if (!imageSizeAllowed(static_cast<std::size_t>(width_), static_cast<std::size_t>(height_)))
        return fail("jpeg: image too large (" + std::to_string(width_) + "x" + std::to_string(height_) +
                    ", limit " + std::to_string(kMaxImageSide) + " per side / " +
                    std::to_string(kMaxImagePixels) + " pixels)");
    if (componentCount_ != 1 && componentCount_ != 3)
        return fail("jpeg: only 1 (gray) or 3 (YCbCr/RGB) components are supported");
    if (payloadLength < 6 + componentCount_ * 3) return fail("jpeg: truncated SOF component list");

    for (int index = 0; index < componentCount_; ++index) {
        const unsigned char* entry = payload + 6 + index * 3;
        Component& component = components_[index];
        component.id = entry[0];
        component.horizontal = entry[1] >> 4;
        component.vertical = entry[1] & 0x0F;
        component.quantTable = entry[2];
        if (component.horizontal < 1 || component.horizontal > 4 || component.vertical < 1 ||
            component.vertical > 4)
            return fail("jpeg: invalid sampling factors");
        if (component.quantTable > 3) return fail("jpeg: invalid quantisation table selector");
        maxHorizontal_ = std::max(maxHorizontal_, component.horizontal);
        maxVertical_ = std::max(maxVertical_, component.vertical);
    }
    // allocate the component planes: whole blocks, MCU aligned
    const int mcusX = (width_ + 8 * maxHorizontal_ - 1) / (8 * maxHorizontal_);
    const int mcusY = (height_ + 8 * maxVertical_ - 1) / (8 * maxVertical_);
    for (int index = 0; index < componentCount_; ++index) {
        Component& component = components_[index];
        component.stride = mcusX * component.horizontal * 8;
        component.rows = mcusY * component.vertical * 8;
        component.plane.assign(static_cast<std::size_t>(component.stride) * static_cast<std::size_t>(component.rows), 0);
    }
    sawFrame_ = true;
    return true;
}

// --- marker walk ------------------------------------------------------------------------

bool JpegDecoder::parse() {
    const unsigned marker = readMarker();
    if (marker != 0xD8) return fail("jpeg: missing SOI marker");

    while (true) {
        const unsigned current = readMarker();
        if (current == 0) return fail("jpeg: unexpected end of file (no SOS segment)");
        if (current == 0xD9) return fail("jpeg: EOI before any scan");
        if (current >= 0xD0 && current <= 0xD7) continue; // stray restart marker
        if (current == 0x01) continue;                    // TEM: marker without payload
        if (position_ + 2 > bytes_.size()) return fail("jpeg: truncated segment header");
        const int length = (bytes_[position_] << 8) | bytes_[position_ + 1];
        if (length < 2 || position_ + static_cast<std::size_t>(length) > bytes_.size())
            return fail("jpeg: truncated segment payload");
        const unsigned char* payload = bytes_.data() + position_ + 2; // first byte after the length
        const int payloadLength = length - 2;
        position_ += static_cast<std::size_t>(length);

        switch (current) {
            case 0xC0: // baseline sequential
            case 0xC1: // extended sequential
                if (!startOfFrame(payload, payloadLength)) return false;
                break;
            case 0xC2:
                return fail("jpeg: progressive JPEG is not supported (re-export as baseline)");
            case 0xC3:
            case 0xC5:
            case 0xC6:
            case 0xC7:
            case 0xC9:
            case 0xCA:
            case 0xCB:
            case 0xCD:
            case 0xCE:
            case 0xCF:
                return fail("jpeg: unsupported frame type (lossless / hierarchical / arithmetic)");
            case 0xC4: // DHT
                if (!defineHuffmanTable(payload, payloadLength)) return false;
                break;
            case 0xDB: // DQT
                if (!defineQuantTable(payload, payloadLength)) return false;
                break;
            case 0xDD: // DRI
                if (payloadLength < 2) return fail("jpeg: truncated DRI segment");
                restartInterval_ = (payload[0] << 8) | payload[1];
                break;
            case 0xEE: // APP14 "Adobe": payload[11] is the colour transform flag
                if (payloadLength >= 12 && std::memcmp(payload, "Adobe", 5) == 0) adobeTransform_ = payload[11];
                break;
            case 0xDA: { // SOS — the entropy-coded data starts right after this segment
                if (!sawFrame_) return fail("jpeg: SOS before SOF");
                if (payloadLength < 1) return fail("jpeg: truncated SOS segment");
                const int scanComponents = payload[0];
                if (scanComponents < 1 || scanComponents > componentCount_)
                    return fail("jpeg: invalid scan component count");
                if (payloadLength < 1 + scanComponents * 2)
                    return fail("jpeg: truncated SOS component list");
                for (int index = 0; index < scanComponents; ++index) {
                    const int id = payload[1 + index * 2];
                    const int selector = payload[2 + index * 2];
                    Component* component = nullptr;
                    for (int candidate = 0; candidate < componentCount_; ++candidate)
                        if (components_[candidate].id == id) component = &components_[candidate];
                    if (component == nullptr) return fail("jpeg: scan references an unknown component");
                    component->dcTable = selector >> 4;
                    component->acTable = selector & 0x0F;
                    if (component->dcTable > 3 || component->acTable > 3)
                        return fail("jpeg: invalid Huffman table selector in SOS");
                }
                // colour model: explicit RGB (Adobe transform 0) or component ids R/G/B
                if (componentCount_ == 3) {
                    hasExplicitRgb_ = adobeTransform_ == 0;
                    if (!hasExplicitRgb_ && components_[0].id == 'R' && components_[1].id == 'G' &&
                        components_[2].id == 'B')
                        hasExplicitRgb_ = true;
                }
                sawScan_ = true;
                return true;
            }
            default:
                break; // APPn / COM / other segments: skipped via their length field
        }
    }
}

// --- scan decoding ----------------------------------------------------------------------

bool JpegDecoder::decodeScan() {
    reader_.data = bytes_.data();
    reader_.size = bytes_.size();
    reader_.position = position_;

    const int mcusX = (width_ + 8 * maxHorizontal_ - 1) / (8 * maxHorizontal_);
    const int mcusY = (height_ + 8 * maxVertical_ - 1) / (8 * maxVertical_);
    int dcPrediction[4] = {0, 0, 0, 0};
    int mcuIndex = 0;

    for (int mcuY = 0; mcuY < mcusY; ++mcuY) {
        for (int mcuX = 0; mcuX < mcusX; ++mcuX, ++mcuIndex) {
            if (restartInterval_ > 0 && mcuIndex > 0 && mcuIndex % restartInterval_ == 0) {
                reader_.alignToByte();
                reader_.bitBuffer = 0;
                reader_.bitCount = 0;
                reader_.markerHit = false;
                const unsigned marker = readMarkerAt(bytes_, reader_.position);
                if (marker < 0xD0 || marker > 0xD7) return fail("jpeg: missing restart marker");
                for (int& prediction : dcPrediction) prediction = 0;
            }
            for (int componentIndex = 0; componentIndex < componentCount_; ++componentIndex) {
                Component& component = components_[componentIndex];
                for (int blockY = 0; blockY < component.vertical; ++blockY) {
                    for (int blockX = 0; blockX < component.horizontal; ++blockX) {
                        const int targetX = mcuX * component.horizontal + blockX;
                        const int targetY = mcuY * component.vertical + blockY;
                        if (!decodeHuffmanBlock(component, dcPrediction[componentIndex], targetX, targetY))
                            return false;
                    }
                }
            }
        }
    }
    position_ = reader_.position;
    return true;
}

bool JpegDecoder::decodeHuffmanBlock(Component& component, int& dcPrediction, int blockX, int blockY) {
    const QuantTable& quantTable = quant_[component.quantTable];
    if (!quantTable.valid) return fail("jpeg: block uses an undefined quantisation table");
    const HuffmanTable& dcTable = huffman_[0][component.dcTable];
    const HuffmanTable& acTable = huffman_[1][component.acTable];

    int coefficients[64] = {};
    int dcLength = 0;
    if (!dcTable.decode(reader_, dcLength)) return fail("jpeg: bad DC Huffman code");
    if (dcLength > 11) return fail("jpeg: DC coefficient out of range");
    std::uint32_t dcBits = 0;
    if (dcLength > 0) {
        if (!reader_.bits(dcLength, dcBits)) return fail("jpeg: truncated DC coefficient");
        // extend: values below 2^(n-1) represent negative numbers
        const int threshold = 1 << (dcLength - 1);
        dcPrediction += static_cast<int>(dcBits) >= threshold
                            ? static_cast<int>(dcBits)
                            : static_cast<int>(dcBits) - (1 << dcLength) + 1;
    }
    coefficients[0] = dcPrediction * quantTable.value[0];

    for (int zigzagIndex = 1; zigzagIndex < 64;) {
        int symbol = 0;
        if (!acTable.decode(reader_, symbol)) return fail("jpeg: bad AC Huffman code");
        const int runLength = symbol >> 4;
        const int size = symbol & 0x0F;
        if (size == 0) {
            if (runLength == 15) { // ZRL: skip 16 zero coefficients
                zigzagIndex += 16;
                continue;
            }
            break; // EOB
        }
        zigzagIndex += runLength;
        if (zigzagIndex > 63) return fail("jpeg: AC run overruns the block");
        std::uint32_t amplitude = 0;
        if (!reader_.bits(size, amplitude)) return fail("jpeg: truncated AC coefficient");
        const int threshold = 1 << (size - 1);
        const int value = static_cast<int>(amplitude) >= threshold
                              ? static_cast<int>(amplitude)
                              : static_cast<int>(amplitude) - (1 << size) + 1;
        const int naturalIndex = kZigZag[zigzagIndex];
        coefficients[naturalIndex] = value * quantTable.value[naturalIndex];
        ++zigzagIndex;
    }

    unsigned char* target = &component.plane[static_cast<std::size_t>(blockY) * 8u *
                                                 static_cast<std::size_t>(component.stride) +
                                             static_cast<std::size_t>(blockX) * 8u];
    inverseDct(coefficients, target, component.stride);
    return true;
}

// --- output -----------------------------------------------------------------------------

void JpegDecoder::buildImage() {
    image_.width = width_;
    image_.height = height_;
    image_.rgba.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4u, 255);

    const bool explicitRgb = componentCount_ == 3 ? hasExplicitRgb_ : false;
    for (int y = 0; y < height_; ++y) {
        unsigned char* row = image_.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) * 4u;
        for (int x = 0; x < width_; ++x) {
            unsigned char* pixel = row + static_cast<std::size_t>(x) * 4u;
            if (componentCount_ == 1) {
                const unsigned char gray = static_cast<unsigned char>(sampleAt(components_[0], x, y));
                pixel[0] = pixel[1] = pixel[2] = gray;
                continue;
            }
            const int first = sampleAt(components_[0], x, y);
            const int second = sampleAt(components_[1], x, y);
            const int third = sampleAt(components_[2], x, y);
            if (explicitRgb) { // Adobe transform 0 or R/G/B component ids
                pixel[0] = static_cast<unsigned char>(first);
                pixel[1] = static_cast<unsigned char>(second);
                pixel[2] = static_cast<unsigned char>(third);
            } else { // JFIF YCbCr (T.81 conversion with the ITU-R BT.601 coefficients)
                const float luma = static_cast<float>(first);
                const float blue = static_cast<float>(second) - 128.f;
                const float red = static_cast<float>(third) - 128.f;
                const float r = luma + 1.402f * red;
                const float g = luma - 0.344136f * blue - 0.714136f * red;
                const float b = luma + 1.772f * blue;
                pixel[0] = static_cast<unsigned char>(std::min(255.f, std::max(0.f, r + 0.5f)));
                pixel[1] = static_cast<unsigned char>(std::min(255.f, std::max(0.f, g + 0.5f)));
                pixel[2] = static_cast<unsigned char>(std::min(255.f, std::max(0.f, b + 0.5f)));
            }
        }
    }
}

bool JpegDecoder::decode(const unsigned char* data, std::size_t size) {
    reset();
    if (data == nullptr || size < 4) return fail("jpeg: file too small");
    bytes_.assign(data, data + size);
    if (!parse()) return false;
    if (!decodeScan()) return false;
    if (!sawFrame_ || !sawScan_) return fail("jpeg: incomplete image");
    buildImage();
    return image_.valid();
}

} // namespace fuhglgraphics::io
