#include "fuhglgraphics/scene/runtime_view.hpp"

namespace fuhglgraphics::scene {

void RuntimeView::build(const Node& node, std::uint32_t parent, std::uint32_t depth) {
    Record r;
    r.node = const_cast<Node*>(&node);
    r.parent = parent;
    r.depth = depth;
    records_.push_back(r);
    const std::uint32_t self = static_cast<std::uint32_t>(records_.size() - 1);
    for (const auto& ch : node.children()) build(*ch, self, depth + 1);
}

bool RuntimeView::sync(const Node& root) {
    if (!records_.empty() && stamp_ == graphStamp()) return false;
    records_.clear();
    build(root, 0, 0);
    records_[0].parent = 0; // the root has no parent
    stamp_ = graphStamp();
    rebuilt_ = true; // new records: the next update() recomputes everything
    return true;
}

void RuntimeView::update(bool incremental) {
    const std::uint64_t seen = contentStamp(); // read first: a touch() during the update stays pending
    const std::size_t n = records_.size();
    const fuhgl::math::Mat4 identity{};

    if (!incremental || rebuilt_) { // full: every world matrix + AABB (the reference path)
        for (Record& r : records_) {
            const fuhgl::math::Mat4& parentWorld = r.depth == 0 ? identity : records_[r.parent].world;
            r.world = parentWorld * r.node->localMatrix();
            r.node->setWorldMatrix(r.world);
        }
        for (std::size_t i = n; i-- > 0;) // reverse pre-order: children first
            records_[i].node->computeAabb();
        if (incremental) // the touches are consumed (not touching 100k nodes when tracking is off)
            for (Record& r : records_) r.node->dirty_ = false;
        lastWorldUpdates_ = lastAabbUpdates_ = n;
        contentSeen_ = seen;
        rebuilt_ = false;
        return;
    }

    // incremental: nothing touched since the last update -> everything is still valid
    if (seen == contentSeen_) {
        lastWorldUpdates_ = lastAabbUpdates_ = 0;
        return;
    }
    changed_.assign(n, 0);
    aabbDirty_.assign(n, 0);
    std::size_t worldUpdates = 0, aabbUpdates = 0;
    // pass 1 (pre-order): a node is recomputed when it was touched or its parent was recomputed
    for (std::size_t i = 0; i < n; ++i) {
        Record& r = records_[i];
        const bool parentChanged = r.depth != 0 && changed_[r.parent] != 0;
        if (!parentChanged && !r.node->dirty_) continue;
        const fuhgl::math::Mat4& parentWorld = r.depth == 0 ? identity : records_[r.parent].world;
        r.world = parentWorld * r.node->localMatrix();
        r.node->setWorldMatrix(r.world);
        r.node->dirty_ = false;
        changed_[i] = 1;
        ++worldUpdates;
    }
    // pass 2 (reverse pre-order): a node's AABB depends on its own matrix/meshes (changed_)
    // and on its children's AABBs (aabbDirty_, propagated upwards)
    for (std::size_t i = n; i-- > 0;) {
        if (!changed_[i] && !aabbDirty_[i]) continue;
        records_[i].node->computeAabb();
        ++aabbUpdates;
        if (records_[i].depth != 0) aabbDirty_[records_[i].parent] = 1;
    }
    lastWorldUpdates_ = worldUpdates;
    lastAabbUpdates_ = aabbUpdates;
    contentSeen_ = seen;
}

} // namespace fuhglgraphics::scene
