#pragma once

/// @file terrain_palette.hpp
/// @brief Natural ground colour of a generated world: the splatmap weights (R grass, G rock, B sand,
/// A snow) turned into an albedo. Grass is coloured by a soft Whittaker blend over the climate maps
/// (desert, grassland, forest, jungle, taiga, tundra), rock gets sediment strata by height, ponds
/// are dark wet mud; the world era (Medieval: warm farmland, Antique: dry Mediterranean) tints the grass. Pure CPU and deterministic; a vertex-colour terrain (MCP `procedural_worldgen`,
/// the editor) uses it so the ground looks like ground and not like raw splat weights.

#include <fuhgl/math.hpp>

namespace fuhglgraphics::procedural {

struct GeneratedWorld;

/// @brief Albedo (linear 0..1) of the terrain grid cell (`i`, `j`) with a slight per-cell variation.
/// Without a splatmap a height ramp is returned (dark low ground, pale high ground).
fuhgl::math::Vec3 terrainAlbedoAt(const GeneratedWorld& w, int i, int j);

} // namespace fuhglgraphics::procedural
