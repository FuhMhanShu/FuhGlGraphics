#pragma once

/// @file character_textures.hpp
/// @brief Character pipeline, step 3 textures: procedural (AI-free) material maps of the
/// skin and eye shaders plus GPU block compression.
///
/// - Detail normal (pores + skin micro relief): periodic Worley pits + crossing micro
///   grooves with integer wave vectors + periodic fBm — seamlessly tiling, BC5.
/// - Wrinkle normal: parallel creases with periodic wobble and depth variation, BC5; the
///   skin shader rotates it per wrinkle zone (forehead horizontal, glabella vertical, ...).
/// - Iris albedo (BC7 sRGB): radial stroma fibers, collarette, crypts, limbal ring, pupil.
/// - Iris height (BC4): collarette ridge, fiber relief, pupil hole — parallax occlusion map.
/// Encoders: BC4 / BC5 (8-value mode, exhaustive index search) and BC7 mode 6 (principal
/// axis endpoints, p-bit search, anchor fix-up); decoders for validation.

#include <fuhglgraphics/character/character_asset.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::character {

/// @brief Uncompressed float image, channels interleaved, values in [0, 1].
struct TextureImage {
    std::uint32_t width = 0, height = 0;
    std::uint32_t channels = 0;
    std::vector<float> texels;
    float at(std::uint32_t x, std::uint32_t y, std::uint32_t c) const {
        return texels[(static_cast<std::size_t>(y) * width + x) * channels + c];
    }
    float& at(std::uint32_t x, std::uint32_t y, std::uint32_t c) {
        return texels[(static_cast<std::size_t>(y) * width + x) * channels + c];
    }
};

/// @brief Compressed (or raw RGBA8) texture with its mip chain, ready for upload/streaming.
struct TexturePayload {
    TextureDesc desc;
    std::vector<std::vector<std::uint8_t>> mips; ///< mip 0 first
    std::uint64_t bytes() const;
};

// --- generators (all tile seamlessly) ---------------------------------------------------

/// @brief 2 channels: tangent-space normal xy encoded as 0.5 + 0.5 * n (z reconstructed).
TextureImage generateDetailNormalMap(std::uint32_t size, unsigned seed, float strength = 1.f);
/// @brief 2 channels: crease normal xy (creases run along x, stacked in y).
TextureImage generateWrinkleNormalMap(std::uint32_t size, unsigned seed, float strength = 1.f);
/// @brief 4 channels (sRGB-encoded rgb, alpha = iris mask): texture center = pupil center,
/// radius 0.5 in uv = limbus.
TextureImage generateIrisAlbedo(std::uint32_t size, const EyeMaterial& eye, unsigned seed);
/// @brief 1 channel: 1 = iris surface at the limbus plane, 0 = deepest (pupil).
TextureImage generateIrisHeight(std::uint32_t size, const EyeMaterial& eye, unsigned seed);

// --- mips + compression -----------------------------------------------------------------

/// @brief Box-filtered mip chain down to 1x1 (normal maps are renormalized per level).
std::vector<TextureImage> buildMipChain(const TextureImage& base, bool normalMap);

std::vector<std::uint8_t> encodeBC4(const TextureImage& img, std::uint32_t channel);
std::vector<std::uint8_t> encodeBC5(const TextureImage& img);      ///< channels 0, 1
std::vector<std::uint8_t> encodeBC7(const TextureImage& img);      ///< RGBA (missing = opaque/0)
TextureImage decodeBC4(const std::vector<std::uint8_t>& data, std::uint32_t w, std::uint32_t h);
TextureImage decodeBC5(const std::vector<std::uint8_t>& data, std::uint32_t w, std::uint32_t h);
TextureImage decodeBC7(const std::vector<std::uint8_t>& data, std::uint32_t w, std::uint32_t h);

/// @brief Peak signal-to-noise ratio (dB) over the first `channels` channels.
float psnr(const TextureImage& a, const TextureImage& b, std::uint32_t channels);

/// @brief Mip chain + compression into `format` (BC4 uses channel 0, BC5 channels 0/1).
TexturePayload compressTexture(const TextureImage& base, MaterialSlot slot, TextureFormat format,
                               bool normalMap, const std::string& streamingKey, float tiling = 1.f);

/// @brief Generates + compresses every procedural map the asset's material descriptors
/// list (DetailNormal, WrinkleNormal, IrisAlbedo, IrisHeight) at the descriptor sizes.
std::vector<TexturePayload> bakeCharacterTextures(const CharacterAsset& asset);

} // namespace fuhglgraphics::character
