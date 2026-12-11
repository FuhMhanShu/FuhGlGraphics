#pragma once

/// @file cave_level.hpp
/// @brief PA-1c: natural cave levels. Chambers on different floor levels, joined
/// by winding ramp tunnels, are carved from one signed distance field (smooth
/// unions, 3D noise, terraces, floor hollows, grown rock pillars) and meshed with
/// marching cubes, so the rock looks grown rather than built. On top: wet, slick
/// floors, puddles in the hollows (pools in pool chambers), glossy boulders and
/// pebbles, stalagmites (stalactites with a closed ceiling), period light props
/// and a few containers. CPU only, no GL, no engine/ECS types.
///
/// Conventions: meters, Y up. All meshes are world-space, indexed and
/// vertex-colored (strata, damp streaks, moss, wet darkening and crevice
/// occlusion are baked into the colors). Suggested PBR values per mesh are in
/// CaveLevel::materials. Props are placements (see dungeon_level.hpp).

#include "dungeon_level.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

inline constexpr unsigned kCaveLevelGeneratorVersion = 1;

/// Stable order; append only.
enum class CaveChamberType { Entrance = 0, Exit, Grotto, Hall, Pool };
inline constexpr int kCaveChamberTypeCount = 5;
/// "entrance", "exit", "grotto", "hall", "pool".
const char* caveChamberTypeName(CaveChamberType type);

struct CaveLevelParams {
    unsigned seed = 7;
    Era era = Era::Medieval;           ///< period of the light props and containers
    int chamberCount = 8;              ///< 2..32
    int loops = 2;                     ///< 0..16 extra tunnels between near chambers
    float spacing = 17.f;              ///< 10..40, typical distance between chamber centers
    float minRadius = 4.f;             ///< 2.5..12, chamber half size range
    float maxRadius = 7.5f;            ///< minRadius..14
    float heightVariation = 2.5f;      ///< 0..6, max floor step between connected chambers
    float terraceChance = .6f;         ///< 0..1, chambers with a raised ledge
    float wetness = .6f;               ///< 0..1, puddle density and dampness
    float stoneDensity = 1.f;          ///< 0..2, boulders and pebbles
    bool formations = true;            ///< stalagmites, rock pillars (stalactites with a ceiling)
    bool furnish = true;               ///< period light props and containers
    float cutawayHeight = 2.8f;        ///< 0 = closed ceiling, else 2..10 m above the floor (open view)
    float voxelSize = .3f;             ///< .15..1, marching cubes resolution
    float shellThickness = 1.8f;       ///< .8..4, rock thickness around the voids
};

struct CaveChamber {
    unsigned id = 0;
    CaveChamberType type = CaveChamberType::Grotto;
    fuhgl::math::Vec3 center{};        ///< on the floor surface at the chamber center
    float radius = 0;                  ///< nominal half size (the outline is irregular)
    float floorHeight = 0;             ///< base floor level (before bumps, ledge and hollows)
    int depth = 0;                     ///< tunnels from the entrance
    std::vector<unsigned> tunnels;
};

struct CaveTunnel {
    unsigned id = 0, chamberA = 0, chamberB = 0;
    std::vector<fuhgl::math::Vec3> path; ///< floor-level polyline from A's center to B's center
    float width = 0;                   ///< nominal clear width
    float grade = 0;                   ///< max ramp slope (rise / run) between the chambers
};

struct CavePuddle {
    fuhgl::math::Vec3 center{};        ///< water surface center
    float radius = 0;                  ///< hollow radius (the visible shore is irregular)
    float depth = 0;                   ///< water depth at the center
    unsigned chamber = 0;
};

struct CaveMaterial {
    std::string name;                  ///< "rock", "wet_floor", "slick_stone", "formation", "water"
    float metallic = 0, roughness = .9f;
};

struct CaveLevel {
    std::vector<CaveChamber> chambers;
    std::vector<CaveTunnel> tunnels;
    std::vector<CavePuddle> puddles;
    std::vector<DungeonPropPlacement> props;
    std::vector<DungeonLevelLight> lights;
    unsigned entrance = 0, exit = 0;
    fuhgl::render::MeshData rock;      ///< walls, ceilings, outer shell and cut tops
    fuhgl::render::MeshData floor;     ///< walkable (upward) cave surfaces, wet
    fuhgl::render::MeshData stones;    ///< boulders and pebbles, slick
    fuhgl::render::MeshData formations;///< stalagmites / stalactites
    fuhgl::render::MeshData water;     ///< puddle and pool surfaces
    std::vector<CaveMaterial> materials; ///< same order as the five meshes above
    std::vector<AssetSocket> sockets;  ///< entrance, exit, chamber/<id>/center, chamber/<id>/spawn_<n>, tunnel/<id>
    AssetBounds bounds;                ///< all cave meshes
    std::uint64_t topologyHash = 0;    ///< version + chamber graph + floor levels
    std::uint64_t contentHash = 0;     ///< topology + meshes + placements
};

/// Generates a cave. Invalid parameters (or a volume above 16M voxels) return
/// false and leave `out` untouched. Deterministic for equal parameters.
bool generateCaveLevel(const CaveLevelParams& params, CaveLevel& out, std::string* error = nullptr);

} // namespace fuhglgraphics::procedural
