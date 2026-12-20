/// @file scene_commands.cpp
/// @brief Phase 7 — implementation of the scene-graph commands (see the header).

#include <fuhglgraphics/command/scene_commands.hpp>

#include <fuhgl/math/quat.hpp>

#include <fuhglgraphics/scene/looks.hpp>
#include <fuhglgraphics/scene/serialize.hpp>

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
        created_->touch();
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

// --- AttachSubtreeCommand ------------------------------------------------------------------------

AttachSubtreeCommand::AttachSubtreeCommand(const scene::Scene& scene, scene::Node* parent,
                                           std::unique_ptr<scene::Node> subtree)
    : parent_(parent), kept_(std::move(subtree)) {
    (void)scene;
    node_ = kept_.get();
}

bool AttachSubtreeCommand::validate(std::string* err) const {
    if (parent_ == nullptr) {
        if (err) *err = "attachSubtree: no parent node";
        return false;
    }
    if (node_ == nullptr) {
        if (err) *err = "attachSubtree: no subtree";
        return false;
    }
    return true;
}

bool AttachSubtreeCommand::execute(std::string* err) {
    if (attached_) return true; // idempotent
    if (!validate(err)) return false;
    if (!kept_) {
        if (err) *err = "attachSubtree: the subtree is gone";
        return false;
    }
    parent_->addChild(std::move(kept_));
    attached_ = true;
    return true;
}

void AttachSubtreeCommand::undo() {
    if (!attached_ || node_ == nullptr) return;
    kept_ = parent_->takeChild(node_); // stays alive for redo
    attached_ = false;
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
    node_->touch(); // B3c: incremental runtime view
    applied_ = true;
    return true;
}

void SetTransformCommand::undo() {
    if (!applied_) return;
    node_->translation = beforeTranslation_;
    node_->rotation = beforeRotation_;
    node_->scale = beforeScale_;
    node_->touch();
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
    if (cmd == "setMaterial") {
        scene::Node* node = findNodeByPath(scene, path);
        if (node == nullptr) return fail("setMaterial: node path '" + path + "' not found");
        const std::size_t meshIndex = static_cast<std::size_t>(
            spec.find("mesh") ? static_cast<long long>(spec.at("mesh").asNumber(0)) : 0);
        const fuhgl::math::Vec3 albedo =
            vecFromJson(spec.find("albedo") ? spec.at("albedo") : io::Json{}, {1.f, 1.f, 1.f});
        const fuhgl::math::Vec3 emissive =
            vecFromJson(spec.find("emissive") ? spec.at("emissive") : io::Json{}, {0.f, 0.f, 0.f});
        return std::make_unique<SetMaterialCommand>(
            scene, node, meshIndex, albedo,
            static_cast<float>(spec.find("metallic") ? spec.at("metallic").asNumber(0) : 0.0),
            static_cast<float>(spec.find("roughness") ? spec.at("roughness").asNumber(0.5) : 0.5),
            static_cast<float>(spec.find("ao") ? spec.at("ao").asNumber(1) : 1.0), emissive,
            static_cast<bool>(spec.find("albedo")), static_cast<bool>(spec.find("metallic")),
            static_cast<bool>(spec.find("roughness")), static_cast<bool>(spec.find("ao")),
            static_cast<bool>(spec.find("emissive")));
    }
    if (cmd == "setEffectEnabled" || cmd == "setEffectParam") {
        scene::Node* node = findNodeByPath(scene, path);
        if (node == nullptr) return fail(cmd + ": node path '" + path + "' not found");
        if (cmd == "setEffectEnabled") {
            const std::string effectName = spec.find("effect") ? spec.at("effect").asString() : "";
            render::Effect e;
            if (!render::effectFromName(effectName, e))
                return fail("setEffectEnabled: unknown effect '" + effectName + "'");
            return std::make_unique<SetEffectEnabledCommand>(
                scene, node, e,
                spec.find("enabled") ? spec.at("enabled").asBool(true) : true);
        }
        const std::string paramName = spec.find("name") ? spec.at("name").asString() : "";
        if (paramName.empty() || !spec.find("value"))
            return fail("setEffectParam: missing 'name'/'value'");
        return std::make_unique<SetEffectParamCommand>(scene, node, paramName, spec.at("value"));
    }
    if (cmd == "setTexture") {
        scene::Node* node = findNodeByPath(scene, path);
        if (node == nullptr) return fail("setTexture: node path '" + path + "' not found");
        const std::size_t meshIndex = static_cast<std::size_t>(
            spec.find("mesh") ? static_cast<long long>(spec.at("mesh").asNumber(0)) : 0);
        const std::string slot = spec.find("slot") ? spec.at("slot").asString() : "albedo";
        if (slot != "albedo" && slot != "normal") return fail("setTexture: slot must be albedo|normal");
        return std::make_unique<SetTextureCommand>(scene, node, meshIndex,
                                                   slot == "normal" ? TextureSlot::NormalMap : TextureSlot::Albedo,
                                                   spec.find("texture") ? spec.at("texture").asString() : "", nullptr);
    }
    if (cmd == "applyLook") {
        scene::Node* node = findNodeByPath(scene, path);
        if (node == nullptr) return fail("applyLook: node path '" + path + "' not found");
        return std::make_unique<ApplyLookCommand>(scene, node, spec.find("look") ? spec.at("look").asString() : "");
    }
    return fail("unknown command '" + cmd + "'");
}

// --- SetMaterialCommand --------------------------------------------------------------------

SetMaterialCommand::SetMaterialCommand(const scene::Scene& scene, scene::Node* node,
                                       std::size_t meshIndex, const fuhgl::math::Vec3& albedo,
                                       float metallic, float roughness, float ao,
                                       const fuhgl::math::Vec3& emissive, bool hasAlbedo,
                                       bool hasMetallic, bool hasRoughness, bool hasAo,
                                       bool hasEmissive)
    : scene_(&scene), node_(node), meshIndex_(meshIndex), oldAlbedo_{1.f, 1.f, 1.f}, albedo_(albedo),
      oldEmissive_{0.f, 0.f, 0.f}, emissive_(emissive), oldMetallic_(0.f), metallic_(metallic),
      oldRoughness_(0.5f), roughness_(roughness), oldAo_(1.f), ao_(ao), hasAlbedo_(hasAlbedo),
      hasMetallic_(hasMetallic), hasRoughness_(hasRoughness), hasAo_(hasAo),
      hasEmissive_(hasEmissive) {
    if (node != nullptr) nodePath_ = nodePath(scene, node);
    scene::MeshComponent* mc = node ? node->find<scene::MeshComponent>() : nullptr;
    if (mc && meshIndex_ < mc->meshes.size()) {
        const scene::MeshEntry& e = mc->meshes[meshIndex_];
        oldAlbedo_ = e.albedo;
        oldEmissive_ = e.emissive;
        oldMetallic_ = e.metallic;
        oldRoughness_ = e.roughness;
        oldAo_ = e.ao;
    }
}

bool SetMaterialCommand::validate(std::string* err) const {
    if (node_ == nullptr) {
        if (err) *err = "setMaterial: no node";
        return false;
    }
    scene::MeshComponent* mc = node_->find<scene::MeshComponent>();
    if (mc == nullptr || meshIndex_ >= mc->meshes.size()) {
        if (err) *err = "setMaterial: node has no MeshComponent / mesh index out of range";
        return false;
    }
    return true;
}

bool SetMaterialCommand::execute(std::string* err) {
    if (!validate(err)) return false;
    scene::MeshEntry& e = node_->find<scene::MeshComponent>()->meshes[meshIndex_];
    if (hasAlbedo_) e.albedo = albedo_;
    if (hasMetallic_) e.metallic = metallic_;
    if (hasRoughness_) e.roughness = roughness_;
    if (hasAo_) e.ao = ao_;
    if (hasEmissive_) e.emissive = emissive_;
    applied_ = true;
    return true;
}

void SetMaterialCommand::undo() {
    if (!applied_) return;
    scene::MeshEntry& e = node_->find<scene::MeshComponent>()->meshes[meshIndex_];
    e.albedo = oldAlbedo_;
    e.emissive = oldEmissive_;
    e.metallic = oldMetallic_;
    e.roughness = oldRoughness_;
    e.ao = oldAo_;
    applied_ = false;
}

bool SetMaterialCommand::toJson(io::Json& out) const {
    if (scene_ == nullptr || node_ == nullptr) return false;
    out = io::Json{};
    out.type = io::Json::Type::Object;
    out.obj["cmd"] = stringJson(name());
    out.obj["path"] = stringJson(nodePath_);
    out.obj["mesh"] = numJson(static_cast<double>(meshIndex_));
    if (hasAlbedo_) out.obj["albedo"] = vecJson(albedo_);
    if (hasMetallic_) out.obj["metallic"] = numJson(metallic_);
    if (hasRoughness_) out.obj["roughness"] = numJson(roughness_);
    if (hasAo_) out.obj["ao"] = numJson(ao_);
    if (hasEmissive_) out.obj["emissive"] = vecJson(emissive_);
    return true;
}

// --- SetEffectEnabledCommand -----------------------------------------------------------------

SetEffectEnabledCommand::SetEffectEnabledCommand(const scene::Scene& scene, scene::Node* node,
                                                 render::Effect effect, bool enabled)
    : scene_(&scene), node_(node), effect_(effect), enabled_(enabled) {
    if (node != nullptr) nodePath_ = nodePath(scene, node);
    if (node != nullptr) oldEnabled_ = node->effects.enabled(effect);
}

bool SetEffectEnabledCommand::validate(std::string* err) const {
    if (node_ == nullptr) {
        if (err) *err = "setEffectEnabled: no node";
        return false;
    }
    return true;
}

bool SetEffectEnabledCommand::execute(std::string* err) {
    if (!validate(err)) return false;
    if (enabled_) node_->effects.enable(effect_);
    else node_->effects.disable(effect_);
    applied_ = true;
    return true;
}

void SetEffectEnabledCommand::undo() {
    if (!applied_) return;
    if (oldEnabled_) node_->effects.enable(effect_);
    else node_->effects.disable(effect_);
    applied_ = false;
}

bool SetEffectEnabledCommand::toJson(io::Json& out) const {
    if (scene_ == nullptr || node_ == nullptr) return false;
    out = io::Json{};
    out.type = io::Json::Type::Object;
    out.obj["cmd"] = stringJson(name());
    out.obj["path"] = stringJson(nodePath_);
    out.obj["effect"] = stringJson(render::effectName(effect_));
    out.obj["enabled"] = io::Json{};
    out.obj["enabled"].type = io::Json::Type::Bool;
    out.obj["enabled"].boolean = enabled_;
    return true;
}

// --- SetEffectParamCommand -------------------------------------------------------------------

SetEffectParamCommand::SetEffectParamCommand(const scene::Scene& scene, scene::Node* node,
                                             std::string paramName, const io::Json& value)
    : scene_(&scene), node_(node), paramName_(std::move(paramName)), value_(value) {
    if (node != nullptr) {
        nodePath_ = nodePath(scene, node);
        oldValue_ = effectParamToJson(node->effects.params, paramName_); // Null when unknown
    }
}

bool SetEffectParamCommand::validate(std::string* err) const {
    if (node_ == nullptr) {
        if (err) *err = "setEffectParam: no node";
        return false;
    }
    if (oldValue_.isNull()) {
        if (err) *err = "setEffectParam: unknown parameter name '" + paramName_ + "'";
        return false;
    }
    return true;
}

bool SetEffectParamCommand::execute(std::string* err) {
    if (!validate(err)) return false;
    if (!setEffectParam(node_->effects.params, paramName_, value_, err)) return false;
    applied_ = true;
    return true;
}

void SetEffectParamCommand::undo() {
    if (!applied_) return;
    std::string err;
    setEffectParam(node_->effects.params, paramName_, oldValue_, &err);
    applied_ = false;
}

bool SetEffectParamCommand::toJson(io::Json& out) const {
    if (scene_ == nullptr || node_ == nullptr) return false;
    out = io::Json{};
    out.type = io::Json::Type::Object;
    out.obj["cmd"] = stringJson(name());
    out.obj["path"] = stringJson(nodePath_);
    out.obj["name"] = stringJson(paramName_);
    out.obj["value"] = value_;
    return true;
}

// --- SetTextureCommand -----------------------------------------------------------------------

SetTextureCommand::SetTextureCommand(const scene::Scene& scene, scene::Node* node, std::size_t meshIndex,
                                     TextureSlot slot, std::string texturePath, const fuhgl::Texture* texture)
    : scene_(&scene), node_(node), meshIndex_(meshIndex), slot_(slot), path_(std::move(texturePath)), texture_(texture) {
    if (node == nullptr) return;
    nodePath_ = nodePath(scene, node);
    if (const scene::MeshComponent* mc = node->find<scene::MeshComponent>(); mc && meshIndex < mc->meshes.size()) {
        const scene::MeshEntry& e = mc->meshes[meshIndex];
        oldPath_ = slot == TextureSlot::Albedo ? e.albedoTexturePath : e.normalMapPath;
        oldTexture_ = slot == TextureSlot::Albedo ? e.albedoTexture : e.normalMap;
    }
}

bool SetTextureCommand::validate(std::string* err) const {
    if (node_ == nullptr) {
        if (err) *err = "setTexture: no node";
        return false;
    }
    const scene::MeshComponent* mc = node_->find<scene::MeshComponent>();
    if (mc == nullptr || meshIndex_ >= mc->meshes.size()) {
        if (err) *err = "setTexture: node has no MeshComponent / mesh index out of range";
        return false;
    }
    if (mc->meshes[meshIndex_].material != nullptr) {
        if (err) *err = "setTexture: this mesh entry uses an imported material; its textures come from the source asset";
        return false;
    }
    return true;
}

bool SetTextureCommand::execute(std::string* err) {
    if (!validate(err)) return false;
    scene::MeshEntry& e = node_->find<scene::MeshComponent>()->meshes[meshIndex_];
    (slot_ == TextureSlot::Albedo ? e.albedoTexturePath : e.normalMapPath) = path_;
    (slot_ == TextureSlot::Albedo ? e.albedoTexture : e.normalMap) = path_.empty() ? nullptr : texture_;
    applied_ = true;
    return true;
}

void SetTextureCommand::undo() {
    if (!applied_) return;
    scene::MeshEntry& e = node_->find<scene::MeshComponent>()->meshes[meshIndex_];
    (slot_ == TextureSlot::Albedo ? e.albedoTexturePath : e.normalMapPath) = oldPath_;
    (slot_ == TextureSlot::Albedo ? e.albedoTexture : e.normalMap) = oldTexture_;
    applied_ = false;
}

bool SetTextureCommand::toJson(io::Json& out) const {
    if (scene_ == nullptr || node_ == nullptr) return false;
    out = io::Json{};
    out.type = io::Json::Type::Object;
    out.obj["cmd"] = stringJson(name());
    out.obj["path"] = stringJson(nodePath_);
    out.obj["mesh"] = numJson(static_cast<double>(meshIndex_));
    out.obj["slot"] = stringJson(slot_ == TextureSlot::Albedo ? "albedo" : "normal");
    out.obj["texture"] = stringJson(path_);
    return true;
}

// --- ApplyLookCommand ------------------------------------------------------------------------

ApplyLookCommand::ApplyLookCommand(const scene::Scene& scene, scene::Node* node, std::string lookName)
    : scene_(&scene), node_(node), look_(std::move(lookName)) {
    if (node != nullptr) {
        nodePath_ = nodePath(scene, node);
        before_ = node->effects;
    }
}

bool ApplyLookCommand::validate(std::string* err) const {
    if (node_ == nullptr) {
        if (err) *err = "applyLook: no node";
        return false;
    }
    if (scene::findLook(look_) == nullptr) {
        if (err) *err = "applyLook: unknown look '" + look_ + "'";
        return false;
    }
    return true;
}

bool ApplyLookCommand::execute(std::string* err) {
    if (!validate(err)) return false;
    if (!scene::applyLook(node_->effects, *scene::findLook(look_), err)) return false;
    applied_ = true;
    return true;
}

void ApplyLookCommand::undo() {
    if (!applied_) return;
    node_->effects = before_;
    applied_ = false;
}

bool ApplyLookCommand::toJson(io::Json& out) const {
    if (scene_ == nullptr || node_ == nullptr) return false;
    out = io::Json{};
    out.type = io::Json::Type::Object;
    out.obj["cmd"] = stringJson(name());
    out.obj["path"] = stringJson(nodePath_);
    out.obj["look"] = stringJson(look_);
    return true;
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
