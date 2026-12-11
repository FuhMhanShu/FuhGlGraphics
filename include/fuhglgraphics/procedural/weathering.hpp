#pragma once

/// @file weathering.hpp
/// @brief PA-3a: weathering as a separate pass over any vertex-colored mesh.
/// Age wears convex edges (chipped stone, worn wood, bare metal), collects grime
/// in crevices and at the foot of walls, lets moss and lichen grow on sheltered
/// upward faces, draws damp streaks down vertical faces, rusts metal, bleaches
/// wood silver-grey and blackens surfaces above fire sources with soot.
///
/// By default only vertex colors change: positions, normals, UVs and indices stay
/// as they are, so a weathered mesh keeps its topology, LODs and colliders. With
/// `refine` > 0 large triangles are split first (same shape, more vertices), so
/// the patterns also show on big flat faces. The pass is deterministic (seeded,
/// no global state) and CPU-only.
///
/// Curvature is measured on the welded surface (vertices within 1 mm count as
/// one), so flat-shaded props with split hard edges are weathered at their
/// edges as well.

#include "prop_asset.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <vector>

namespace fuhglgraphics::procedural {

/// What the surface is made of; selects the aging rules.
enum class WeatherSurface { Generic = 0, Stone, Wood, Metal, Plaster };
inline constexpr int kWeatherSurfaceCount = 5;
const char* weatherSurfaceName(WeatherSurface surface);
/// Maps prop materials to weathering rules (Iron/Steel/Bronze -> Metal, ...).
WeatherSurface weatherSurfaceOf(PropMaterial material);

/// A fire, torch or brazier that soots the surfaces above it.
struct SootSource {
    fuhgl::math::Vec3 position{};
    float radius = 1.5f;              ///< reach of the soot plume (meters)
};

struct WeatheringParams {
    unsigned seed = 1;
    float age = .6f;                  ///< 0..1 overall strength (0 = no change)
    float edgeWear = .7f;             ///< 0..1 chipped / worn convex edges
    float grime = .6f;                ///< 0..1 dirt in crevices, at the base and on undersides
    float moss = .5f;                 ///< 0..1 moss and lichen on sheltered upward faces
    float damp = .4f;                 ///< 0..1 dark streaks running down vertical faces
    float rust = .7f;                 ///< 0..1 rust on Metal surfaces
    float groundY = 0;                ///< world height of the ground (splash dirt, rising damp)
    float refine = 0;                 ///< 0 = keep topology; else split triangles to this max edge length (m, >= .02)
    fuhgl::math::Vec3 mossTint{.26f, .36f, .14f};
    std::vector<SootSource> soot;     ///< world space
};

/// Counts of vertices that received each effect (diagnostics, tests).
struct WeatheringStats {
    std::size_t vertices = 0, worn = 0, grimy = 0, mossy = 0, damp = 0, rusty = 0, sooty = 0;
};

/// Weathers `mesh` in place. `toWorld` places the mesh in the world (ground,
/// soot sources and noise are evaluated in world space, so neighboring pieces
/// age consistently). Returns false for invalid parameters (nothing changed).
bool weatherMesh(fuhgl::render::MeshData& mesh, const WeatheringParams& params,
                 WeatherSurface surface = WeatherSurface::Generic,
                 const fuhgl::math::Mat4& toWorld = fuhgl::math::Mat4{}, WeatheringStats* stats = nullptr);

/// Weathers every part, LOD and material slot of a prop (rules per slot
/// material). `placement` is the prop's world transform. Emissive slots
/// (flames, lamps) and glass stay clean. Updates the content hash.
bool weatherProp(PropAsset& prop, const WeatheringParams& params,
                 const fuhgl::math::Mat4& placement = fuhgl::math::Mat4{}, WeatheringStats* stats = nullptr);

}  // namespace fuhglgraphics::procedural
