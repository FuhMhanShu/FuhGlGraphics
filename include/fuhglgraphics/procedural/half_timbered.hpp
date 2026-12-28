#pragma once

/// @file half_timbered.hpp
/// @brief Crooked half-timbered (Fachwerk) houses on real plots: medievalPlots() cuts any building
/// outline into narrow town houses, buildHalfTimberedHouse() builds one of them with a steep
/// gable roof, jettied storeys and real beams. One smooth warp bends walls, beams, windows and
/// roof together, so nothing comes apart and no wall is quite straight. Used for OSM buildings
/// of medieval worlds. Pure CPU, no GL, deterministic per seed. Units are meters.
/// Cost: about 1500 to 4000 triangles per house.

#include <fuhglgraphics/procedural/house.hpp>

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief Ground of one house: a rectangle. The house-local z axis (ridge direction) is
/// (-axis.y, axis.x) in XZ, the x axis (gable width) is `axis`.
struct MedievalPlot {
    fuhgl::math::Vec2 center{0.f, 0.f};
    fuhgl::math::Vec2 axis{1.f, 0.f}; ///< unit vector along the gable
    float width = 7.f;                ///< along `axis`
    float depth = 10.f;               ///< along the ridge
    bool contains(const fuhgl::math::Vec2& p, float margin = 0.f) const;
};

/// @brief Cuts a building outline (any winding, meters) into house plots: rectangular wings first,
/// then houses of about 7 to 11 m side by side. Deep blocks keep an open courtyard.
std::vector<MedievalPlot> medievalPlots(const std::vector<fuhgl::math::Vec2>& ring, std::uint32_t seed);

struct HalfTimberedParams {
    float width = 7.f, depth = 10.f; ///< ground floor; gables at +z and -z
    int floors = 2;
    float floorHeight = 2.7f;
    float groundMin = 0.f, groundMax = 0.f; ///< terrain under the house, see FootprintBuildingParams
    float roofPitchDeg = 52.f;
    float jetty = 0.3f;              ///< each upper storey sticks out this far on free sides
    float crooked = 1.f;             ///< 0 = straight, 1 = visibly leaning and bowed, up to 2
    bool party[4] = {false, false, false, false}; ///< +x, -x, +z, -z touch a neighbor: plain wall
    int doorSide = 2;                ///< index as in `party`, -1 = none
    bool stoneGround = false;        ///< ground floor in masonry instead of timber
    int stoneFloors = 0;             ///< this many storeys in masonry; `floors` or more = a stone house with a timber gable
    int boardsFrom = 1000;           ///< storeys from this one on and the gables are clad with boards; `floors` = only the gables
    fuhgl::math::Vec3 boardTint{0.62f, 0.50f, 0.40f};
    float halfHip = 0.f;             ///< 0..0.6: this share of the gable's height is cut off by a small sloping roof
    bool barn = false;               ///< plain boarded shed: no windows, no chimney
    fuhgl::math::Vec3 wallTint{0.95f, 0.92f, 0.84f};
    fuhgl::math::Vec3 timberColor{0.23f, 0.14f, 0.085f};
    fuhgl::math::Vec3 roofTint{1.f, 1.f, 1.f};
    RoofMaterial roofMaterial = RoofMaterial::ClayTiles;
    std::uint32_t seed = 0;
    /// Beams are single faces with UVs for makeBeamTextures(): a normal map rounds their edges, about half of
    /// the triangles remains. false = boxes, for renderers without normal maps.
    bool flatBeams = false;
};

/// @brief Parts by material. Walls, stone and roof carry metric UVs and a tint, details plain colors.
struct HalfTimberedMesh {
    fuhgl::render::MeshData walls;   ///< plaster (FacadeMaterial::Plaster), boards for a barn (Wood)
    fuhgl::render::MeshData boards;  ///< cladding (FacadeMaterial::Wood), see HalfTimberedParams::boardsFrom
    fuhgl::render::MeshData stone;   ///< plinth, masonry ground floor, chimney (FacadeMaterial::Stone)
    fuhgl::render::MeshData roof;
    fuhgl::render::MeshData details; ///< beams, window frames, doors, shutters, flower boxes
    fuhgl::render::MeshData glass;
    float eaveHeight = 0.f, ridgeHeight = 0.f;
    int windowCount = 0;
};

HalfTimberedMesh buildHalfTimberedHouse(const HalfTimberedParams& p);

} // namespace fuhglgraphics::procedural
