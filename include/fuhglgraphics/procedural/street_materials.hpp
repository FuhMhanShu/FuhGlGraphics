#pragma once

/// @file street_materials.hpp
/// @brief Procedural, seamlessly tiling texture sets for streets, sidewalks and paths: albedo +
/// height (1 = surface, 0 = deepest, the POM convention of render/parallax.hpp) + tangent-space
/// normal map, generated on the CPU (no GL). The same MaterialTextureSet as the building
/// materials (building_materials.hpp), so the upload path is shared: attach the three RGBA8
/// images as albedoTexture / normalMap / heightMap (+ parallaxScale) of a MeshEntry whose UVs
/// are metric (u, v in meters divided by streetTileMeters()).
///
/// Surfaces: worn asphalt (aggregate grain, cracks, tar-sealed joints, repair patches), granite
/// setts laid in segmental arcs (Kopfsteinpflaster), 30 x 30 cm concrete sidewalk slabs
/// (Gehwegplatten) with weeds in the joints, rectangular concrete block pavers in a running
/// bond (Rechteckpflaster), loose gravel (Splitt / Kies) and a granite curb face.

#include "building_materials.hpp"

namespace fuhglgraphics::procedural {

/// @brief Street / path surface. Stable order (serializable); append new kinds at the end.
enum class StreetSurface {
    Asphalt = 0,    ///< worn asphalt: aggregate, cracks, sealed joints, patches
    Cobblestone,    ///< granite setts (~10 cm) in segmental arcs
    ConcreteSlabs,  ///< 30 x 30 cm sidewalk slabs, chamfered joints, moss in the joints
    BlockPavers,    ///< 20 x 10 cm concrete block pavers, running bond
    Gravel,         ///< loose rounded gravel / chippings
    GraniteCurb,    ///< granite curb stone, 1 m blocks (u along the curb)
    Fieldstones,    ///< medieval paving: pale, hand-cut stones of 25 to 60 cm in wavy courses, wide joints
    OldFieldstones, ///< the same after centuries: every stone sunk and tilted its own way, chipped, deep joints; strong relief
    TroddenEarth,   ///< a dirt road: clods, hoof prints, half-buried pebbles; strong relief
    Count
};

/// @brief Stable name ("asphalt", "cobblestone", ...); nullptr for invalid values.
const char* streetSurfaceName(StreetSurface s);
/// @brief Real surface covered by one texture tile (u, v in meters).
fuhgl::math::Vec2 streetTileMeters(StreetSurface s);
/// @brief Texture set of a street surface (size = texels per side, power of two recommended).
/// Deterministic for equal arguments; `seed` varies the wear pattern only.
MaterialTextureSet makeStreetTextures(StreetSurface s, int size = 256, unsigned seed = 1u);

} // namespace fuhglgraphics::procedural
