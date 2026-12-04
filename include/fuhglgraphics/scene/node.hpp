#pragma once

/// @file node.hpp
/// @brief G9 scene-graph node: local TRS transform + world matrix, children, a polymorphic
/// component list (Component), a per-node Effects list (scene/effects.hpp) and an
/// instancing property. World AABBs are maintained for frustum culling (F34).

#include "component.hpp"
#include "effects.hpp"

#include <fuhgl/math.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::scene {

/// @brief Monotonic stamp of the graph structure: bumped whenever nodes or components are
/// added/removed anywhere (single global counter — scene edits are edit-time events, not
/// per-frame). The runtime view (RuntimeView, B3b) rebuilds its flat arrays when it changes.
std::uint64_t graphStamp();

/// @brief Marks the graph structure changed (called by the Node mutators).
void markGraphChanged();

/// @brief Monotonic stamp of non-structural content edits (transform, mesh entries,
/// instancing) reported through Node::touch(). With Scene::setChangeTracking(true) the
/// runtime view skips its world-matrix/AABB update entirely while this stamp is unchanged and
/// recomputes only the touched nodes (and what depends on them) otherwise.
std::uint64_t contentStamp();
/// @brief Bumps contentStamp() (called by Node::touch()).
void markContentChanged();

/// @brief How instance transforms of an instanced node are laid out.
enum class InstanceLayout {
    Grid,   ///< regular grid in the local XZ plane over `extent`
    Random, ///< seeded random positions inside the local box `extent`
    Explicit, ///< the given `transforms` (e.g. G37 grass tufts from procedural::scatterGrass)
};

/// @brief Instancing property of a node (G9): when enabled, the node's MeshComponent is
/// drawn as `count` instances in one instanced draw call (F24 via Mesh::setInstanceData).
struct Instancing {
    bool enabled = false;
    /// @brief C2: draw through a frustum-culled render::InstanceBatch (FrameData::instanceBatches
    /// -> DeferredRenderer::setInstanceBatches) instead of an instanced draw item. The world
    /// transforms are uploaded only when the node transform or the instances change.
    bool culled = false;
    int count = 0;                              ///< number of instances
    InstanceLayout layout = InstanceLayout::Grid;
    fuhgl::math::Vec3 extent{10.f, 10.f, 10.f}; ///< grid area / random box, centered at the node origin
    unsigned seed = 1;                          ///< random layout seed (deterministic)
    /// @brief Optional ground-height callback (local xz -> local y): when set,
    /// makeLocalInstances() snaps every instance onto the ground (e.g. grass on a
    /// heightmap terrain). Return a very low y to hide an instance. Runtime-only —
    /// not serialized (callbacks are not JSON-representable).
    std::function<float(float, float)> heightFn = nullptr;
    /// @brief Explicit layout: one local transform per instance (`count` is ignored, the size
    /// of this list is the instance count). Runtime-only — not serialized.
    std::vector<fuhgl::math::Mat4> transforms;

    /// @brief The `count` local-space instance offset matrices (deterministic for Grid
    /// and for Random with a fixed seed). Pure — unit-testable without GL.
    std::vector<fuhgl::math::Mat4> makeLocalInstances() const;
    /// @brief Number of instances this property produces (Explicit: transforms.size()).
    int instanceCount() const {
        return layout == InstanceLayout::Explicit ? static_cast<int>(transforms.size()) : (count > 0 ? count : 0);
    }
};

/// @brief One node of the G9 scene graph.
class Node {
public:
    explicit Node(std::string name = {});
    ~Node() = default;

    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    const std::string& name() const { return name_; }
    void setName(std::string name) { name_ = std::move(name); }

    // --- local transform (TRS) -------------------------------------------------------
    fuhgl::math::Vec3 translation{0.f, 0.f, 0.f};
    fuhgl::math::Quat rotation{};   ///< identity by default
    fuhgl::math::Vec3 scale{1.f, 1.f, 1.f};

    /// @brief Reports that this node's transform, mesh entries or instancing were edited, so
    /// an incremental runtime view (Scene::setChangeTracking) recomputes it. The engine's own
    /// writers (commands, animation, serialization) call it; code that edits the public fields
    /// directly must call it too when change tracking is on — without tracking (the default)
    /// every update recomputes everything and touch() is not needed.
    void touch() {
        dirty_ = true;
        markContentChanged();
    }
    /// @brief True while a touch() has not been consumed by a runtime-view update yet
    /// (new nodes start dirty).
    bool dirty() const { return dirty_; }

    /// @brief Local model matrix = translate * rotate * scale.
    fuhgl::math::Mat4 localMatrix() const;
    /// @brief World matrix (valid after Scene::updateWorldTransforms() / fillFrame()).
    const fuhgl::math::Mat4& worldMatrix() const { return worldMatrix_; }

    // --- hierarchy -------------------------------------------------------------------
    Node* parent() const { return parent_; }
    /// @brief Adds a child node (takes ownership) and returns a reference to it.
    Node& addChild(std::unique_ptr<Node> child);
    /// @brief Creates and adds a named child.
    Node& createChild(std::string name = {});
    /// @brief Removes (and destroys) the given child node. Returns false when `child`
    /// is not a direct child of this node. Used by the G12 asset creator / MCP scene tools.
    bool removeChild(Node* child);
    /// @brief Removes the child WITHOUT destroying it and returns ownership (undo support
    /// in the G12 asset creator). Returns nullptr when `child` is not a direct child.
    std::unique_ptr<Node> takeChild(Node* child);
    /// @brief Destroys all children (G19: sceneFromJson rebuilds the root in place).
    void clearChildren() {
        if (!children_.empty()) markGraphChanged();
        children_.clear();
    }
    const std::vector<std::unique_ptr<Node>>& children() const { return children_; }
    std::size_t childCount() const { return children_.size(); }

    // --- components (polymorphic list) ------------------------------------------------
    /// @brief Attaches a component of type T (constructed with args...) and returns it.
    template <typename T, typename... Args>
    T& attach(Args&&... args) {
        static_assert(std::is_base_of_v<Component, T>);
        auto c = std::make_unique<T>(std::forward<Args>(args)...);
        T& ref = *c;
        ref.setNode(this);
        components_.push_back(std::move(c));
        markGraphChanged();
        return ref;
    }
    /// @brief Detaches (and destroys) the given component. Returns true when found.
    bool detach(const Component* c);
    /// @brief First component of type T (nullptr when none).
    template <typename T>
    T* find() const {
        for (const auto& c : components_)
            if (T* t = dynamic_cast<T*>(c.get())) return t;
        return nullptr;
    }
    /// @brief All components of type T.
    template <typename T>
    std::vector<T*> findAll() const {
        std::vector<T*> out;
        for (const auto& c : components_)
            if (T* t = dynamic_cast<T*>(c.get())) out.push_back(t);
        return out;
    }
    const std::vector<std::unique_ptr<Component>>& components() const { return components_; }

    // --- effects + instancing (per-node properties) -----------------------------------
    Effects effects;      ///< effect list + parameters; merged over all nodes per frame
    Instancing instancing; ///< instancing property (used by MeshComponent)

    // --- culling (world AABB, F34) ------------------------------------------------------
    /// @brief World-space AABB of this node's subtree (mesh components' bounding volumes
    /// unioned with the children's). hasAabb() is false when the subtree has no geometry.
    void worldAabb(fuhgl::math::Vec3& mn, fuhgl::math::Vec3& mx) const {
        mn = aabbMin_;
        mx = aabbMax_;
    }
    bool hasAabb() const { return hasAabb_; }
    /// @brief Conservative visibility test against a frustum (true when no AABB).
    bool visibleIn(const fuhgl::math::Frustum& frustum) const;

private:
    friend class Scene;
    friend class RuntimeView;
    void setParent(Node* p) { parent_ = p; }
    void computeAabb(); ///< own mesh components + children (called post-order by RuntimeView)
    void setWorldMatrix(const fuhgl::math::Mat4& world) { worldMatrix_ = world; } ///< RuntimeView

    std::string name_;
    Node* parent_ = nullptr;
    std::vector<std::unique_ptr<Node>> children_;
    std::vector<std::unique_ptr<Component>> components_;
    fuhgl::math::Mat4 worldMatrix_{};
    fuhgl::math::Vec3 aabbMin_{0.f, 0.f, 0.f};
    fuhgl::math::Vec3 aabbMax_{0.f, 0.f, 0.f};
    bool hasAabb_ = false;
    bool dirty_ = true; ///< touch() pending: world matrix + AABB must be recomputed
};

} // namespace fuhglgraphics::scene
