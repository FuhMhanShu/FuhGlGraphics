#pragma once

/// @file game_assets.hpp
/// @brief CPU-only modular dungeon and era asset generators (PA-1/PA-2).
/// These are graphics data; no physics, game rules, GL objects or world generator
/// are needed. All dimensions are in world units, Y up. Version 1 is single-floor.

#include "era.hpp"
#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

inline constexpr unsigned kGameAssetGeneratorVersion = 1;

struct AssetBounds {
    fuhgl::math::Vec3 minimum{}, maximum{};
};

/// Stable identifier within a generated asset. Consumers attach their own behavior.
struct AssetSocket {
    std::string name;
    fuhgl::math::Vec3 position{};
    fuhgl::math::Vec3 forward{0, 0, 1};
};

struct DungeonParams {
    unsigned seed = 42;
    Era era = Era::Medieval;
    int gridWidth = 6, gridDepth = 6; ///< 1..24 each
    int roomCount = 12;              ///< 1..128, <= grid area
    int extraConnections = 2;        ///< maximum optional loop edges
    float roomSize = 8.f;            ///< square room, including wall centerlines
    float corridorLength = 3.f;      ///< clear distance between room wall centerlines
    float wallHeight = 3.f;
    float wallThickness = 0.25f;
    float portalWidth = 2.f;         ///< clear opening
    float portalHeight = 2.2f;
    bool ceilings = false;           ///< omit for isometric preview; geometry only
};

struct DungeonRoom {
    unsigned id = 0;                 ///< index into DungeonData::rooms
    int gridX = 0, gridZ = 0;
    fuhgl::math::Vec3 center{};       ///< floor height 0
    std::vector<unsigned> portals;   ///< indices into DungeonData::portals
};

struct DungeonPortal {
    unsigned id = 0, roomA = 0, roomB = 0;
    fuhgl::math::Vec3 openingA{}, openingB{}; ///< wall center at floor level
    float width = 0, height = 0;
};

struct DungeonData {
    std::vector<DungeonRoom> rooms;
    std::vector<DungeonPortal> portals;
    unsigned entrance = 0, exit = 0; ///< exit farthest by graph distance from entrance
    fuhgl::render::MeshData floors, walls, ceilings; ///< world-space semantic mesh parts
    std::vector<AssetSocket> sockets;
    AssetBounds bounds;
    std::uint64_t topologyHash = 0;  ///< version + grid topology; not a full mesh hash
};

/// Bounded, connected grid growth (tree + optional loops), then mesh assembly
/// with matching portal openings and corridor geometry. Failure leaves out
/// untouched. Uses O(roomCount * grid area) work, no GL. Equal inputs reproduce
/// identical topology; version must be persisted with params by the consumer.
bool generateDungeon(const DungeonParams& params, DungeonData& out, std::string* error = nullptr);

enum class EraPropKind { Table, Container, Light, Column };
const char* eraPropKindName(EraPropKind kind);

struct EraPropParams {
    Era era = Era::Medieval;
    EraPropKind kind = EraPropKind::Container;
    unsigned seed = 42;
    float scale = 1.f;              ///< 0.1..10, uniform scaling around base pivot
    float wear = 0.25f;             ///< 0..1, color weathering only in version 1
    int radialSegments = 16;         ///< 8..48, detail for round parts
};

struct EraPropData {
    std::string family;             ///< stable era/kind family key, not asset UUID
    fuhgl::render::MeshData mesh;   ///< local vertex-colored mesh, base at y=0
    AssetBounds bounds;
    std::vector<AssetSocket> sockets;
};

/// Independent objects using existing era profiles and core mesh primitives.
/// No external assets, no physics or game state. Output is transactional.
bool generateEraProp(const EraPropParams& params, EraPropData& out, std::string* error = nullptr);

} // namespace fuhglgraphics::procedural
