#pragma once

/// @file scene_commands.hpp
/// @brief Phase 7 — scene-graph commands: the first concrete command set of the core
/// command system. Entity CRUD + transforms as undoable commands; the editor and MCP
/// use the same ones. Node addressing for the JSON replay format is by *name path*
/// (slash-joined names from the scene root, first match — names are unique by
/// convention, duplicates resolve to the first match in pre-order).

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/render/effects.hpp>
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

/// @brief Adds a ready-made subtree below `parent` as ONE undoable step (generated assets: the group
/// node with its mesh children is built detached first). Undo detaches it again and keeps it alive,
/// redo re-attaches the same nodes. Not part of the replay log (the meshes are not serializable).
class AttachSubtreeCommand : public Command {
public:
    AttachSubtreeCommand(const scene::Scene& scene, scene::Node* parent, std::unique_ptr<scene::Node> subtree);

    std::string name() const override { return "attachSubtree"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;

    scene::Node* node() const { return node_; } ///< the subtree root (valid while attached or undone)

private:
    scene::Node* parent_;
    std::unique_ptr<scene::Node> kept_; ///< owns the subtree while it is not attached
    scene::Node* node_ = nullptr;
    bool attached_ = false;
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

/// @brief Sets material parameters of one MeshEntry (13g: the material command set —
/// the editor inspector and the MCP `scene_set_material` share it). The provided subset
/// (albedo, metallic, roughness, ao, emissive) overwrites; missing members keep their
/// value. The old values are captured at construction (gizmo/inspector-drag flow).
class SetMaterialCommand : public Command {
public:
    /// @brief `meshIndex` selects one MeshEntry of the node's MeshComponent.
    SetMaterialCommand(const scene::Scene& scene, scene::Node* node, std::size_t meshIndex,
                       const fuhgl::math::Vec3& albedo, float metallic, float roughness, float ao,
                       const fuhgl::math::Vec3& emissive, bool hasAlbedo, bool hasMetallic,
                       bool hasRoughness, bool hasAo, bool hasEmissive);

    std::string name() const override { return "setMaterial"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;
    bool toJson(io::Json& out) const override;

private:
    const scene::Scene* scene_;
    scene::Node* node_;
    std::size_t meshIndex_;
    std::string nodePath_;              ///< captured at construction (replay addressing)
    fuhgl::math::Vec3 oldAlbedo_, albedo_;
    fuhgl::math::Vec3 oldEmissive_, emissive_;
    float oldMetallic_ = 0.f, metallic_ = 0.f;
    float oldRoughness_ = 0.5f, roughness_ = 0.5f;
    float oldAo_ = 1.f, ao_ = 1.f;
    bool hasAlbedo_ = false, hasMetallic_ = false, hasRoughness_ = false, hasAo_ = false,
        hasEmissive_ = false;
    bool applied_ = false;
};

/// @brief Enables/disables one render effect on a node's Effects (13g). The old state is
/// captured at construction; undo restores it.
class SetEffectEnabledCommand : public Command {
public:
    SetEffectEnabledCommand(const scene::Scene& scene, scene::Node* node,
                            render::Effect effect, bool enabled);

    std::string name() const override { return "setEffectEnabled"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;
    bool toJson(io::Json& out) const override;

private:
    const scene::Scene* scene_;
    scene::Node* node_;
    std::string nodePath_;
    render::Effect effect_;
    bool enabled_ = true, oldEnabled_ = false;
    bool applied_ = false;
};

/// @brief Sets one EffectParams field by name (13g; the value mapping is the public
/// `scene::setEffectParam`). The old value is captured via `effectParamToJson` at
/// construction; undo writes it back (unknown names are rejected at construction).
class SetEffectParamCommand : public Command {
public:
    SetEffectParamCommand(const scene::Scene& scene, scene::Node* node, std::string paramName,
                          const io::Json& value);

    std::string name() const override { return "setEffectParam"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;
    bool toJson(io::Json& out) const override;

private:
    const scene::Scene* scene_;
    scene::Node* node_;
    std::string nodePath_;
    std::string paramName_;
    io::Json value_, oldValue_;
    bool applied_ = false;
};

/// @brief Which texture of a mesh entry a SetTextureCommand changes.
enum class TextureSlot { Albedo, NormalMap };

/// @brief Sets (or clears, with an empty path) the albedo texture or the normal map of one MeshEntry as ONE undoable
/// step. The command stores the file reference (`albedoTexturePath` / `normalMapPath`, saved with the scene) and the
/// GL texture the caller resolved from it (nullptr = data only: the path is kept, nothing is drawn). Entries that use
/// an explicit preset material (imported glTF) are refused: their textures belong to that material.
/// Replay record: `{"cmd":"setTexture","path":...,"mesh":0,"slot":"albedo|normal","texture":"file.png"}`; a replay has
/// no GL context and restores the reference only.
class SetTextureCommand : public Command {
public:
    SetTextureCommand(const scene::Scene& scene, scene::Node* node, std::size_t meshIndex, TextureSlot slot,
                      std::string texturePath, const fuhgl::Texture* texture);

    std::string name() const override { return "setTexture"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;
    bool toJson(io::Json& out) const override;

private:
    const scene::Scene* scene_;
    scene::Node* node_;
    std::size_t meshIndex_;
    TextureSlot slot_;
    std::string nodePath_;
    std::string path_, oldPath_;
    const fuhgl::Texture* texture_;
    const fuhgl::Texture* oldTexture_ = nullptr;
    bool applied_ = false;
};

/// @brief Applies an effect look (`scene::looks()`) to a node's effect stack as ONE undoable step: the look set is
/// reset and the look's switches and parameters are set (see scene/looks.hpp). Undo restores the whole effect
/// stack of the node. Replay record: `{"cmd":"applyLook","path":...,"look":"comic"}`.
class ApplyLookCommand : public Command {
public:
    ApplyLookCommand(const scene::Scene& scene, scene::Node* node, std::string lookName);

    std::string name() const override { return "applyLook"; }
    bool execute(std::string* err = nullptr) override;
    void undo() override;
    bool validate(std::string* err = nullptr) const override;
    bool toJson(io::Json& out) const override;

private:
    const scene::Scene* scene_;
    scene::Node* node_;
    std::string nodePath_;
    std::string look_;
    scene::Effects before_;
    bool applied_ = false;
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
