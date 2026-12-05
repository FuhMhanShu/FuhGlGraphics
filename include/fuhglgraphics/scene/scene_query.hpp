#pragma once

/// @file scene_query.hpp
/// @brief B3d scene queries straight on the RuntimeView records (pure CPU, no GL, no database):
/// one linear pass over the flat pre-order array — name / component / depth / subtree / world
/// AABB filters, optional distance sort — plus path helpers (a node is addressed by its
/// "root/a/b" path; a bare name resolves to the first match like the existing scene_* tools).
/// Used by the MCP tools scene_find / scene_select / scene_inspect / scene_query, so an LLM
/// and the Qt-free editor read the very structure the renderer traverses.
///
/// Spatial filters need valid world AABBs: call Scene::updateWorldTransforms() first (the MCP
/// tools do). Nodes whose subtree has no geometry (Node::hasAabb() == false) never match a
/// box/sphere filter. Everything is deterministic: pre-order index is the tie-break.

#include "runtime_view.hpp"

#include <fuhgl/math.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::scene {

struct SceneQuery {
    std::string nameEquals;     ///< exact node name (case-sensitive)
    std::string nameContains;   ///< case-insensitive substring of the name
    std::string component;      ///< "mesh", "light", "camera", ... (see componentKind())
    std::string under;          ///< restrict to the subtree of this path/name (the node itself included)
    int minDepth = 0;           ///< hierarchy depth range (root = 0); maxDepth < 0 = unbounded
    int maxDepth = -1;
    bool useBox = false;        ///< world AABB overlaps [boxMin, boxMax]
    fuhgl::math::Vec3 boxMin{}, boxMax{};
    bool useSphere = false;     ///< world AABB intersects the sphere (center, radius)
    fuhgl::math::Vec3 center{};
    float radius = 0.f;
    bool sortByDistance = false; ///< order hits by AABB-center distance to `from` (nearest first)
    fuhgl::math::Vec3 from{};
    std::size_t limit = 100;    ///< max hits returned (0 = unlimited); `total` still counts all
};

struct SceneHit {
    std::uint32_t record = 0;   ///< index into RuntimeView::records()
    float distance = 0.f;       ///< to `from` (only meaningful with sortByDistance)
};

/// @brief Component kind names of a node: "mesh", "light", "camera", "particles", "animation",
/// "probe", "decal", "water", "fire", "glass", "weather", "terrain" (unknown types: "component").
std::vector<std::string> componentKinds(const Node& node);
/// @brief True when the node carries a component of that kind.
bool hasComponentKind(const Node& node, const std::string& kind);

/// @brief "root/a/b" path of a record (names joined from the root).
std::string nodePath(const RuntimeView& view, std::uint32_t record);
/// @brief Resolves a path ("root/a/b", "a/b" relative to root) or a bare name (first pre-order
/// match; "" / "root" = the root). false when nothing matches.
bool resolveNode(const RuntimeView& view, const std::string& pathOrName, std::uint32_t& record);
/// @brief One past the last record of the subtree rooted at `record` (pre-order range end).
std::uint32_t subtreeEnd(const RuntimeView& view, std::uint32_t record);

/// @brief Runs the query. `total` (optional) receives the match count before `limit`.
/// An unresolvable `under` yields no hits.
std::vector<SceneHit> findNodes(const RuntimeView& view, const SceneQuery& query,
                                std::size_t* total = nullptr);

} // namespace fuhglgraphics::scene
