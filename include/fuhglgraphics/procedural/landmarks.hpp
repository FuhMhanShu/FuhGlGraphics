#pragma once

/// @file landmarks.hpp
/// @brief World-era landmarks (world generator scenarios, era.hpp): the medieval church
/// (nave + choir + bell tower with spire), the antique temple (stepped podium, peripteral
/// colonnade, entablature, low pediment roof) and the city wall around a WFC city plate
/// (medieval: crenellated curtain wall with towers and gate towers; antique: plain Roman
/// wall with square towers). Pure CPU, deterministic per seed, standard 11-float vertex
/// layout with vertex colors (no textures needed), local space with the base at y = 0.

#include "era.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <vector>

namespace fuhglgraphics::procedural {

/// @brief A landmark split into material parts (like HouseMesh): masonry, roof, details.
struct LandmarkMesh {
    fuhgl::render::MeshData walls;   ///< masonry / marble body (stone)
    fuhgl::render::MeshData roof;    ///< roof covering (slate / clay tiles)
    fuhgl::render::MeshData details; ///< columns, doors, windows, crosses, trim
    float height = 0.f;              ///< highest point above the base (spire tip / pediment ridge)
};

/// @brief Medieval church on a lot of `lotSize` x `lotSize` (local +z = front / portal).
LandmarkMesh makeChurch(float lotSize, unsigned seed);
/// @brief Antique temple on a lot of `lotSize` x `lotSize` (local +z = front / pronaos).
LandmarkMesh makeTemple(float lotSize, unsigned seed);

/// @brief Era landmark of a city (church for Medieval, temple for Antique; empty for Modern).
LandmarkMesh makeEraLandmark(Era era, float lotSize, unsigned seed);

/// @brief City wall around a square city plate (city-local, plate top at y = 0): curtain
/// wall at `halfExtent` on all four sides, towers at the corners and about every
/// `towerSpacing` world units, gaps + flanking gate towers at the border cells listed in
/// `gateCells` (index x + grid*z of a grid x grid layout with `cellSize`). Medieval: merlons
/// on the wall walk and the towers; Antique: plain parapet. Empty for Era::Modern.
fuhgl::render::MeshData makeCityWall(Era era, float halfExtent, int grid, float cellSize,
                                     const std::vector<int>& gateCells, unsigned seed,
                                     float towerSpacing = 24.f);

/// @brief Cylinder (n-gon prism) along +y from y0 to y1 with radius r at (x, z), smooth
/// normals — used for columns; exposed for tests.
void appendCylinder(fuhgl::render::MeshData& md, float x, float z, float y0, float y1, float r, int sides,
                    const fuhgl::math::Vec3& color);

} // namespace fuhglgraphics::procedural
