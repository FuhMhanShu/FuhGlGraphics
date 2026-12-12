#pragma once

/// @file surface_layers.hpp
/// @brief P2 terrain and material weathering of the lighting pass:
/// - Effect::TerrainLayers: the terrain material (one G-buffer material ID) becomes a blend of
///   four procedural layers — grass, dirt, rock, mud — picked by slope, height above the mud
///   level, moisture (the live sim field when bound, else noise) and noise patches, with a
///   height-based blend (layers meet along their relief, not in smooth gradients) and a detail
///   normal from the blended relief that fades out with distance. Rock uses triplanar noise.
/// - Effect::SurfaceWear: any material in a material-ID mask gets edge wear on convex edges
///   (curvature from the G-buffer normals/depth), grime in concave corners and occluded
///   cavities, moss on upward faces and a dust film.
/// This header holds the settings and the pure CPU twins of the GLSL in
/// shaders/deferred/lighting/surface_layers.glsl (unit-testable, no GL).

#include <fuhgl/math/vec.hpp>

#include <cmath>
#include <cstdint>

namespace fuhglgraphics::render {

/// @brief Effect::TerrainLayers settings (DeferredRenderer::terrainLayers). Colors are sRGB
/// (like authored albedo); the renderer decodes them to linear.
struct TerrainLayerSettings {
    std::uint32_t materialId = 1;                      ///< G-buffer material ID of the terrain
    fuhgl::math::Vec3 grassColor{0.25f, 0.31f, 0.13f};
    fuhgl::math::Vec3 dirtColor{0.36f, 0.29f, 0.21f};
    fuhgl::math::Vec3 rockColor{0.37f, 0.36f, 0.34f};
    fuhgl::math::Vec3 mudColor{0.22f, 0.17f, 0.12f};
    fuhgl::math::Vec4 roughness{0.88f, 0.92f, 0.72f, 0.42f}; ///< grass, dirt, rock, mud
    float scale = 1.f;            ///< world size of the layer patterns (1 = ~1 m dirt patches)
    float rockSlopeStart = 0.3f;  ///< slope (1 - N.y) where rock starts to show (~46 deg)
    float rockSlopeEnd = 0.5f;    ///< slope where it is fully rock (60 deg)
    float mudLevel = 0.f;         ///< world y below which (+ mudBand) flat ground turns to mud
    float mudBand = 0.6f;         ///< height of the mud transition above mudLevel
    float dirtAmount = 0.6f;      ///< share of bare dirt patches in the grass 0..1
    float blendDepth = 0.18f;     ///< height-blend softness (small = crisp layer borders)
    float detail = 1.f;           ///< detail normal strength (0 = off)
    float baseTint = 0.35f;       ///< how much of the mesh albedo (vertex colors) tints the layers 0..1
    float detailFadeDistance = 60.f; ///< detail normal fades out toward this camera distance
};

/// @brief Effect::SurfaceWear settings (DeferredRenderer::surfaceWear). Colors are sRGB.
struct SurfaceWearSettings {
    std::uint32_t materialMask = 0xFFFFFFFFu; ///< bit i = material ID i is worn (IDs >= 32: never)
    float edge = 0.8f;    ///< edge wear on convex edges 0..1 (lighter, rougher)
    float grime = 0.6f;   ///< grime in concave corners and occluded cavities 0..1
    float moss = 0.25f;   ///< moss on upward faces 0..1
    float dust = 0.15f;   ///< dust film on upward faces 0..1
    float radius = 0.05f; ///< world width of the worn edge / grime band (m)
    fuhgl::math::Vec3 grimeColor{0.16f, 0.13f, 0.10f};
    fuhgl::math::Vec3 mossColor{0.22f, 0.31f, 0.13f};
    fuhgl::math::Vec3 dustColor{0.58f, 0.54f, 0.48f};
};

namespace detail {
inline float sat(float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); }
inline float smooth(float e0, float e1, float x) {
    const float t = sat((x - e0) / (e1 - e0));
    return t * t * (3.f - 2.f * t);
}
} // namespace detail

/// @brief Layer weights (grass, dirt, rock, mud), summing to 1.
/// @param slope 1 - N.y (0 = flat, 1 = vertical)
/// @param heightAboveMud world y - mudLevel
/// @param moisture 0..1 (sim field or noise)
/// @param n1, n2 patch noises in [0, 1]
/// GLSL twin: tlWeights() in surface_layers.glsl.
inline fuhgl::math::Vec4 terrainLayerWeights(float slope, float heightAboveMud, float moisture, float n1, float n2,
                                             const TerrainLayerSettings& s) {
    using detail::sat;
    using detail::smooth;
    const float rock = smooth(s.rockSlopeStart, s.rockSlopeEnd, slope + (n1 - 0.5f) * 0.12f);
    const float low = s.mudBand > 1e-4f ? smooth(s.mudBand, 0.f, heightAboveMud) : (heightAboveMud <= 0.f ? 1.f : 0.f);
    const float flat = 1.f - smooth(0.08f, 0.2f, slope);
    const float mudF = sat(low * 0.9f + smooth(0.62f, 0.9f, moisture) * 0.55f) * flat;
    const float dirtF = sat(smooth(0.5f, 0.72f, n2) * s.dirtAmount + smooth(0.1f, 0.24f, slope) * 0.75f);
    const float rest = (1.f - rock) * (1.f - mudF);
    return {rest * (1.f - dirtF), rest * dirtF, rock, (1.f - rock) * mudF}; // sums to 1
}

/// @brief Height blend: a layer wins where its weight plus its relief height is highest;
/// within `depth` of the winner layers mix. Layers with zero weight never appear.
/// GLSL twin: tlBlend() in surface_layers.glsl.
inline fuhgl::math::Vec4 terrainHeightBlend(fuhgl::math::Vec4 w, fuhgl::math::Vec4 h, float depth) {
    const float d = depth > 1e-4f ? depth : 1e-4f;
    const float sc[4] = {w.x + 0.5f * h.x, w.y + 0.5f * h.y, w.z + 0.5f * h.z, w.w + 0.5f * h.w};
    const float wi[4] = {w.x, w.y, w.z, w.w};
    float m = -1e9f;
    for (int i = 0; i < 4; ++i)
        if (wi[i] > 0.f && sc[i] > m) m = sc[i];
    float r[4];
    float sum = 0.f;
    for (int i = 0; i < 4; ++i) {
        const float gate = detail::sat(wi[i] * 20.f);
        r[i] = (sc[i] - m + d > 0.f ? sc[i] - m + d : 0.f) * gate;
        sum += r[i];
    }
    if (sum <= 1e-6f) return w;
    return {r[0] / sum, r[1] / sum, r[2] / sum, r[3] / sum};
}

/// @brief Mean surface curvature (1/m, convex > 0) from two opposite neighbor samples
/// (normals + world positions). GLSL twin: inside swCurvature() in surface_layers.glsl.
inline float wearCurvature(fuhgl::math::Vec3 nA, fuhgl::math::Vec3 nB, fuhgl::math::Vec3 pA, fuhgl::math::Vec3 pB) {
    const fuhgl::math::Vec3 dn = nB - nA, dp = pB - pA;
    const float l2 = dp.x * dp.x + dp.y * dp.y + dp.z * dp.z;
    if (l2 <= 1e-12f) return 0.f;
    return (dn.x * dp.x + dn.y * dp.y + dn.z * dp.z) / l2;
}

/// @brief Wear masks of one pixel.
struct WearMasks {
    float edge = 0.f, grime = 0.f, moss = 0.f, dust = 0.f;
};

/// @brief Wear masks from curvature (1/m), occlusion (1 = open), N.y and a breakup noise in
/// [0, 1]. GLSL twin: swMasks() in surface_layers.glsl.
inline WearMasks surfaceWearMasks(float curvature, float ao, float ny, float noise, const SurfaceWearSettings& s) {
    using detail::sat;
    using detail::smooth;
    const float c = curvature * s.radius;
    WearMasks m;
    m.edge = sat(s.edge) * smooth(0.06f, 0.4f, c) * smooth(0.25f, 0.65f, noise + 0.15f);
    m.grime = sat(s.grime) * sat(smooth(0.06f, 0.4f, -c) + smooth(0.75f, 0.35f, ao) * 0.8f) *
              (0.6f + 0.4f * noise);
    m.moss = sat(s.moss) * smooth(0.55f, 0.9f, ny) * smooth(0.45f, 0.75f, noise);
    m.dust = sat(s.dust) * smooth(0.6f, 0.95f, ny) * (1.f - m.moss);
    return m;
}

/// @brief True when SurfaceWear applies to a material ID.
inline bool surfaceWearApplies(std::uint32_t materialId, std::uint32_t mask) {
    return materialId < 32u && ((mask >> materialId) & 1u) != 0u;
}

} // namespace fuhglgraphics::render
