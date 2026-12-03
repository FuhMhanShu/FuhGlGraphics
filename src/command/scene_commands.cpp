/// @file scene_commands.cpp
/// @brief Phase 7 — implementation of the scene-graph commands (see the header).

#include <fuhglgraphics/command/scene_commands.hpp>

#include <fuhgl/math/quat.hpp>

namespace fuhglgraphics::command {

namespace {

io::Json stringJson(const std::string& s) {
    io::Json j;
    j.type = io::Json::Type::String;
    j.str = s;
    return j;
}

io::Json numJson(double v) {
    io::Json j;
    j.type = io::Json::Type::Number;
    j.number = v;
    return j;
}

io::Json vecJson(const fuhgl::math::Vec3& v) {
    io::Json j;
    j.type = io::Json::Type::Array;
    j.arr = {numJson(v.x), numJson(v.y), numJson(v.z)};
    return j;
}

io::Json quatJson(const fuhgl::math::Quat& q) {
    io::Json j;
    j.type = io::Json::Type::Array;
    j.arr = {numJson(q.x), numJson(q.y), numJson(q.z), numJson(q.w)};
    return j;
}

fuhgl::math::Vec3 vecFromJson(const io::Json& j, const fuhgl::math::Vec3& def) {
    if (j.type != io::Json::Type::Array || j.arr.size() < 3) return def;
    return {static_cast<float>(j.arr[0].asNumber(def.x)),
            static_cast<float>(j.arr[1].asNumber(def.y)),
            static_cast<float>(j.arr[2].asNumber(def.z))};
}

fuhgl::math::Quat quatFromJson(const io::Json& j, const fuhgl::math::Quat& def) {
    if (j.type != io::Json::Type::Array || j.arr.size() < 4) return def;
    return {static_cast<float>(j.arr[0].asNumber(def.x)),
            static_cast<float>(j.arr[1].asNumber(def.y)),
            static_cast<float>(j.arr[2].asNumber(def.z)),
            static_cast<float>(j.arr[3].asNumber(def.w))};
}

/// Appends the path of `node` below `root` to `out` (recursive; the root emits nothing).
void buildPath(const scene::Node& root, const scene::Node* node, std::string& out) {
    if (node == nullptr || node == &root) return;
    buildPath(root, node->parent(), out);
    if (!out.empty()) out += '/';
    out += node->name();
}

} // namespace

std::string nodePath(const scene::Scene& scene, const scene::Node* node) {
    std::string path;
    buildPath(scene.root(), node, path);
    return path;
}

scene::Node* findNodeByPath(scene::Scene& scene, const std::string& path) {
    scene::Node* current = &scene.root();
    std::size_t begin = 0;
    while (begin <= path.size() && current != nullptr) {
        if (begin > 0 && begin >= path.size()) break;
        const std::size_t end = path.find('/', begin);
        const std::string part =
            path.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
        if (!part.empty()) {
            scene::Node* next = nullptr;
            for (const std::unique_ptr<scene::Node>& child : current->children())
                if (child->name() == part) { next = child.get(); break; } // first match
            current = next;
        }
        if (end == std::string::npos) break;
        begin = end + 1;
    }
    return current;
}

// --- CreateNodeCommand -----------------------------------------------------------------------

CreateNodeCommand::CreateNodeCommand(const scene::Scene& scene, scene::Node* parent,
                                     std::string childName)
    : scene_(&scene), parent_(parent), childName_(std::move(childName)) {
    if (parent_ != nullptr) parentPath_ = nodePath(scene, parent_);
}

CreateNodeCommand::CreateNodeCommand(const scene::Scene& scene, scene::Node* parent,
                                     std::string childName, const fuhgl::math::Vec3& translation,
                                     const fuhgl::math::Quat& rotation,
                                     const fuhgl::math::Vec3& scale)
    : scene_(&scene), parent_(parent), childName_(std::move(childName)), translation_(translation),
      rotation_(rotation), scale_(scale), hasTrs_(true) {
    if (parent_ != nullptr) parentPath_ = nodePath(scene, parent_);
}

bool CreateNodeCommand::validate(std::string* err) const {
    if (parent_ == nullptr) {
        if (err) *err = "createNode: no parent node";
        return false;
    }
    if (childName_.empty()) {
        if (err) *err = "createNode: empty node name";
        return false;
    }
    return true;
}

bool CreateNodeCommand::execute(std::string* err) {
    if (created_ != nullptr) return true; // already created (idempotent)
    if (!validate(err)) return false;
    if (kept_) { // undo() kept the whole subtree alive — re-attach the SAME node
        created_ = kept_.get();
        parent_->addChild(std::move(kept_));
    } else {
        created_ = &parent_->createChild(childName_);
    }
    if (hasTrs_) { // idempotent: re-applied on the undo/redo re-attach path as well
        created_->translation = translation_;
        created_->rotation = rotation_;
        created_->scale = scale_;
    }
    return true;
}

void CreateNodeCommand::undo() {
    if (created_ == nullptr) return;
    kept_ = parent_->takeChild(created_); // the subtree stays alive for redo
    created_ = nullptr;
}

bool CreateNodeCommand::toJson(io::Json& out) const {
    if (scene_ == nullptr || parent_ == nullptr) return false;
    out = io::Json{};
    out.type = io::Json::Type::Object;
    out.obj["cmd"] = stringJson(name());
    out.obj["parent"] = stringJson(parentPath_);
    out.obj["name"] = stringJson(childName_);
    if (hasTrs_) {
        out.obj["t"] = vecJson(translation_);
        out.obj["r"] = quatJson(rotation_);
        out.obj["s"] = vecJson(scale_);
    }
    return true;
}

// --- DeleteNodeCommand ---------------------------------------------------------------------------

DeleteNodeCommand::DeleteNodeCommand(const scene::Scene& scene, scene::Node* node)
    : scene_(&scene), node_(node) {
    parent_ = node ? node->parent() : nullptr;
    if (node != nullptr) nodePath_ = nodePath(scene, node);
}

bool DeleteNodeCommand::validate(std::string* err) const {
    if (node_ == nullptr || parent_ == nullptr) {
        if (err) *err = "deleteNode: node is not attached";
        return false;
    }
    return true;
}

bool DeleteNodeCommand::execute(std::string* err) {
    if (taken_) return true; // already deleted (idempotent)
    if (!validate(err)) return false;
    taken_ = parent_->takeChild(node_); // the subtree stays alive for undo
    return taken_ != nullptr;
}

void DeleteNodeCommand::undo() {
    if (!taken_) return;
    parent_->addChild(std::move(taken_)); // the subtree comes back unchanged
}

bool DeleteNodeCommand::toJson(io::Json& out) const {
    if (scene_ == nullptr || node_ == nullptr) return false;
    out = io::Json{};
    out.type = io::Json::Type::Object;
    out.obj["cmd"] = stringJson(name());
    out.obj["path"] = stringJson(nodePath_);
    return true;
}

// --- SetTransformCommand ------------------------------------------------------------------------

SetTransformCommand::SetTransformCommand(const scene::Scene& scene, scene::Node* node,
                                         const fuhgl::math::Vec3& translation,
                                         const fuhgl::math::Quat& rotation,
                                         const fuhgl::math::Vec3& scale)
    : SetTransformCommand(scene, node, node->translation, node->rotation, node->scale, translation,
                          rotation, scale) {}

SetTransformCommand::SetTransformCommand(const scene::Scene& scene, scene::Node* node,
                                         const fuhgl::math::Vec3& beforeTranslation,
                                         const fuhgl::math::Quat& beforeRotation,
                                         const fuhgl::math::Vec3& beforeScale,
                                         const fuhgl::math::Vec3& translation,
                                         const fuhgl::math::Quat& rotation,
                                         const fuhgl::math::Vec3& scale)
    : scene_(&scene), node_(node), beforeTranslation_(beforeTranslation), translation_(translation),
      beforeRotation_(beforeRotation), rotation_(rotation), beforeScale_(beforeScale),
      scale_(scale) {
    if (node != nullptr) nodePath_ = nodePath(scene, node);
}

bool SetTransformCommand::validate(std::string* err) const {
    if (node_ == nullptr) {
        if (err) *err = "setTransform: no node";
        return false;
    }
    return true;
}

bool SetTransformCommand::execute(std::string* err) {
    if (!validate(err)) return false;
    node_->translation = translation_;
    node_->rotation = rotation_;
    node_->scale = scale_;
    applied_ = true;
    return true;
}

void SetTransformCommand::undo() {
    if (!applied_) return;
    node_->translation = beforeTranslation_;
    node_->rotation = beforeRotation_;
    node_->scale = beforeScale_;
    applied_ = false;
}

bool SetTransformCommand::toJson(io::Json& out) const {
    if (scene_ == nullptr || node_ == nullptr) return false;
    out = io::Json{};
    out.type = io::Json::Type::Object;
    out.obj["cmd"] = stringJson(name());
    out.obj["path"] = stringJson(nodePath_);
    out.obj["t"] = vecJson(translation_);
    out.obj["r"] = quatJson(rotation_);
    out.obj["s"] = vecJson(scale_);
    return true;
}

// --- JSON replay --------------------------------------------------------------------------------

std::unique_ptr<Command> createSceneCommand(scene::Scene& scene, const io::Json& spec,
                                            std::string* err) {
    const std::string cmd = spec.find("cmd") ? spec.at("cmd").asString() : std::string();
    const std::string path = spec.find("path") ? spec.at("path").asString() : std::string();
    const auto fail = [&](const std::string& what) {
        if (err) *err = what;
        return nullptr;
    };
    if (cmd == "createNode") {
        const std::string parentPath =
            spec.find("parent") ? spec.at("parent").asString() : std::string();
        const std::string childName = spec.find("name") ? spec.at("name").asString() : std::string();
        scene::Node* parent = findNodeByPath(scene, parentPath);
        if (parent == nullptr) return fail("createNode: parent path '" + parentPath + "' not found");
        if (childName.empty()) return fail("createNode: missing 'name'");
        if (spec.find("t") && spec.find("r") && spec.find("s")) { // optional initial TRS
            const fuhgl::math::Vec3 t = vecFromJson(spec.at("t"), fuhgl::math::Vec3{0.f, 0.f, 0.f});
            const fuhgl::math::Quat r =
                quatFromJson(spec.at("r"), fuhgl::math::Quat{0.f, 0.f, 0.f, 1.f});
            const fuhgl::math::Vec3 s = vecFromJson(spec.at("s"), fuhgl::math::Vec3{1.f, 1.f, 1.f});
            return std::make_unique<CreateNodeCommand>(scene, parent, childName, t, r, s);
        }
        return std::make_unique<CreateNodeCommand>(scene, parent, childName);
    }
    if (cmd == "deleteNode") {
        scene::Node* node = findNodeByPath(scene, path);
        if (node == nullptr || node == &scene.root())
            return fail("deleteNode: node path '" + path + "' not found");
        return std::make_unique<DeleteNodeCommand>(scene, node);
    }
    if (cmd == "setTransform") {
        scene::Node* node = findNodeByPath(scene, path);
        if (node == nullptr) return fail("setTransform: node path '" + path + "' not found");
        const fuhgl::math::Vec3 t =
            vecFromJson(spec.find("t") ? spec.at("t") : io::Json{}, node->translation);
        const fuhgl::math::Quat r =
            quatFromJson(spec.find("r") ? spec.at("r") : io::Json{}, node->rotation);
        const fuhgl::math::Vec3 s =
            vecFromJson(spec.find("s") ? spec.at("s") : io::Json{}, node->scale);
        return std::make_unique<SetTransformCommand>(scene, node, t, r, s);
    }
    return fail("unknown command '" + cmd + "'");
}

bool replaySceneCommands(CommandStack& stack, scene::Scene& scene,
                         const std::vector<io::Json>& commands, std::string* err) {
    for (std::size_t i = 0; i < commands.size(); ++i) {
        std::string fail;
        std::unique_ptr<Command> cmd = createSceneCommand(scene, commands[i], &fail);
        if (!cmd) {
            if (err) *err = "replay[" + std::to_string(i) + "]: " + fail;
            return false;
        }
        if (!stack.execute(std::move(cmd), &fail)) {
            if (err) *err = "replay[" + std::to_string(i) + "]: " + fail;
            return false;
        }
    }
    return true;
}

} // namespace fuhglgraphics::command
