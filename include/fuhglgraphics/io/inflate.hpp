#pragma once

/// @file inflate.hpp
/// @brief G2b: DEFLATE decompression (RFC 1951) and its zlib wrapper (RFC 1950) — the
/// compression inside PNG IDAT streams and any `.gz`-style payload the editor loads.
///
/// Why own code: the Qt-free core must decode PNG without zlib/Qt, and one
/// header + source pair (~300 lines, no dependency outside the standard library) keeps
/// the build requirement at "C++17 only".
///
/// Scope: one-shot decompression of a complete stream.
/// Supported: stored / fixed-Huffman / dynamic-Huffman blocks, back-references with
/// overlapping copies, zlib header with FCHECK validation and the Adler-32 trailer check.
/// Not supported: preset dictionaries (FDICT) — rejected with a clear error, since no PNG
/// or asset in this project uses them.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::io {

/// @brief One-shot DEFLATE/zlib decompressor (no exceptions, no hidden state).
///
/// Usage: construct, optionally set an output limit, call `raw()` or `zlib()`, then read
/// `out()`. A failing call returns `false`, leaves `out()` empty and describes the reason
/// in `error()`.
class InflateDecoder {
public:
    /// @brief Upper bound for the decompressed size (protects against decompression
    /// bombs; PNG callers know the expected size from the header). 0 = unlimited.
    void setOutputLimit(std::size_t limit) { outputLimit_ = limit; }

    /// @brief Decompresses a raw DEFLATE stream (no zlib header/trailer).
    bool raw(const unsigned char* data, std::size_t size);

    /// @brief Decompresses a zlib stream: 2-byte header (CMF/FLG with FCHECK), DEFLATE
    /// payload, 4-byte big-endian Adler-32 over the decompressed bytes.
    bool zlib(const unsigned char* data, std::size_t size);

    /// @brief The decompressed bytes (empty after a failure).
    const std::vector<unsigned char>& out() const { return out_; }
    /// @brief Human-readable reason of the last failure (empty on success).
    const std::string& error() const { return error_; }

private:
    /// @brief LSB-first bit reader over the input (RFC 1951 §3.1.1).
    struct BitReader {
        const unsigned char* data = nullptr;
        std::size_t size = 0;
        std::size_t pos = 0;      ///< next byte to load into the bit buffer
        std::uint32_t bitBuf = 0; ///< not yet consumed bits, LSB = next bit
        int bitCount = 0;         ///< valid bits in bitBuf

        void refill();
        bool bits(int count, std::uint32_t& value);
        void alignToByte();
        /// @brief Total number of consumed bits (used for the byte alignment math).
        std::size_t consumedBits() const { return pos * 8 - static_cast<std::size_t>(bitCount); }
    };

    /// @brief Canonical Huffman code (RFC 1951 §3.2.2), resolved bit by bit.
    struct HuffmanCode {
        std::uint16_t count[16]{};   ///< number of codes per bit length
        std::uint16_t symbols[288]{}; ///< symbols ordered by code value
        bool build(const unsigned char* lengths, int symbolCount);
        bool decode(BitReader& reader, int& result) const;
    };

    void reset();
    bool inflate(BitReader& reader);
    bool storedBlock(BitReader& reader);
    bool huffmanBlock(BitReader& reader, const HuffmanCode& literals, const HuffmanCode& distances);
    bool buildDynamicTables(BitReader& reader, HuffmanCode& literals, HuffmanCode& distances);
    bool copyBackReference(BitReader& reader, const HuffmanCode& distances, unsigned length);
    bool appendByte(unsigned char value);
    bool fail(const char* reason);
    std::uint32_t adler32() const;

    std::vector<unsigned char> out_;
    std::string error_;
    std::size_t outputLimit_ = 0;
};

} // namespace fuhglgraphics::io
