#pragma once

/// @file dungeon_level.hpp
/// @brief PA-1b: furnished, period-styled dungeon levels. A seeded room graph of
/// rooms spanning 1x1, 2x1 and 2x2 grid cells (with typed roles), corridors,
/// era-specific architecture (tiled floors, masonry/plaster/concrete walls,
/// pilasters, door frames, column halls, stairs) and placements of the standalone
/// period props (doors in the walls, furniture, containers, tools, lights) from
/// medieval_props.hpp and period_props.hpp. CPU only, no GL, no engine/ECS types.
/// Version 2 adds the room roles chapel, prison (cells with bar partitions) and
/// kitchen, mixed in through DungeonLevelParams::roomMix (default: none, so a
/// level without a mix is the same as in version 1).
/// The classic single-room-size generator generateDungeon() is unchanged.
///
/// Conventions: meters, Y up, floor top at y = 0. Meshes are world-space,
/// indexed and vertex-colored. Props are returned as placements (asset id,
/// generator parameters and pose) so a consumer can instance them; use
/// generatePlacedProp() to build one.

#include "prop_asset.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

inline constexpr unsigned kDungeonLevelGeneratorVersion = 2;

/// Role of a room in the level graph. Stable order; append only.
enum class DungeonRoomType { Entrance = 0, Exit, Hall, Chamber, Storage, Vault, Workshop, Chapel, Prison, Kitchen,
                             Refectory, Armory, Library, Crypt };
inline constexpr int kDungeonRoomTypeCount = 14;
/// "entrance", "exit", "hall", "chamber", "storage", "vault", "workshop", "chapel", "prison", "kitchen", "refectory",
/// "armory", "library", "crypt".
const char* dungeonRoomTypeName(DungeonRoomType type);

/// Replaces the generated role of one room (furnishing, lights, trim and door
/// rules follow it). Entrance and exit are structural: they can be neither the
/// target nor the new type.
struct DungeonRoomTypeOverride {
    unsigned room = 0;
    DungeonRoomType type = DungeonRoomType::Chamber;
};

/// How many of the ordinary rooms become the special roles. Each value is the share (0..1)
/// of the eligible rooms (everything but entrance and exit) that gets the role; 0 = none.
/// The count per role is capped by DungeonLevelParams::maxPerType. Chapels prefer large rooms,
/// prisons and crypts deep dead ends, kitchens rooms next to a hall.
struct DungeonRoomMix {
    float chapel = 0;
    float prison = 0;
    float kitchen = 0;
    float armory = 0;   ///< racks, armour, shields on the walls, straw men
    float library = 0;  ///< bookcases, reading desks
    float crypt = 0;    ///< sarcophagi in rows, statues
};

struct DungeonLevelParams {
    unsigned seed = 42;
    Era era = Era::Medieval;
    int gridWidth = 6, gridDepth = 6;   ///< 2..24 cells each
    int roomCount = 9;                  ///< 2..64 rooms, <= grid area
    int loops = 2;                      ///< 0..64 optional extra connections
    float largeRoomChance = .45f;       ///< 0..1, chance a new room spans 2x1 or 2x2 cells
    float cellSize = 9.f;               ///< 6..20, grid pitch
    float corridorLength = 2.f;         ///< 1..4, gap between neighboring rooms' outer wall faces
    float corridorWidth = 2.f;          ///< 1.2..3, clear corridor width
    float wallHeight = 3.6f;            ///< 3..8
    float wallThickness = .4f;          ///< .2..1
    float portalHeight = 2.4f;          ///< 2..wallHeight - .3, plain openings
    float doorChance = .5f;             ///< 0..1, portals that get a period door prop (vaults and the exit always)
    bool ornate = true;                 ///< tiles, masonry courses, pilasters, cornices, frames
    bool furnish = true;                ///< place furniture, containers, tools and lights
    bool ceilings = false;              ///< omit for isometric previews
    DungeonRoomMix roomMix;             ///< shares 0..1 of chapels, prisons and kitchens (default: none)
    /// Great halls of 3x2, 2x3 or 3x3 cells, by turns a sanctuary (columns along the nave, pews, altar with candles, a
    /// runner) and a refectory (rows of long tables with benches, a high table, a hearth). As many of 0..8 as fit; the
    /// middle of such a hall stays free. One that ends up as the exit keeps its size only.
    int grandRooms = 0;
    float decay = 0;                    ///< 0..1: cobwebs, rubble, bones, moss and timber props, see DungeonLevel::decor
    /// 0..1: nothing is quite straight. Everything (meshes, props, lights, sockets) is bent by the same slow wave, so
    /// walls lean and rooms lose their right angles while passages stay open. Room and portal records stay on the grid.
    float crooked = 0;
    int maxPerType = 2;                 ///< 1..16, most rooms per mixed-in role
    /// Room role overrides by room id (unique, at most one per room). They keep
    /// the room/portal graph and topologyHash; an id beyond the generated rooms
    /// fails the generation.
    std::vector<DungeonRoomTypeOverride> roomTypes;
};

struct DungeonLevelRoom {
    unsigned id = 0;
    DungeonRoomType type = DungeonRoomType::Chamber;
    DungeonRoomType generatedType = DungeonRoomType::Chamber; ///< role before DungeonLevelParams::roomTypes
    int cellX = 0, cellZ = 0, cellsX = 1, cellsZ = 1; ///< grid footprint
    fuhgl::math::Vec3 center{};         ///< floor center (y = 0)
    fuhgl::math::Vec3 halfInterior{};   ///< x/z: half clear size between inner wall faces; y: wall height
    int depth = 0;                      ///< graph distance from the entrance
    std::vector<unsigned> portals;      ///< indices into DungeonLevel::portals
};

struct DungeonLevelPortal {
    unsigned id = 0, roomA = 0, roomB = 0;
    fuhgl::math::Vec3 position{};       ///< passage center at floor level (middle of the corridor)
    fuhgl::math::Vec3 direction{};      ///< unit axis from roomA to roomB
    float width = 0, height = 0;        ///< clear corridor opening
    float length = 0;                   ///< corridor length between the rooms' inner wall faces
    int door = -1;                      ///< index into DungeonLevel::props, or -1
};

/// One placed period prop: generate it with generatePlacedProp() and draw it at
/// translate(position) * rotateY(yaw). Local +Z faces `facing`.
struct DungeonPropPlacement {
    std::string assetId;                ///< "<era>/<family>/<kind>"
    Era era = Era::Medieval;
    PropFamily family = PropFamily::Container;
    int kind = 0;                       ///< MedievalPropKind / AntiquePropKind / ModernPropKind value
    unsigned seed = 1;
    float variation = .5f;
    fuhgl::math::Vec3 position{};
    float yaw = 0;                      ///< radians about +Y
    unsigned room = 0;                  ///< owning room (doors: the room whose wall holds them)
    int portal = -1;                    ///< doors: the portal they close
    int support = -1;                   ///< index of the prop this one stands on (table tops), or -1
    AssetBounds footprint;              ///< world-space bounds of the placed prop (rest pose, LOD 0)
};

struct DungeonLevelLight {
    fuhgl::math::Vec3 position{};
    fuhgl::math::Vec3 color{1, 1, 1};
    float intensity = 1, radius = 4;
    bool flicker = true;
    unsigned room = 0;
};

struct DungeonLevel {
    std::vector<DungeonLevelRoom> rooms;
    std::vector<DungeonLevelPortal> portals;
    std::vector<DungeonPropPlacement> props;
    std::vector<DungeonLevelLight> lights;
    unsigned entrance = 0, exit = 0;
    fuhgl::render::MeshData floors, walls, trim, ceilings; ///< world-space semantic parts
    fuhgl::render::MeshData decor;      ///< cobwebs, rubble, bones, timber (DungeonLevelParams::decay); nothing to collide with
    std::vector<AssetSocket> sockets;   ///< entrance, exit, room/<id>/center, room/<id>/spawn_<n>, portal/<id>
    AssetBounds bounds;                 ///< architecture (floors, walls, trim, ceilings)
    std::uint64_t topologyHash = 0;     ///< version + room/portal graph (generated room types, before overrides)
    std::uint64_t contentHash = 0;      ///< topology + meshes + placements
};

/// Generates a level. Invalid parameters return false and leave `out` untouched.
/// Deterministic for equal parameters and generator version; bounded work.
bool generateDungeonLevel(const DungeonLevelParams& params, DungeonLevel& out, std::string* error = nullptr);

/// Generates the period prop of a placement (prop space; apply the placement pose).
bool generatePlacedProp(const DungeonPropPlacement& placement, PropAsset& out, int lodCount = 3,
                        std::string* error = nullptr);

} // namespace fuhglgraphics::procedural
