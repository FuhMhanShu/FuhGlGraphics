#pragma once

/// @file building_materials.hpp
/// @brief Procedural, seamlessly tiling texture sets for the house materials — albedo + height
/// (1 = surface, 0 = deepest, the POM convention of render/parallax.hpp) + tangent-space
/// normal map, generated on the CPU (no GL). One set per FacadeMaterial (running-bond brick,
/// rough plaster, ashlar stone, horizontal wooden boards with grain, adobe/clay plaster,
/// formwork concrete panels) and per RoofMaterial (clay pantiles, slate, wood shingles,
/// thatch, standing-seam metal, gravel membrane). Every set covers `tileMeters` of real
/// surface, matching the metric UVs the HouseGenerator writes (facadeTileMeters /
/// roofTileMeters), so a brick is 25 x 7.5 cm on every wall and the parallax relief is
/// continuous across wall pieces. Upload the three RGBA8 arrays as textures and attach them
/// as albedoTexture / normalMap / heightMap (+ parallaxScale) of the walls / roof entry.

#include "house.hpp"

#include <fuhgl/math.hpp>

#include <vector>

namespace fuhglgraphics::procedural {

/// @brief One tiling material texture set (RGBA8, size x size, row-major, y down = v up the
/// wall). `parallaxScale` is the recommended POM depth in uv units.
struct MaterialTextureSet {
    int size = 0;
    fuhgl::math::Vec2 tileMeters{1.f, 1.f};
    float parallaxScale = 0.03f;
    float roughness = 0.85f;
    std::vector<unsigned char> albedo;  ///< RGBA8: base color (the mesh vertex color tints it)
    std::vector<unsigned char> height;  ///< RGBA8 gray: 1 = surface, 0 = deepest groove
    std::vector<unsigned char> normal;  ///< RGBA8 tangent-space normal (+z out) from the height
};

/// @brief Texture set of a facade material (size = texels per side, power of two recommended).
MaterialTextureSet makeFacadeTextures(FacadeMaterial m, int size = 256);

/// @brief Texture set of a roof covering.
MaterialTextureSet makeRoofTextures(RoofMaterial m, int size = 256);

/// @brief Mean albedo (linear 0..1) of a facade / roof texture set. A viewer without textures
/// (editor, MCP) multiplies it into the mesh vertex colours, so brick looks red, slate grey and
/// thatch yellow instead of every house being white. Computed once per material (cached).
fuhgl::math::Vec3 facadeAverageColor(FacadeMaterial m);
fuhgl::math::Vec3 roofAverageColor(RoofMaterial m);

} // namespace fuhglgraphics::procedural
