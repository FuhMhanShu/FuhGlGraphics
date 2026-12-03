/// @file inflate.cpp
/// @brief G2b: DEFLATE (RFC 1951) / zlib (RFC 1950) decompressor — see inflate.hpp.
///
/// The decoder follows the reference structure of `puff.c` (bit reader → canonical
/// Huffman codes → block loop) but is written against this project's conventions:
/// classes with named members, `bool` + error string instead of exceptions, and an
/// explicit output limit so a corrupt asset cannot exhaust memory.

#include "fuhglgraphics/io/inflate.hpp"

#include <cstring>

namespace fuhglgraphics::io {

namespace {

/// @brief Length codes 257..285: base length and extra bits (RFC 1951 §3.2.5).
constexpr std::uint16_t kLengthBase[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::uint8_t kLengthExtra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};

/// @brief Distance codes 0..29: base distance and extra bits (RFC 1951 §3.2.5).
constexpr std::uint16_t kDistanceBase[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::uint8_t kDistanceExtra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

/// @brief Transmission order of the code-length alphabet (RFC 1951 §3.2.7).
constexpr std::uint8_t kCodeLengthOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                               11, 4, 12, 3, 13, 2, 14, 1, 15};

/// @brief Longest Huffman code DEFLATE allows.
constexpr int kMaxCodeBits = 15;

} // namespace

// --- bit reader --------------------------------------------------------------------------

void InflateDecoder::BitReader::refill() {
    while (bitCount <= 24 && pos < size) {
        bitBuf |= static_cast<std::uint32_t>(data[pos++]) << bitCount;
        bitCount += 8;
    }
}

bool InflateDecoder::BitReader::bits(int count, std::uint32_t& value) {
    if (count == 0) {
        value = 0;
        return true;
    }
    if (bitCount < count) refill();
    if (bitCount < count) return false; // input exhausted mid-code
    value = bitBuf & ((1u << count) - 1u);
    bitBuf >>= count;
    bitCount -= count;
    return true;
}

void InflateDecoder::BitReader::alignToByte() {
    const int remainder = static_cast<int>(consumedBits() & 7u);
    if (remainder != 0) {
        const int drop = 8 - remainder;
        bitBuf >>= drop;
        bitCount -= drop;
    }
}

// --- canonical Huffman codes -------------------------------------------------------------

bool InflateDecoder::HuffmanCode::build(const unsigned char* lengths, int symbolCount) {
    std::memset(count, 0, sizeof count);
    for (int symbol = 0; symbol < symbolCount; ++symbol) ++count[lengths[symbol]];

    if (count[0] == symbolCount) return true; // no codes at all: valid but unused

    // reject over-subscribed sets: the code space cannot hold them
    int left = 1;
    for (int length = 1; length <= kMaxCodeBits; ++length) {
        left <<= 1;
        left -= count[length];
        if (left < 0) return false;
    }
    // symbols ordered by (length, symbol) — the canonical code order
    std::uint16_t offset[kMaxCodeBits + 1] = {};
    for (int length = 1; length < kMaxCodeBits; ++length)
        offset[length + 1] = static_cast<std::uint16_t>(offset[length] + count[length]);
    for (int symbol = 0; symbol < symbolCount; ++symbol) {
        const int length = lengths[symbol];
        if (length != 0) symbols[offset[length]++] = static_cast<std::uint16_t>(symbol);
    }
    return true;
}

bool InflateDecoder::HuffmanCode::decode(BitReader& reader, int& result) const {
    int code = 0;
    int first = 0;
    int index = 0;
    for (int length = 1; length <= kMaxCodeBits; ++length) {
        std::uint32_t bit = 0;
        if (!reader.bits(1, bit)) return false;
        code |= static_cast<int>(bit);
        const int countAtLength = count[length];
        if (code - first < countAtLength) {
            result = symbols[index + (code - first)];
            return true;
        }
        index += countAtLength;
        first = (first + countAtLength) << 1;
        code <<= 1;
    }
    return false; // no matching code within 15 bits
}

// --- public entry points ----------------------------------------------------------------

void InflateDecoder::reset() {
    out_.clear();
    error_.clear();
}

bool InflateDecoder::fail(const char* reason) {
    error_ = reason;
    out_.clear();
    return false;
}

bool InflateDecoder::appendByte(unsigned char value) {
    if (outputLimit_ != 0 && out_.size() >= outputLimit_) return fail("output limit exceeded");
    out_.push_back(value);
    return true;
}

std::uint32_t InflateDecoder::adler32() const {
    std::uint32_t low = 1, high = 0;
    for (const unsigned char byte : out_) {
        low = (low + byte) % 65521u;
        high = (high + low) % 65521u;
    }
    return (high << 16) | low;
}

bool InflateDecoder::raw(const unsigned char* data, std::size_t size) {
    reset();
    if (!data || size == 0) return fail("empty deflate stream");
    BitReader reader;
    reader.data = data;
    reader.size = size;
    return inflate(reader);
}

bool InflateDecoder::zlib(const unsigned char* data, std::size_t size) {
    reset();
    if (!data || size < 6) return fail("truncated zlib stream");
    const unsigned cmf = data[0];
    const unsigned flg = data[1];
    if ((cmf & 0x0fu) != 8u) return fail("zlib: unsupported compression method");
    if (((cmf << 8) | flg) % 31u != 0u) return fail("zlib: bad header check (FCHECK)");
    if ((flg & 0x20u) != 0u) return fail("zlib: preset dictionaries are not supported");

    BitReader reader;
    reader.data = data + 2;
    reader.size = size - 2;
    if (!inflate(reader)) return false;

    // the 4-byte Adler-32 trailer follows the last block (byte-aligned)
    reader.alignToByte();
    if (reader.bitCount < 32) reader.refill();
    if (reader.bitCount < 32) return fail("zlib: missing Adler-32 trailer");
    std::uint32_t stored = 0;
    for (int byteIndex = 0; byteIndex < 4; ++byteIndex) {
        std::uint32_t byteValue = 0;
        reader.bits(8, byteValue);
        stored = (stored << 8) | byteValue;
    }
    if (stored != adler32()) return fail("zlib: Adler-32 mismatch");
    return true;
}

// --- block loop -------------------------------------------------------------------------

bool InflateDecoder::inflate(BitReader& reader) {
    HuffmanCode fixedLiterals;
    HuffmanCode fixedDistances;
    bool fixedBuilt = false;

    bool last = false;
    while (!last) {
        std::uint32_t lastBit = 0, type = 0;
        if (!reader.bits(1, lastBit)) return fail("truncated stream (block header)");
        if (!reader.bits(2, type)) return fail("truncated stream (block type)");
        last = lastBit != 0;
        switch (type) {
            case 0:
                if (!storedBlock(reader)) return false;
                break;
            case 1: {
                if (!fixedBuilt) { // RFC 1951 §3.2.6 fixed alphabets, built once
                    unsigned char literalLengths[288];
                    unsigned char distanceLengths[30];
                    for (int symbol = 0; symbol < 144; ++symbol) literalLengths[symbol] = 8;
                    for (int symbol = 144; symbol < 256; ++symbol) literalLengths[symbol] = 9;
                    for (int symbol = 256; symbol < 280; ++symbol) literalLengths[symbol] = 7;
                    for (int symbol = 280; symbol < 288; ++symbol) literalLengths[symbol] = 8;
                    for (int symbol = 0; symbol < 30; ++symbol) distanceLengths[symbol] = 5;
                    fixedLiterals.build(literalLengths, 288);
                    fixedDistances.build(distanceLengths, 30);
                    fixedBuilt = true;
                }
                if (!huffmanBlock(reader, fixedLiterals, fixedDistances)) return false;
                break;
            }
            case 2: {
                HuffmanCode literals;
                HuffmanCode distances;
                if (!buildDynamicTables(reader, literals, distances)) return false;
                if (!huffmanBlock(reader, literals, distances)) return false;
                break;
            }
            default:
                return fail("invalid block type (BTYPE = 3)");
        }
    }
    return true;
}

bool InflateDecoder::storedBlock(BitReader& reader) {
    reader.alignToByte();
    std::uint32_t length = 0, lengthCheck = 0;
    if (!reader.bits(16, length) || !reader.bits(16, lengthCheck))
        return fail("truncated stored block header");
    if ((length ^ 0xFFFFu) != lengthCheck) return fail("stored block length mismatch");
    for (std::uint32_t index = 0; index < length; ++index) {
        std::uint32_t value = 0;
        if (!reader.bits(8, value)) return fail("truncated stored block payload");
        if (!appendByte(static_cast<unsigned char>(value))) return false;
    }
    return true;
}

bool InflateDecoder::huffmanBlock(BitReader& reader, const HuffmanCode& literals,
                                  const HuffmanCode& distances) {
    while (true) {
        int symbol = 0;
        if (!literals.decode(reader, symbol)) return fail("bad literal/length code");
        if (symbol < 256) {
            if (!appendByte(static_cast<unsigned char>(symbol))) return false;
            continue;
        }
        if (symbol == 256) return true; // end of block
        if (symbol < 257 || symbol > 285) return fail("invalid length code");
        const int lengthIndex = symbol - 257;
        std::uint32_t extraBits = 0;
        if (!reader.bits(kLengthExtra[lengthIndex], extraBits)) return fail("truncated length");
        const unsigned length = kLengthBase[lengthIndex] + extraBits;
        if (!copyBackReference(reader, distances, length)) return false;
    }
}

bool InflateDecoder::copyBackReference(BitReader& reader, const HuffmanCode& distances,
                                       unsigned length) {
    int distanceSymbol = 0;
    if (!distances.decode(reader, distanceSymbol)) return fail("bad distance code");
    if (distanceSymbol > 29) return fail("invalid distance code");
    std::uint32_t extraBits = 0;
    if (!reader.bits(kDistanceExtra[distanceSymbol], extraBits)) return fail("truncated distance");
    const std::size_t distance = kDistanceBase[distanceSymbol] + extraBits;
    if (distance > out_.size()) return fail("distance reaches before the output start");
    // byte-wise copy: overlapping back-references (distance < length) are legal and
    // deliberately repeat the pattern, so memcpy is not applicable
    for (unsigned index = 0; index < length; ++index) {
        if (!appendByte(out_[out_.size() - distance])) return false;
    }
    return true;
}

bool InflateDecoder::buildDynamicTables(BitReader& reader, HuffmanCode& literals,
                                        HuffmanCode& distances) {
    std::uint32_t literalCount = 0, distanceCount = 0, codeLengthCount = 0;
    if (!reader.bits(5, literalCount) || !reader.bits(5, distanceCount) ||
        !reader.bits(4, codeLengthCount))
        return fail("truncated dynamic block header");
    const int literalSymbols = static_cast<int>(literalCount) + 257;
    const int distanceSymbols = static_cast<int>(distanceCount) + 1;
    const int codeLengthSymbols = static_cast<int>(codeLengthCount) + 4;
    if (literalSymbols > 286) return fail("too many literal/length symbols");
    if (distanceSymbols > 30) return fail("too many distance symbols");

    unsigned char codeLengthLengths[19] = {};
    for (int index = 0; index < codeLengthSymbols; ++index) {
        std::uint32_t length = 0;
        if (!reader.bits(3, length)) return fail("truncated code-length table");
        codeLengthLengths[kCodeLengthOrder[index]] = static_cast<unsigned char>(length);
    }
    HuffmanCode codeLengths;
    if (!codeLengths.build(codeLengthLengths, 19)) return fail("invalid code-length code");

    unsigned char lengths[286 + 30] = {};
    const int total = literalSymbols + distanceSymbols;
    int index = 0;
    while (index < total) {
        int symbol = 0;
        if (!codeLengths.decode(reader, symbol)) return fail("bad code-length code");
        if (symbol < 16) {
            lengths[index++] = static_cast<unsigned char>(symbol);
            continue;
        }
        std::uint32_t repeatBits = 0;
        int repeat = 0;
        unsigned char value = 0;
        if (symbol == 16) {
            if (index == 0) return fail("repeat of a previous length without a predecessor");
            if (!reader.bits(2, repeatBits)) return fail("truncated length repeat");
            repeat = static_cast<int>(repeatBits) + 3;
            value = lengths[index - 1];
        } else if (symbol == 17) {
            if (!reader.bits(3, repeatBits)) return fail("truncated zero repeat");
            repeat = static_cast<int>(repeatBits) + 3;
        } else {
            if (!reader.bits(7, repeatBits)) return fail("truncated long zero repeat");
            repeat = static_cast<int>(repeatBits) + 11;
        }
        if (index + repeat > total) return fail("length repeat overruns the alphabet");
        for (int copyIndex = 0; copyIndex < repeat; ++copyIndex) lengths[index++] = value;
    }

    if (!literals.build(lengths, literalSymbols)) return fail("invalid literal/length code");
    if (!distances.build(lengths + literalSymbols, distanceSymbols))
        return fail("invalid distance code");
    return true;
}

} // namespace fuhglgraphics::io
