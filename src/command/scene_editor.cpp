/// @file scene_editor.cpp
/// @brief Phase 9 groundwork — implementation of the Qt-free editor core layer
/// (see the header). Every mutation goes through the command stack; selection is a
/// lazily resolved name path so no node pointer is ever stored.

#include <fuhglgraphics/command/scene_editor.hpp>

namespace fuhglgraphics::command {

SceneEditor::SceneEditor(scene::Scene& scene) : scene_(&scene) {}

scene::Node* SceneEditor::resolve(const std::string& path) const {
    return findNodeByPath(*scene_, path);
}

scene::Node* SceneEditor::selected() const {
    if (selectedPath_.empty()) return &scene_->root();
    return resolve(selectedPath_);
}

scene::Node* SceneEditor::createNode(const std::string& parentPath, const std::string& name,
                                     std::string* err) {
    scene::Node* parent = parentPath.empty() ? &scene_->root() : resolve(parentPath);
    if (parent == nullptr) {
        if (err) *err = "createNode: parent path '" + parentPath + "' not found";
        return nullptr;
    }
    auto cmd = std::make_unique<CreateNodeCommand>(*scene_, parent, name);
    CreateNodeCommand* raw = cmd.get(); // the stack keeps the command (and the node) alive
    if (!stack_.execute(std::move(cmd), err)) return nullptr;
    scene::Node* created = raw->node();
    if (created != nullptr) select(nodePath(*scene_, created)); // editors select what they add
    return created;
}

scene::Node* SceneEditor::createNode(const std::string& parentPath, const std::string& name,
                                     const fuhgl::math::Vec3& translation,
                                     const fuhgl::math::Quat& rotation,
                                     const fuhgl::math::Vec3& scale, std::string* err) {
    scene::Node* parent = parentPath.empty() ? &scene_->root() : resolve(parentPath);
    if (parent == nullptr) {
        if (err) *err = "createNode: parent path '" + parentPath + "' not found";
        return nullptr;
    }
    auto cmd = std::make_unique<CreateNodeCommand>(*scene_, parent, name, translation, rotation, scale);
    CreateNodeCommand* raw = cmd.get();
    if (!stack_.execute(std::move(cmd), err)) return nullptr;
    scene::Node* created = raw->node();
    if (created != nullptr) select(nodePath(*scene_, created));
    return created;
}

bool SceneEditor::deleteNode(const std::string& path, std::string* err) {
    scene::Node* node = path.empty() ? nullptr : resolve(path);
    if (node == nullptr) {
        if (err) *err = "deleteNode: node path '" + path + "' not found";
        return false;
    }
    auto cmd = std::make_unique<DeleteNodeCommand>(*scene_, node);
    if (!stack_.execute(std::move(cmd), err)) return false;
    // the selection dies with the deleted subtree: clear when the selected path IS the
    // deleted node or lies inside it ("house/door" when "house" is deleted). Selecting
    // an ancestor or sibling is untouched; after an undo the selection stays cleared.
    if (selectedPath_ == path || selectedPath_.rfind(path + "/", 0) == 0) clearSelection();
    return true;
}

bool SceneEditor::setTransform(const std::string& path, const fuhgl::math::Vec3& translation,
                               const fuhgl::math::Quat& rotation, const fuhgl::math::Vec3& scale,
                               std::string* err) {
    scene::Node* node = resolve(path);
    if (node == nullptr) {
        if (err) *err = "setTransform: node path '" + path + "' not found";
        return false;
    }
    auto cmd = std::make_unique<SetTransformCommand>(*scene_, node, translation, rotation, scale);
    return stack_.execute(std::move(cmd), err);
}

} // namespace fuhglgraphics::command
