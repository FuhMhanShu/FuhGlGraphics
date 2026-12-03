/// @file image.cpp
/// @brief G2b: image format sniffing + decoder dispatch — see image.hpp.

#include "fuhglgraphics/io/image.hpp"

#include "fuhglgraphics/io/jpeg.hpp"
#include "fuhglgraphics/io/png.hpp"

#include <cstring>

namespace fuhglgraphics::io {

ImageFormat sniffImageFormat(const unsigned char* bytes, std::size_t size) {
    static const unsigned char kPngSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes == nullptr) return ImageFormat::Unknown;
    if (size >= sizeof kPngSignature && std::memcmp(bytes, kPngSignature, sizeof kPngSignature) == 0)
        return ImageFormat::Png;
    // JPEG: SOI marker (0xFFD8) followed by the first segment marker (0xFFxx)
    if (size >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) return ImageFormat::Jpeg;
    return ImageFormat::Unknown;
}

bool decodeImage(const unsigned char* bytes, std::size_t size, ImageData& image, std::string* error) {
    image = ImageData{};
    switch (sniffImageFormat(bytes, size)) {
        case ImageFormat::Png: {
            PngDecoder decoder;
            if (decoder.decode(bytes, size)) {
                image = decoder.image();
                return true;
            }
            if (error) *error = decoder.error();
            return false;
        }
        case ImageFormat::Jpeg: {
            JpegDecoder decoder;
            if (decoder.decode(bytes, size)) {
                image = decoder.image();
                return true;
            }
            if (error) *error = decoder.error();
            return false;
        }
        case ImageFormat::Unknown:
        default:
            if (error) *error = "unsupported image container (PNG and baseline JPEG only)";
            return false;
    }
}

bool decodeImage(const std::vector<unsigned char>& bytes, ImageData& image, std::string* error) {
    return decodeImage(bytes.data(), bytes.size(), image, error);
}

} // namespace fuhglgraphics::io
