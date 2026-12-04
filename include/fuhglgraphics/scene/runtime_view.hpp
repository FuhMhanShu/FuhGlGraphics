#pragma once

/// @file runtime_view.hpp
/// @brief B3b runtime scene view: a flat, cache-friendly linearization of the scene graph
/// in pre-order, rebuilt when the structure stamp (graphStamp()) changes and updated
/// linearly per frame. Scene::fillFrame() traverses these records instead of recursing
/// through the node tree, so a frame walks contiguous memory instead of chasing
/// unique_ptr chains (the super-linear 100k-node scaling of B3a). The per-record world
/// matrices and world AABBs are identical to a recursive traversal (parent-first
/// composition, post-order AABBs — unit-tested in tests/test_scene_runtime.cpp);
/// GPU-driven culling (C) consumes the same arrays.

#include "node.hpp"

#include <fuhgl/math.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::scene {

/// @brief Flat pre-order runtime view of one scene graph (PIMPL-free, plain data + logic).
class RuntimeView {
public:
    /// @brief One flattened node: the owner of components/effects plus hierarchy metadata.
    struct Record {
        Node* node = nullptr;     ///< the graph node (transforms, components, effects)
        std::uint32_t parent = 0; ///< index of the parent record (root points to itself)
        std::uint32_t depth = 0;  ///< hierarchy depth (root = 0), used for subtree skipping
        fuhgl::math::Mat4 world{}; ///< world matrix, valid after update()
    };

    /// @brief Rebuilds the flat pre-order array when the graph structure changed since the
    /// last sync() of this root. Call before update()/records access. Returns true when
    /// the array was rebuilt (structural change; otherwise the cached records stay).
    bool sync(const Node& root);

    /// @brief Linear update: pass 1 (pre-order — parents before children) composes the
    /// world matrices, pass 2 (reverse pre-order — children before parents) recomputes the
    /// world AABBs. Values identical to the former recursive Node::updateWorld() path.
    void update(bool incremental = false);

    /// @brief World matrices / AABBs recomputed by the last update() (telemetry + tests): all
    /// nodes after a full update, only the touched ones (and their subtrees / ancestors)
    /// after an incremental one, 0 when nothing changed.
    std::size_t lastWorldUpdates() const { return lastWorldUpdates_; }
    std::size_t lastAabbUpdates() const { return lastAabbUpdates_; }

    const std::vector<Record>& records() const { return records_; }
    std::size_t size() const { return records_.size(); }

private:
    void build(const Node& node, std::uint32_t parent, std::uint32_t depth);

    std::vector<Record> records_;
    std::uint64_t stamp_ = 0; ///< graphStamp() at the last sync() (0 = never synced)
    std::uint64_t contentSeen_ = 0; ///< contentStamp() at the last update()
    bool rebuilt_ = true;     ///< records rebuilt since the last update(): next update is full
    std::vector<std::uint8_t> changed_;   ///< incremental scratch: world matrix recomputed
    std::vector<std::uint8_t> aabbDirty_; ///< incremental scratch: AABB must be recomputed
    std::size_t lastWorldUpdates_ = 0;
    std::size_t lastAabbUpdates_ = 0;
};

} // namespace fuhglgraphics::scene
