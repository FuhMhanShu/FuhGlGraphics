#pragma once

/// @file scan_asset.hpp
/// @brief P8 photogrammetry-style assets: the "scan -> game asset" pipeline on the CPU.
///
/// Real photogrammetry gives a dense, noisy high-poly mesh with the light of the capture day
/// baked into its colours. A game needs a light low-poly mesh, baked maps and LODs, and an
/// albedo with that lighting removed. This module runs the same pipeline on a procedural
/// "scan" (a rock, so no external data is needed):
///
///  1. **High poly** - a subdivided icosahedron displaced by a radial field R(d) (ellipsoid,
///     fbm, planar fracture cuts, thin cracks, strata, flattened base). The field is star-shaped around the origin.
///  2. **Retopology / LODs** - QEM simplification (fuhgl::render::simplifyMesh) to the low-poly
///     budget, then further LOD levels, each made from the high poly (the error never adds up).
///  3. **UV unwrap** - two octahedral charts (upper / lower hemisphere in the diamond, the
///     triangles crossing the equator fold continuously into the corners) side by side in a
///     2:1 atlas. The mapping depends only on the vertex direction, so every LOD shares the
///     same textures.
///  4. **Bake** - per atlas texel: the low-poly point is projected radially onto the high poly
///     (a radial cage). The bake writes a tangent-space normal map in the shader's frame
///     (gbuffer.frag: T/B from the UV derivatives, N interpolated), ambient occlusion (ray
///     march against the field and the ground plane), albedo and roughness. The texels around
///     the charts are dilated (gutter) so mips do not bleed.
///  5. **Capture + de-lighting** - the "photographed" colour is the albedo times overcast
///     capture light (sky * AO + a soft key light). delightAlbedo() removes it again: divide
///     by AO^k, then by the low-frequency luminance ratio (like de-lighting tools do).
///
/// Everything is deterministic for a seed and needs no GL context. Upload with
/// render/scan_material.hpp.

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief 8-bit image (row 0 = v 0, i.e. the GL upload order).
struct ScanImage {
    int width = 0, height = 0, channels = 4;
    std::vector<std::uint8_t> pixels;

    void resize(int w, int h, int c) {
        width = w;
        height = h;
        channels = c;
        pixels.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * static_cast<std::size_t>(c), 0);
    }
    bool empty() const { return pixels.empty(); }
    std::uint8_t* at(int x, int y) {
        return pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) *
                                   static_cast<std::size_t>(channels);
    }
    const std::uint8_t* at(int x, int y) const {
        return pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) *
                                   static_cast<std::size_t>(channels);
    }
};

/// @brief Shape and bake settings of makeScanRock().
struct ScanRockParams {
    std::uint32_t seed = 1;
    float radius = 0.6f;                         ///< mean radius in metres
    fuhgl::math::Vec3 scale{1.35f, 0.8f, 1.0f};  ///< ellipsoid stretch per axis
    float roughness = 0.12f;                     ///< fbm displacement amplitude (fraction of radius)
    int fractures = 7;                           ///< planar fracture cuts (angular facets)
    float cracks = 0.015f;                        ///< ridged crack depth (fraction of radius)
    float strata = 0.006f;                       ///< horizontal layer terraces (fraction of radius)
    float flatBase = 0.55f;                      ///< base cut at -flatBase * radius (rock rests on it)
    int highSubdivisions = 6;                    ///< icosahedron subdivisions of the "scan" (6 = 81920 tris)
    std::size_t lowTriangles = 1500;             ///< LOD0 budget
    int lodLevels = 4;                           ///< LOD0 + further levels
    float lodRatio = 0.4f;                       ///< triangle ratio per LOD level
    int textureHeight = 512;                     ///< atlas is 2h x h
    int aoRays = 12;                             ///< AO rays per texel
    fuhgl::math::Vec3 stoneColor{0.20f, 0.19f, 0.17f}; ///< linear base albedo
    fuhgl::math::Vec3 lichenColor{0.26f, 0.28f, 0.12f};
    float lichen = 0.45f;                        ///< lichen coverage on upward faces 0..1
    float captureKey = 0.45f;                    ///< strength of the soft key light in the capture
    bool delight = true;                         ///< false: keep the captured colours (scan look)
};

/// @brief Result of the pipeline. All images are 2h x h; albedo/captured are sRGB encoded,
/// normal is tangent space (RGB, 0.5 = flat), orm is R = AO, G = roughness, B = metallic
/// (the glTF occlusion-roughness-metallic packing).
struct ScanAsset {
    fuhgl::render::MeshData high;               ///< dense "scan" mesh (no UVs needed)
    std::vector<fuhgl::render::MeshData> lods;  ///< lods[0] = low poly; all share the textures
    ScanImage albedo, captured, normal, orm;
    float meanRoughness = 0.8f;                 ///< scalar fallback when Effect::ScanMaterials is off
    float meanAo = 1.f;
    float captureError = 0.f;                   ///< mean |captured - truth| (linear) before de-lighting
    float delitError = 0.f;                     ///< ... and after
};

/// @brief Radius of the rock surface along unit direction d (the high-poly field).
float scanRockRadius(const ScanRockParams& p, const fuhgl::math::Vec3& d);

/// @brief Atlas UV of a direction in chart 0 (upper, y >= 0) or 1 (lower): octahedral map of
/// the chart's hemisphere into the diamond, chart c in u in [c/2, (c+1)/2]. Directions past
/// the equator fold continuously into the chart's corners.
fuhgl::math::Vec2 scanChartUv(const fuhgl::math::Vec3& dir, int chart);

/// @brief Splits a mesh into the two charts (per triangle, by centroid height), duplicates
/// the seam vertices and writes atlas UVs + smooth normals. Output is indexed.
fuhgl::render::MeshData scanUnwrap(const fuhgl::render::MeshData& in);

/// @brief Options of delightAlbedo().
struct DelightOptions {
    float aoStrength = 1.f;   ///< exponent on the AO divide
    float lowFrequency = 0.75f; ///< 0..1 how much of the large-scale luminance ratio to remove
    int blurRadius = 24;      ///< texels, box blur (x3) of the luminance
};

/// @brief Removes capture lighting from `captured` (sRGB RGBA8) using the AO in `orm`.R and
/// the low-frequency luminance; `mask` marks the texels inside the charts (others are copied).
ScanImage delightAlbedo(const ScanImage& captured, const ScanImage& orm, const std::vector<std::uint8_t>& mask,
                        const DelightOptions& opt = {});

/// @brief Fills the empty texels (mask 0) next to filled ones, `passes` rings deep.
void dilateImage(ScanImage& img, std::vector<std::uint8_t>& mask, int passes);

/// @brief Tileable detail normal map (RGB, tangent space) for close-range micro detail.
ScanImage makeDetailNormal(int size, std::uint32_t seed, float strength = 1.f);
/// @brief Tileable detail albedo (grey around 128 = neutral overlay).
ScanImage makeDetailAlbedo(int size, std::uint32_t seed, float contrast = 0.35f);

/// @brief The whole pipeline (see the file comment).
ScanAsset makeScanRock(const ScanRockParams& params = {});

/// @brief Triangle count helper (indexed or not).
std::size_t scanTriangleCount(const fuhgl::render::MeshData& m);

} // namespace fuhglgraphics::procedural
