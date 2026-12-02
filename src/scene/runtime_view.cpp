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
    return true;
}

void RuntimeView::update() {
    const fuhgl::math::Mat4 identity{};
    for (Record& r : records_) {
        const fuhgl::math::Mat4& parentWorld = r.depth == 0 ? identity : records_[r.parent].world;
        r.world = parentWorld * r.node->localMatrix();
        r.node->setWorldMatrix(r.world);
    }
    for (std::size_t i = records_.size(); i-- > 0;) // reverse pre-order: children first
        records_[i].node->computeAabb();
}

} // namespace fuhglgraphics::scene
