#include "fuhglgraphics/scene/node.hpp"

#include <atomic>
#include <cmath>
#include <random>

namespace fuhglgraphics::scene {

namespace {

std::atomic<std::uint64_t>& graphStampCounter() {
    static std::atomic<std::uint64_t> stamp{1};
    return stamp;
}

} // namespace

std::uint64_t graphStamp() { return graphStampCounter().load(std::memory_order_relaxed); }

void markGraphChanged() { graphStampCounter().fetch_add(1, std::memory_order_relaxed); }

namespace {
std::atomic<std::uint64_t>& contentStampCounter() {
    static std::atomic<std::uint64_t> stamp{1};
    return stamp;
}
} // namespace

std::uint64_t contentStamp() { return contentStampCounter().load(std::memory_order_relaxed); }

void markContentChanged() { contentStampCounter().fetch_add(1, std::memory_order_relaxed); }

// --- Instancing -----------------------------------------------------------------------

std::vector<fuhgl::math::Mat4> Instancing::makeLocalInstances() const {
    if (layout == InstanceLayout::Explicit) return transforms;
    std::vector<fuhgl::math::Mat4> out;
    const int n = count > 0 ? count : 0;
    out.reserve(static_cast<std::size_t>(n));
    if (layout == InstanceLayout::Grid) {
        const int cols = n > 0 ? static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n)))) : 1;
        const int rows = n > 0 ? (n + cols - 1) / cols : 1;
        for (int i = 0; i < n; ++i) {
            const int ix = i % cols;
            const int iz = i / cols;
            const float x = cols > 1 ? -extent.x * 0.5f + static_cast<float>(ix) * extent.x / static_cast<float>(cols - 1)
                                     : 0.f;
            const float z = rows > 1 ? -extent.z * 0.5f + static_cast<float>(iz) * extent.z / static_cast<float>(rows - 1)
                                     : 0.f;
            const float y = heightFn ? heightFn(x, z) : 0.f;
            out.push_back(fuhgl::math::translate({x, y, z}));
        }
    } else {
        std::mt19937 rng(seed);
        std::uniform_real_distribution<float> dx(-extent.x * 0.5f, extent.x * 0.5f);
        std::uniform_real_distribution<float> dy(-extent.y * 0.5f, extent.y * 0.5f);
        std::uniform_real_distribution<float> dz(-extent.z * 0.5f, extent.z * 0.5f);
        for (int i = 0; i < n; ++i) {
            const float x = dx(rng), z = dz(rng);
            const float y = heightFn ? heightFn(x, z) : dy(rng);
            out.push_back(fuhgl::math::translate({x, y, z}));
        }
    }
    return out;
}

// --- Node ------------------------------------------------------------------------------

Node::Node(std::string name) : name_(std::move(name)) {}

fuhgl::math::Mat4 Node::localMatrix() const {
    // translate * rotate * scale composed directly (B3): scale the rotation columns, set the
    // translation column — the same values as the three 4x4 products, without 128 mul-adds
    fuhgl::math::Mat4 m = fuhgl::math::toMat4(fuhgl::math::normalize(rotation));
    const float s[3] = {scale.x, scale.y, scale.z};
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) m.m[c * 4 + r] *= s[c];
    m.m[12] = translation.x;
    m.m[13] = translation.y;
    m.m[14] = translation.z;
    return m;
}

Node& Node::addChild(std::unique_ptr<Node> child) {
    child->setParent(this);
    Node& ref = *child;
    children_.push_back(std::move(child));
    markGraphChanged();
    return ref;
}

Node& Node::createChild(std::string name) {
    return addChild(std::make_unique<Node>(std::move(name)));
}

bool Node::removeChild(Node* child) {
    for (auto it = children_.begin(); it != children_.end(); ++it) {
        if (it->get() == child) {
            child->setParent(nullptr);
            children_.erase(it);
            markGraphChanged();
            return true;
        }
    }
    return false;
}

std::unique_ptr<Node> Node::takeChild(Node* child) {
    for (auto it = children_.begin(); it != children_.end(); ++it) {
        if (it->get() == child) {
            child->setParent(nullptr);
            std::unique_ptr<Node> out = std::move(*it);
            children_.erase(it);
            markGraphChanged();
            return out;
        }
    }
    return nullptr;
}

bool Node::detach(const Component* c) {
    for (auto it = components_.begin(); it != components_.end(); ++it) {
        if (it->get() == c) {
            const_cast<Component*>(c)->setNode(nullptr);
            components_.erase(it);
            markGraphChanged();
            return true;
        }
    }
    return false;
}

void Node::computeAabb() {
    hasAabb_ = false;
    aabbMin_ = {0.f, 0.f, 0.f};
    aabbMax_ = {0.f, 0.f, 0.f};
    auto unionPoint = [&](const fuhgl::math::Vec3& p) {
        if (!hasAabb_) {
            aabbMin_ = aabbMax_ = p;
            hasAabb_ = true;
        } else {
            aabbMin_ = {std::min(aabbMin_.x, p.x), std::min(aabbMin_.y, p.y), std::min(aabbMin_.z, p.z)};
            aabbMax_ = {std::max(aabbMax_.x, p.x), std::max(aabbMax_.y, p.y), std::max(aabbMax_.z, p.z)};
        }
    };
    for (const auto& comp : components_) {
        const MeshComponent* mc = comp->asMesh(); // B3: virtual query instead of dynamic_cast
        if (!mc) continue;
        for (const MeshEntry& e : mc->meshes) {
            const fuhgl::math::Mat4 m = worldMatrix_ * e.localOffset;
            if (e.hasAabb) {
                // B3: exact world AABB of the transformed box (Arvo): centre transformed,
                // half extents through |M| — instead of transforming all 8 corners
                const float c[3] = {(e.aabbMin.x + e.aabbMax.x) * 0.5f, (e.aabbMin.y + e.aabbMax.y) * 0.5f,
                                    (e.aabbMin.z + e.aabbMax.z) * 0.5f};
                const float h[3] = {(e.aabbMax.x - e.aabbMin.x) * 0.5f, (e.aabbMax.y - e.aabbMin.y) * 0.5f,
                                    (e.aabbMax.z - e.aabbMin.z) * 0.5f};
                float wc[3], we[3];
                for (int r = 0; r < 3; ++r) {
                    wc[r] = m.m[12 + r];
                    we[r] = 0.f;
                    for (int k = 0; k < 3; ++k) {
                        wc[r] += m.m[k * 4 + r] * c[k];
                        we[r] += std::fabs(m.m[k * 4 + r]) * h[k];
                    }
                }
                unionPoint({wc[0] - we[0], wc[1] - we[1], wc[2] - we[2]});
                unionPoint({wc[0] + we[0], wc[1] + we[1], wc[2] + we[2]});
            } else if (e.mesh) {
                const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(m, e.mesh->boundingSphere());
                unionPoint({s.x - s.w, s.y - s.w, s.z - s.w});
                unionPoint({s.x + s.w, s.y + s.w, s.z + s.w});
            }
        }
    }
    // G13: a water surface contributes its grid AABB padded by the max wave height
    for (const auto& comp : components_) {
        const WaterComponent* wc = comp->asWater();
        if (!wc) continue;
        const float margin = wc->surface.maxWaveHeight();
        const fuhgl::math::Vec4 s =
            fuhgl::math::transformSphere(worldMatrix_, wc->surface.mesh().boundingSphere());
        unionPoint({s.x - s.w, s.y - s.w - margin, s.z - s.w});
        unionPoint({s.x + s.w, s.y + s.w + margin, s.z + s.w});
    }
    // instanced nodes: the instance area (extent) matters for culling, not the single
    // mesh bounding sphere; with heightFn the ground height is sampled at the corners
    if (instancing.enabled && instancing.layout == InstanceLayout::Explicit) {
        // explicit transforms: the instance origins (+ a margin for the mesh size) bound it
        for (const fuhgl::math::Mat4& m : instancing.transforms) {
            const fuhgl::math::Vec4 w = worldMatrix_ * fuhgl::math::Vec4{m.m[12], m.m[13], m.m[14], 1.f};
            unionPoint({w.x - 1.f, w.y - 1.f, w.z - 1.f});
            unionPoint({w.x + 1.f, w.y + 1.f, w.z + 1.f});
        }
    } else if (instancing.enabled && instancing.count > 0) {
        const fuhgl::math::Vec3& e = instancing.extent;
        for (int i = 0; i < 8; ++i) {
            const float cx = (i & 1) ? e.x * 0.5f : -e.x * 0.5f;
            const float cz = (i & 2) ? e.z * 0.5f : -e.z * 0.5f;
            const float cy = instancing.heightFn ? instancing.heightFn(cx, cz)
                                                  : ((i & 4) ? e.y * 0.5f : -e.y * 0.5f);
            const fuhgl::math::Vec4 w = worldMatrix_ * fuhgl::math::Vec4{cx, cy, cz, 1.f};
            unionPoint({w.x, w.y, w.z});
        }
    }
    // G20: a terrain contributes the world AABB of its LOD level-0 bounding sphere
    for (const auto& comp : components_) {
        const TerrainComponent* tc = comp->asTerrain();
        if (!tc || tc->lodMesh.levelCount() <= 0) continue;
        const fuhgl::math::Vec4 s =
            fuhgl::math::transformSphere(worldMatrix_, tc->lodMesh.boundingSphere());
        unionPoint({s.x - s.w, s.y - s.w, s.z - s.w});
        unionPoint({s.x + s.w, s.y + s.w, s.z + s.w});
    }
    for (const auto& ch : children_) {
        if (ch->hasAabb()) {
            unionPoint(ch->aabbMin_);
            unionPoint(ch->aabbMax_);
        }
    }
}

bool Node::visibleIn(const fuhgl::math::Frustum& frustum) const {
    if (!hasAabb_) return true;
    return frustum.intersectsAabb(aabbMin_, aabbMax_);
}

} // namespace fuhglgraphics::scene
