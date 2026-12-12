#pragma once
// Footprint buildings: a building extruded from an arbitrary polygon outline (an OSM building
// footprint). Walls follow every edge of the outline; windows sit in rows per storey (none on
// party walls shared with a neighbor), with frames, sills, a plinth, string courses and a
// cornice; the roof is a pitched roof built from weighted edge offsets (party walls end in a
// vertical gable, every other edge slopes) or a flat roof with a parapet. Pure CPU, no GL;
// deterministic. Units are meters, local XZ around the origin, y = 0 is the reference ground.

#include <fuhglgraphics/procedural/house.hpp>

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief Removes repeated points, edges shorter than `minEdge` and nearly collinear vertices
/// (turn below about 6 degrees) and returns the outline counter-clockwise (positive signed area
/// x*z' - x'*z). Fewer than 3 points left = empty result.
std::vector<fuhgl::math::Vec2> cleanFootprint(const std::vector<fuhgl::math::Vec2>& ring, float minEdge = 0.3f);

/// @brief Signed area (x*z' - x'*z convention, positive = counter-clockwise).
float footprintSignedArea(const std::vector<fuhgl::math::Vec2>& ring);

/// @brief Offsets every edge of a CCW polygon by its own distance (positive = inward) and
/// returns the intersections of neighboring offset lines. `ok` is false when the result is no
/// longer a simple polygon with the original edge directions (the offset was too large).
std::vector<fuhgl::math::Vec2> offsetFootprint(const std::vector<fuhgl::math::Vec2>& ring,
                                               const std::vector<float>& inward, bool* ok = nullptr);

struct FootprintBuildingParams {
    std::vector<fuhgl::math::Vec2> ring; ///< outline in meters (cleanFootprint() is applied)
    /// Optional, aligned with the CLEANED ring's edges (edge i = ring[i] -> ring[i+1]):
    /// 1 = party wall (touches a neighbor): no windows, no roof slope (vertical gable).
    std::vector<char> partyWall;
    float groundMin = 0.f;        ///< lowest terrain under the outline (plinth reaches below)
    float groundMax = 0.f;        ///< highest terrain under the outline (ground floor level)
    int floors = 2;
    float floorHeight = 3.1f;
    RoofType roof = RoofType::Hipped; ///< Hipped (weighted-offset pitched roof) or Flat
    float roofPitchDeg = 40.f;
    FacadeMaterial facade = FacadeMaterial::Plaster;
    RoofMaterial roofMaterial = RoofMaterial::ClayTiles;
    fuhgl::math::Vec3 wallTint{0.9f, 0.86f, 0.78f};  ///< multiplies the facade texture
    fuhgl::math::Vec3 roofTint{1.f, 1.f, 1.f};
    fuhgl::math::Vec3 trimColor{0.93f, 0.92f, 0.88f}; ///< window frames, cornice, string courses
    fuhgl::math::Vec2 frontDir{0.f, 0.f}; ///< direction to the street (door side); zero = none
    bool shopFront = false;       ///< large ground-floor shop windows on the street side
    bool windows = true;          ///< false: plain walls (sheds, garages)
    std::uint32_t seed = 0;
};

/// @brief Mesh parts like HouseMesh: walls and roof carry metric planar UVs (facadeTileMeters /
/// roofTileMeters) and tint colors; details are plain vertex colors; glass is the window panes.
struct FootprintBuildingMesh {
    fuhgl::render::MeshData walls;
    fuhgl::render::MeshData roof;
    fuhgl::render::MeshData details;
    fuhgl::render::MeshData glass;
    float eaveHeight = 0.f;  ///< top of the walls (local y)
    float ridgeHeight = 0.f; ///< highest point of the roof (local y)
    int windowCount = 0;
    bool pitched = false;    ///< false: flat roof (requested, or the pitched roof did not fit)
};

FootprintBuildingMesh buildFootprintBuilding(const FootprintBuildingParams& p);

} // namespace fuhglgraphics::procedural
