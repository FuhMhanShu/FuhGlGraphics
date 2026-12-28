#pragma once

/// @file detail_materials.hpp
/// @brief Relief for models that only have vertex colours: neutral, tiling material textures (albedo,
/// parallax height, normal) that the vertex colour tints. All of them sit in one atlas, so a model with
/// wood, straw and stone is still one draw call. projectDetail() finds the material of every triangle by
/// its colour and writes the texture coordinates; the triangle count stays as it is.
///
/// UV convention of the atlas: u = tile coordinate + kDetailStride * material, v = tile coordinate, both may
/// run past 0..1. The G-buffer shader wraps them inside the cell (DeferredRenderer::detailAtlasMaterialId).

#include <fuhglgraphics/procedural/building_materials.hpp>

#include <fuhgl/render/mesh.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

enum class DetailMaterial {
    Plain = 0, ///< no relief
    Planks,    ///< sawn boards, nails
    Timber,    ///< one hewn beam: grain and drying cracks
    Bark,
    Thatch,    ///< layered straw roof
    Hay,
    Rock,      ///< broken stone
    Iron,      ///< forged, hammer marks
    Cloth,     ///< coarse weave
    Skin,
    Leaves,
    Soil,
    Masonry,   ///< rubble wall
    Glow,      ///< shines by itself in the vertex colour (DeferredRenderer::detailGlow), e.g. eyes
    Rags,      ///< worn, dirty clothes: fine weave, creases, stains, small tears
    Decay,     ///< dead skin: bruises, dark veins, open sores
    Leather,   ///< pebbled hide with shallow irregular creases
    Fur,       ///< directional short hairs
    Wool,      ///< small irregular wool tufts
    Feathers,  ///< overlapping feather tips and fine barbs
    Scales,    ///< overlapping reptile scales
    Horn,      ///< fine longitudinal ridges (horn, hoof, claw)
    Brass,     ///< fine hammered metal, tinted by the vertex colour
    Count
};
/// @brief "plain", "planks", ... ; nullptr for invalid values.
const char* detailMaterialName(DetailMaterial m);
/// @brief Real size of one tile in metres.
fuhgl::math::Vec2 detailTileMeters(DetailMaterial m);

inline constexpr int kDetailGrid = 5;           ///< cells per side of the atlas
inline constexpr float kDetailStride = 64.f;    ///< distance of two materials in u
inline constexpr float kDetailBrightness = .72f; ///< mean albedo of every cell: multiply the vertex colour by its inverse

/// @brief The atlas, `cell` pixels per material (a sixteenth of each cell on each side repeats the opposite edge).
MaterialTextureSet makeDetailAtlas(int cell = 256);

/// @brief Triangles whose colour comes closest to `color` (brightness counts little) get `material`.
struct DetailRule {
    fuhgl::math::Vec3 color;
    DetailMaterial material = DetailMaterial::Plain;
};
/// @brief Writes the atlas coordinates of all animation frames. With shared topology, coordinates
/// come from the first frame and stick to the surface. Independently generated frames use
/// their own projection; unlike shared topology, this may cause visible texture movement.
/// `size` > 1 enlarges the pattern.
/// Colours far from every rule stay plain. Vertices are split where two projections meet.
void projectDetail(std::vector<fuhgl::render::MeshData>& frames, const std::vector<DetailRule>& rules, float size = 1.f);

/// @brief Dirt track: u 0..1 across, v along (4 m per tile). Its colours are factors on the colour of the
/// ground around, divided by kTrackGain: give the mesh `ground colour * kTrackGain`.
MaterialTextureSet makeTrackTextures(int size = 512);
inline constexpr float kTrackGain = 2.2f;
/// @brief Mean albedo of makeCropRowTextures(): bright rows need more headroom.
inline constexpr float kRowBrightness = .6f;
/// @brief Rows of a field, neutral: four rows per tile in u, 2.4 m in v.
MaterialTextureSet makeCropRowTextures(int size = 256);
/// @brief Meadow from above, neutral: tufts, blades, bare specks. 3 m per tile; for terrain.
MaterialTextureSet makeTurfTextures(int size = 512);
/// @brief Beam, neutral: u along (1.6 m per tile), v 0..1 across with rounded edges. For flat beam faces.
MaterialTextureSet makeBeamTextures(int size = 256);

} // namespace fuhglgraphics::procedural
