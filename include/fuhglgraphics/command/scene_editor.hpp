#pragma once

/// @file scene_editor.hpp
/// @brief Phase 9 groundwork — the Qt-free editor core layer. A `SceneEditor` binds one
/// scene graph and routes **every** mutation through the command system (validate →
/// execute → push), so undo/redo, the audit log and the JSON replay come for free and
/// editor, MCP and AI share the exact same edit path (`AI → MCP → Command → Engine`).
/// The Qt widgets (`tools/asset_creator/`) and the later Qt-free editor 2.0 sit on top
/// of this layer; the core itself stays Qt-free.

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/scene/scene.hpp>

#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::command {

/// @brief One editing session over a scene graph: selection + undoable edit operations
/// + the reproducible edit log. Selection is addressed by *name path* and resolved
/// lazily, so no dangling node pointer is stored (paths survive undo/redo of the
/// commands that move whole subtrees).
class SceneEditor {
public:
    /// @brief Binds an existing scene (the caller keeps owning it — e.g. the
    /// renderer's or the host application's scene).
    explicit SceneEditor(scene::Scene& scene);

    scene::Scene& scene() { return *scene_; }
    CommandStack& commands() { return stack_; }
    const CommandStack& commands() const { return stack_; }

    /// --- selection (not undoable; addressed by name path, first match) ------------

    /// @brief Selects the node at `path` ("" = the scene root). The path is stored
    /// verbatim; `selected()` resolves it lazily and returns nullptr when it no longer
    /// exists (e.g. deleted — resolving again after an undo is handled naturally).
    void select(const std::string& path) { selectedPath_ = path; }
    void clearSelection() { selectedPath_.clear(); }
    const std::string& selectedPath() const { return selectedPath_; }
    /// @brief The selected node (nullptr when the stored path does not resolve).
    scene::Node* selected() const;

    /// --- undoable edit operations (all through the command stack) -------------------

    /// @brief Creates a child node under `parentPath` ("" = root) and selects it.
    /// Nullptr + `err` when the parent path does not exist or execution failed.
    scene::Node* createNode(const std::string& parentPath, const std::string& name,
                            std::string* err = nullptr);

    /// @brief Creates a child node with an initial transform (see CreateNodeCommand)
    /// and selects it.
    scene::Node* createNode(const std::string& parentPath, const std::string& name,
                            const fuhgl::math::Vec3& translation, const fuhgl::math::Quat& rotation,
                            const fuhgl::math::Vec3& scale, std::string* err = nullptr);

    /// @brief Deletes the node at `path` (the subtree stays alive inside the command).
    /// Clears the selection when the selected node itself is deleted.
    bool deleteNode(const std::string& path, std::string* err = nullptr);

    /// @brief Sets the local transform of the node at `path` (the before state is
    /// captured by the command at construction).
    bool setTransform(const std::string& path, const fuhgl::math::Vec3& translation,
                      const fuhgl::math::Quat& rotation, const fuhgl::math::Vec3& scale,
                      std::string* err = nullptr);

    /// @brief Extension point for further command sets (materials, effects, world
    /// edits): executes through the same stack, so validation, undo history and the
    /// log behave identically.
    bool executeCommand(std::unique_ptr<Command> cmd, std::string* err = nullptr) {
        return stack_.execute(std::move(cmd), err);
    }

    bool undo(std::string* err = nullptr) { return stack_.undo(err); }
    bool redo(std::string* err = nullptr) { return stack_.redo(err); }
    bool canUndo() const { return stack_.canUndo(); }
    bool canRedo() const { return stack_.canRedo(); }
    std::size_t depth() const { return stack_.depth(); }

    /// --- reproducible edit log ------------------------------------------------------

    /// @brief The executed commands as JSON replay records (the reproducible edit
    /// log). Non-serializable commands are skipped by the stack's replayLog().
    std::vector<io::Json> replayLog() const { return stack_.replayLog(); }

    /// @brief Replays a record list through this editor's stack (see
    /// replaySceneCommands()); false + `err` naming the failing entry on the first
    /// failure (the successfully replayed prefix stays).
    bool replay(const std::vector<io::Json>& records, std::string* err = nullptr) {
        return replaySceneCommands(stack_, *scene_, records, err);
    }

private:
    scene::Node* resolve(const std::string& path) const;

    scene::Scene* scene_;
    CommandStack stack_;
    std::string selectedPath_; ///< selection by name path (lazily resolved, undo-safe)
};

} // namespace fuhglgraphics::command
