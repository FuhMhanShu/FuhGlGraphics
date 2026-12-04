#pragma once

/// @file jpeg.hpp
/// @brief G2b: baseline JPEG decoder for glTF textures (grayscale + YCbCr, any subsampling).
///
/// Reference: ITU-T T.81 / ISO/IEC 10918-1, sequential DCT with Huffman coding (the
/// "baseline" and "extended sequential" process every glTF exporter emits).
/// Output layout is the single RGBA8 form of `io/image.hpp`.
///
/// Supported: SOF0/SOF1, 8-bit precision, 1 or 3 components, quantisation tables given
/// with 8- or 16-bit precision, 4:4:4 / 4:2:2 / 4:2:0 / 4:1:1 subsampling (any integer
/// H/V factors, chroma is upsampled by sample replication), restart intervals (DRI/RSTn),
/// Adobe APP14 colour transform (transform 0 = RGB, 1 = YCbCr), JFIF APP0.
/// Not supported (rejected with a message instead of a wrong image): progressive
/// (SOF2), arithmetic coding, 12-bit precision, CMYK/YCCK (4 components).
///
/// Accuracy: the IDCT runs in float with a precomputed cosine table (built once through
/// `dmath::cos`, so the table — and with it every decoded pixel — is bit-identical on all
/// platforms), and decoded samples may differ from other decoders by ±1 LSB. That is
/// irrelevant for textures and is why the tests compare against an independent encoder
/// with a tolerance instead of exact bytes.

#include "image.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::io {

/// @brief One-shot baseline JPEG decoder.
class JpegDecoder {
public:
    /// @brief Decodes a complete baseline JPEG file image.
    bool decode(const unsigned char* data, std::size_t size);

    /// @brief The decoded image (valid after a successful `decode()`).
    const ImageData& image() const { return image_; }
    /// @brief Human-readable reason of the last failure (empty on success).
    const std::string& error() const { return error_; }

private:
    /// @brief Colour model of the decoded components.
    enum class ColorSpace { Grayscale, YCbCr, Rgb };

    /// @brief One component of the frame (SOF) plus its decoded sample plane.
    struct Component {
        int id = 0;              ///< component identifier from SOF
        int horizontal = 1;      ///< sampling factor H (1..4)
        int vertical = 1;        ///< sampling factor V (1..4)
        int quantTable = 0;      ///< quantisation table selector
        int dcTable = 0;         ///< DC Huffman table selector (from SOS)
        int acTable = 0;         ///< AC Huffman table selector (from SOS)
        int stride = 0;          ///< plane row stride in samples (blocks * 8)
        int rows = 0;            ///< plane height in samples
        std::vector<unsigned char> plane; ///< decoded samples, 8 bit
    };

    /// @brief Bit reader over the entropy-coded segment: MSB first, 0xFF00 unstuffed,
    /// and any other 0xFFxx sequence ends the scan (marker).
    struct BitReader {
        const unsigned char* data = nullptr;
        std::size_t size = 0;
        std::size_t position = 0;
        std::uint32_t bitBuffer = 0;
        int bitCount = 0;
        bool markerHit = false; ///< a marker ended the entropy-coded data

        void refill();
        bool bits(int count, std::uint32_t& value);
        void alignToByte();
    };

    /// @brief Canonical Huffman table built from a DHT segment.
    struct HuffmanTable {
        bool valid = false;
        unsigned char counts[17]{};     ///< number of codes of each length (1..16)
        std::vector<unsigned char> values; ///< symbols in canonical order
        std::uint32_t maxCode[18]{};
        int valueOffset[17]{};
        bool build(const unsigned char* countsPerLength, const unsigned char* symbols, int symbolCount);
        bool decode(BitReader& reader, int& symbol) const;
    };

    /// @brief Quantisation table in natural (row-major) order.
    struct QuantTable {
        bool valid = false;
        unsigned short value[64]{};
    };

    /// @brief Position in the byte stream and the reader of the current scan.
    BitReader reader_;

    bool parse();                                  ///< marker walk up to and including SOS
    bool decodeScan();                             ///< entropy-coded MCUs
    /// @brief Decodes one 8x8 block (Huffman → dequantise → IDCT) into the plane.
    bool decodeHuffmanBlock(Component& component, int& dcPrediction, int blockX, int blockY);
    // the segment handlers all take the segment payload (length field already stripped)
    bool startOfFrame(const unsigned char* payload, int payloadLength);
    bool defineQuantTable(const unsigned char* payload, int payloadLength);
    bool defineHuffmanTable(const unsigned char* payload, int payloadLength);
    void inverseDct(const int coefficients[64], unsigned char* out, int stride) const;
    void buildImage();                             ///< upsample + colour convert into image_
    int sampleAt(const Component& component, int x, int y) const;

    void reset();
    bool fail(const std::string& reason);
    /// @brief Reads the next marker; returns 0 at end of the input.
    unsigned readMarker();

    std::vector<unsigned char> bytes_;
    std::size_t position_ = 0;
    ImageData image_;
    std::string error_;

    Component components_[4];
    int componentCount_ = 0;
    int width_ = 0;
    int height_ = 0;
    int maxHorizontal_ = 1;
    int maxVertical_ = 1;
    int restartInterval_ = 0;
    int adobeTransform_ = -1; ///< APP14 transform flag, -1 when absent
    QuantTable quant_[4];
    HuffmanTable huffman_[2][4]; ///< [0] = DC, [1] = AC, 4 selectors each
    bool sawFrame_ = false;
    bool sawScan_ = false;
    bool hasExplicitRgb_ = false; ///< component ids R,G,B or Adobe transform 0
};

} // namespace fuhglgraphics::io
