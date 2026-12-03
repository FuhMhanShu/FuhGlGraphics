#pragma once

/// @file scene_commands.hpp
/// @brief Phase 7 — scene-graph commands: the first concrete command set of the core
/// command system. Entity CRUD + transforms as undoable commands; the editor and MCP
/// use the same ones. Node addressing for the JSON replay format is by *name path*
/// (slash-joined names from the scene root, first match — names are unique by
/// convention, duplicates resolve to the first match in pre-order).

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/scene/scene.hpp>

#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::command {

/// @brief Name path of `node` (slash-joined names below the scene root; "" = the root).
/// First match wins on duplicate names.
std::string nodePath(const scene::Scene& scene, const scene::Node* node);

/// @brief Resolves a name path produced by nodePath(); first match in pre-order.
/// Nullptr when the path does not exist.
scene::Node* findNodeByPath(scene::Scene& scene, const std::string& path);

/// @brief Creates a child node (undo removes it, keeping the whole subtree alive).
class CreateNodeCommand : public Command {
public:
    /// @brief `parent` must outlive the command; the child node's `name` should be
    /// unique among its siblings (path addressing resolves the first match).
    CreateNodeCommand(const scene::Scene& scene, scene::Node* parent, std::string childName);

    /// @brief Variant with an initial transform, applied right after creation (undo/redo
    /// treat creation + transform as one command — the node keeps its TRS while detached).
    CreateNodeCommand(const scene::Scene& scene, scene::Node* parent, std::string childName,
                      const fuhgl::math::Vec3& translation, const fuhgl::math::Quat& rotation,
                      const fuhgl::math::Vec3& scale);

    std::string name() const override { return "createNode"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;
    bool toJson(io::Json& out) const override;

    scene::Node* node() const { return created_; } ///< the created child (null until executed)

private:
    const scene::Scene* scene_;
    scene::Node* parent_;
    std::string childName_;
    std::string parentPath_;            ///< captured at construction (replay addressing)
    std::unique_ptr<scene::Node> kept_; ///< owns the child while it is undone
    scene::Node* created_ = nullptr;
    fuhgl::math::Vec3 translation_{0.f, 0.f, 0.f};           ///< optional initial TRS
    fuhgl::math::Quat rotation_;
    fuhgl::math::Vec3 scale_{1.f, 1.f, 1.f};
    bool hasTrs_ = false;
};

/// @brief Deletes a node (its subtree is detached but kept alive inside the command,
/// so undo re-attaches it unchanged). The node path is captured at construction time.
class DeleteNodeCommand : public Command {
public:
    DeleteNodeCommand(const scene::Scene& scene, scene::Node* node);

    std::string name() const override { return "deleteNode"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;
    bool toJson(io::Json& out) const override;

    scene::Node* node() const { return node_; }

private:
    const scene::Scene* scene_;
    scene::Node* parent_;
    scene::Node* node_;
    std::string nodePath_;               ///< captured at construction (replay addressing)
    std::unique_ptr<scene::Node> taken_; ///< owns the subtree while it is deleted
};

/// @brief Sets the local transform (translation/rotation/scale) of a node. The state
/// before the first execute() is captured at construction time, so this also supports
/// the gizmo-drag flow: mutate the node live during the drag, then push the command.
class SetTransformCommand : public Command {
public:
    /// @brief Applies `translation`/`rotation`/`scale`; the before state is captured
    /// from the node at construction time.
    SetTransformCommand(const scene::Scene& scene, scene::Node* node,
                        const fuhgl::math::Vec3& translation, const fuhgl::math::Quat& rotation,
                        const fuhgl::math::Vec3& scale);

    /// @brief Drag variant (gizmo): `before` is the transform at drag start (captured
    /// by the caller BEFORE the live mutation), the node's current state is the target.
    SetTransformCommand(const scene::Scene& scene, scene::Node* node,
                        const fuhgl::math::Vec3& beforeTranslation,
                        const fuhgl::math::Quat& beforeRotation,
                        const fuhgl::math::Vec3& beforeScale, const fuhgl::math::Vec3& translation,
                        const fuhgl::math::Quat& rotation, const fuhgl::math::Vec3& scale);

    std::string name() const override { return "setTransform"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;
    bool toJson(io::Json& out) const override;

private:
    const scene::Scene* scene_;
    scene::Node* node_;
    std::string nodePath_;              ///< captured at construction (replay addressing)
    fuhgl::math::Vec3 beforeTranslation_, translation_;
    fuhgl::math::Quat beforeRotation_, rotation_;
    fuhgl::math::Vec3 beforeScale_, scale_;
    bool applied_ = false; ///< guards undo(): no-op before the first execute()
};

/// @brief Builds one scene command from its JSON replay record (the inverse of
/// toJson()); false + `err` on unknown/invalid records.
std::unique_ptr<Command> createSceneCommand(scene::Scene& scene, const io::Json& spec,
                                            std::string* err = nullptr);

/// @brief Replays a JSON command list through the stack (parse -> factory -> execute
/// in order). False + `err` (naming the failing entry) on the first failure; the
/// successfully replayed prefix stays on the stack.
bool replaySceneCommands(CommandStack& stack, scene::Scene& scene,
                         const std::vector<io::Json>& commands, std::string* err = nullptr);

} // namespace fuhglgraphics::command
