#pragma once

/// @file scan_material.hpp
/// @brief P8 photogrammetry material path (Effect::ScanMaterials).
///
/// A scanned asset carries more than the three texture slots of fuhgl::render::Material:
///  - an **ORM** map (R = AO, G = roughness, B = metallic, glTF packing) that replaces the
///    material's scalar roughness/metallic and multiplies its AO,
///  - a tiling **detail normal** + **detail albedo** that add micro detail at close range
///    (the unique bake runs out of texels there). The detail is world-space triplanar, so
///    it has no UV seams, and it fades out between detailFadeStart and detailFadeEnd.
///
/// Register the extra maps per material on the renderer
/// (DeferredRenderer::setScanMaterial). With the effect off (the default), or on items
/// without an entry, the G-buffer is unchanged: the material's albedo/normal maps and its
/// scalar roughness/metallic/ao are used (set those to the asset's mean values as fallback).
/// The CPU twins below mirror the GLSL in gbuffer.frag.

#include <fuhgl/gl/texture.hpp>
#include <fuhgl/math.hpp>

#include <cstdint>
#include <memory>

namespace fuhglgraphics::render {

/// G-buffer pass texture units of the scan maps (free in that pass: the lighting units).
inline constexpr int kTextureUnitScanOrm = 6;
inline constexpr int kTextureUnitScanDetailNormal = 7;
inline constexpr int kTextureUnitScanDetailAlbedo = 8;

/// @brief Extra maps + parameters of one scanned material.
struct ScanMaterial {
    const fuhgl::Texture* orm = nullptr;          ///< R AO, G roughness, B metallic (linear)
    const fuhgl::Texture* detailNormal = nullptr; ///< tiling tangent-space normal (repeat)
    const fuhgl::Texture* detailAlbedo = nullptr; ///< tiling grey, 0.5 = neutral (repeat, linear)
    float detailTiling = 5.f;      ///< detail repeats per metre (world-space triplanar)
    float detailStrength = 1.f;    ///< detail normal strength
    float detailAlbedoStrength = 1.f;
    float detailFadeStart = 1.5f;  ///< metres from the camera: full detail closer than this
    float detailFadeEnd = 9.f;     ///< ... none beyond this
    float aoStrength = 1.f;        ///< ORM AO weight 0..1
    float roughnessScale = 1.f;    ///< multiplies the ORM roughness
    float metallicScale = 1.f;     ///< multiplies the ORM metallic
};

/// @brief Feature bits of a scan material as the shader sees them (1 ORM, 2 detail normal,
/// 4 detail albedo). 0 = nothing to do.
inline int scanFeatureMask(const ScanMaterial& m) {
    return (m.orm ? 1 : 0) | (m.detailNormal ? 2 : 0) | (m.detailAlbedo ? 4 : 0);
}

/// @brief Detail weight at camera distance `dist` (1 near, 0 far, smooth in between).
inline float scanDetailFade(float dist, const ScanMaterial& m) {
    const float span = m.detailFadeEnd - m.detailFadeStart;
    if (span <= 1e-5f) return dist <= m.detailFadeStart ? 1.f : 0.f;
    float t = (dist - m.detailFadeStart) / span;
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    return 1.f - t * t * (3.f - 2.f * t);
}

/// @brief Triplanar blend weights (|n|^4, normalized) for the x, y and z projections.
inline fuhgl::math::Vec3 scanTriplanarWeights(const fuhgl::math::Vec3& n) {
    fuhgl::math::Vec3 w(n.x * n.x, n.y * n.y, n.z * n.z);
    w = fuhgl::math::Vec3(w.x * w.x, w.y * w.y, w.z * w.z);
    const float s = w.x + w.y + w.z;
    return s > 0.f ? w / s : fuhgl::math::Vec3(0.f, 1.f, 0.f);
}

/// @brief Overlay of a grey detail value (0.5 = neutral) with weight w.
inline fuhgl::math::Vec3 scanDetailOverlay(const fuhgl::math::Vec3& albedo, float detail, float w) {
    return albedo * (1.f + (2.f * detail - 1.f) * w);
}

/// @brief Final AO: material AO times the ORM AO weighted by strength.
inline float scanAo(float materialAo, float ormAo, float strength) {
    return materialAo * (1.f + (ormAo - 1.f) * strength);
}

/// @brief Uploads an RGBA8 image (`width` x `height`, row 0 = v 0, e.g. the pixels of a
/// procedural::ScanImage) as 2D texture with mips (trilinear). All maps are plain
/// RGBA8 (the renderer decodes sRGB albedo itself, uSrgbAlbedo). repeat = GL_REPEAT (detail
/// maps), else clamp to edge. Needs a current GL context; nullptr for an empty image.
std::unique_ptr<fuhgl::Texture> uploadScanImage(int width, int height, const std::uint8_t* rgba, bool repeat);

} // namespace fuhglgraphics::render
