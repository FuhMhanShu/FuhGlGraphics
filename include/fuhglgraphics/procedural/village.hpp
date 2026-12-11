#pragma once

/// @file village.hpp
/// @brief PA-3f: a grown village. Instead of a planned grid the village grows
/// from a founding square with a well: main roads wind out of the square over
/// the rolling meadow (a noise heading that prefers the gentler slope), side
/// lanes branch off, and houses (HouseGenerator, Village style, the era's rules)
/// settle along the roads in the order of their age, oldest at the square. The
/// terrain is leveled under every house, the square and the roads. Old houses
/// are weathered (moss on the roofs, damp plinths) and carry ivy (overgrowth);
/// the outskirts get trees, paddock fences and grass, the square and the doors
/// get period props and lights. CPU only, deterministic per seed.
///
/// Conventions: meters, Y up, the square's center at x = z = 0. Houses are
/// returned in house space (HouseGenerator: base at y = 0, door toward +z) with
/// their world pose; everything else is world space and vertex-colored.

#include "dungeon_level.hpp"
#include "house.hpp"
#include "overgrowth.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

inline constexpr unsigned kVillageGeneratorVersion = 1;

struct VillageParams {
    unsigned seed = 3;
    Era era = Era::Medieval;     ///< house rules, road surface, props
    int houses = 14;             ///< 3..48 (fewer when the roads run out of room)
    float radius = 34;           ///< 16..90 m, extent of the built area
    float terrainMargin = 22;    ///< 0 or 6..80 m of meadow around it (0 = no terrain)
    float hilliness = .4f;       ///< 0..1
    float wealth = .5f;          ///< 0..1 (house ornaments vs patches)
    float age = .6f;             ///< 0..1 how old the founding houses look (weathering, ivy)
    float trees = .5f;           ///< 0..1
    float fences = .6f;          ///< 0..1 paddocks on the outskirts
    float props = 1;             ///< 0..1 props at the square and the doors
    float season = 0;            ///< 0 summer .. 1 autumn (grass and leaves)
    bool interiors = false;      ///< HouseGenerator floorplans (much heavier)
    bool paintHouses = true;     ///< multiply facade / roof / timber base colors into the house vertex colors
                                 ///< (false: keep the light tint for the app's facade and roof texture sets)
};

struct VillageRoad {
    std::vector<fuhgl::math::Vec3> path; ///< center line on the terrain, from the square outward
    float width = 3;
    int parent = -1;                     ///< road this lane branches from (-1 = main road)
};

struct VillageHouse {
    fuhgl::math::Vec3 position{};        ///< base center on the leveled terrain
    float yaw = 0;                       ///< about +Y; house +z (door) turns toward the road
    float age = 0;                       ///< 0 newest .. 1 founding house (before VillageParams::age)
    int road = -1;                       ///< road it faces (-1 = the square)
    HouseGenerator::Params params;
    HouseMesh mesh;                      ///< house space, already weathered
};

struct Village {
    std::vector<VillageRoad> roads;
    std::vector<VillageHouse> houses;
    std::vector<DungeonPropPlacement> props;
    std::vector<DungeonLevelLight> lights;
    fuhgl::render::MeshData terrain;     ///< meadow, leveled under houses, square and roads
    fuhgl::render::MeshData roadSurface; ///< road ribbons (dirt with ruts / paving / asphalt by era)
    fuhgl::render::MeshData square;      ///< paved square
    fuhgl::render::MeshData well;        ///< stone well with a little roof
    fuhgl::render::MeshData fences;      ///< paddock posts and rails
    fuhgl::render::MeshData ground;      ///< grass tufts
    fuhgl::render::MeshData treeBark, treeLeaves;
    OvergrowthMesh ivy;                  ///< ivy on the old houses (world space)
    fuhgl::math::Vec3 squareCenter{};
    float squareRadius = 0;
    std::vector<AssetSocket> sockets;    ///< square, well, house/<i>/door, road/<i>/end
    AssetBounds bounds;                  ///< everything (houses in world space)
    std::uint64_t contentHash = 0;
};

/// False (and `error`) for invalid parameters.
bool generateVillage(const VillageParams& params, Village& out, std::string* error = nullptr);

/// World transform of a village house (translate * rotate about +Y).
fuhgl::math::Mat4 villageHouseTransform(const VillageHouse& house);

} // namespace fuhglgraphics::procedural
