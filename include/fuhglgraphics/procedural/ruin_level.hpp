#pragma once

/// @file ruin_level.hpp
/// @brief PA-3c: overgrown ruins. A furnished period dungeon level (PA-1b) is
/// left to time: walls and cornices break down to ragged, course-stepped
/// heights, fallen blocks pile up at their feet, floors sink and heave around
/// trees growing in the rooms, soil and grass fill the corners, ivy climbs the
/// remaining walls, roots crawl from the trees and over the wall tops, vines
/// hang down, and the stone is weathered (grime, damp streaks, moss). Part of
/// the furniture and doors is gone. Roofless: meant for daylight.
///
/// Conventions: meters, Y up, world space, vertex-colored meshes (like
/// dungeon_level.hpp). CPU-only and deterministic.

#include "dungeon_level.hpp"
#include "overgrowth.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

inline constexpr unsigned kRuinLevelGeneratorVersion = 1;

struct RuinLevelParams {
    DungeonLevelParams level;          ///< base layout (ceilings are ignored)
    float decay = .6f;                 ///< 0..1 collapse of walls, missing props, rubble
    float overgrowth = .7f;            ///< 0..1 ivy, roots, vines, grass, moss
    float trees = .5f;                 ///< 0..1 share of rooms with a tree
    float weathering = .8f;            ///< 0..1 age of the stone (see weathering.hpp)
    float season = 0;                  ///< 0 = summer .. 1 = autumn (leaves, ivy)
    float terrainMargin = 8.f;         ///< 0 = none, else 2..40 m of meadow around the ruin
};

struct RuinTree {
    fuhgl::math::Vec3 position{};      ///< trunk base on the floor
    float height = 0;
    unsigned room = 0;
};

struct RuinLevel {
    DungeonLevel level;                ///< broken architecture; props/lights filtered
    fuhgl::render::MeshData rubble;    ///< fallen masonry blocks
    fuhgl::render::MeshData ground;    ///< soil patches and grass tufts
    fuhgl::render::MeshData terrain;   ///< meadow around the ruin (open where rooms and corridors are)
    fuhgl::render::MeshData treeBark, treeLeaves;
    OvergrowthMesh plants;             ///< ivy, roots and vines
    std::vector<RuinTree> trees;
    float minWallHeight = 0, maxWallHeight = 0; ///< remaining wall heights (measured)
    std::uint64_t contentHash = 0;
};

bool generateRuinLevel(const RuinLevelParams& params, RuinLevel& out, std::string* error = nullptr);

}  // namespace fuhglgraphics::procedural
