// Editor core (Qt-free): EditorDocument, see editor/document.hpp.

#include <fuhglgraphics/editor/document.hpp>

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/command/scene_commands.hpp>

#include <fuhglgraphics/io/image.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/scene/serialize.hpp>
#include <fuhglgraphics/scene/solid_shapes.hpp>

#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/render/mesh.hpp>
#include <fuhgl/render/procedural.hpp>
#include <fuhgl/render/solid.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace fuhglgraphics::editor {

namespace {

fuhgl::math::Vec3 vec3Or(const io::Json& j, const fuhgl::math::Vec3& dflt) {
    if (j.type != io::Json::Type::Array || j.arr.size() < 3) return dflt;
    return {static_cast<float>(j.arr[0].asNumber(dflt.x)), static_cast<float>(j.arr[1].asNumber(dflt.y)),
            static_cast<float>(j.arr[2].asNumber(dflt.z))};
}

std::string baseName(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    std::string f = slash == std::string::npos ? path : path.substr(slash + 1);
    const std::size_t dot = f.find_last_of('.');
    if (dot != std::string::npos && dot > 0) f.erase(dot);
    return f;
}

io::Json numJ(double d) {
    io::Json v;
    v.type = io::Json::Type::Number;
    v.number = d;
    return v;
}
io::Json vec3J(const fuhgl::math::Vec3& v) {
    io::Json a;
    a.type = io::Json::Type::Array;
    a.arr = {numJ(v.x), numJ(v.y), numJ(v.z)};
    return a;
}
io::Json specBase(const char* shape, const fuhgl::math::Vec3& color) {
    io::Json j;
    j.type = io::Json::Type::Object;
    io::Json s;
    s.type = io::Json::Type::String;
    s.str = shape;
    j.obj["shape"] = s;
    j.obj["color"] = vec3J(color);
    return j;
}
io::Json boxSpec(const fuhgl::math::Vec3& he, const fuhgl::math::Vec3& color) {
    io::Json j = specBase("box", color);
    j.obj["halfExtents"] = vec3J(he);
    return j;
}
io::Json quadSpec(float halfSize, const fuhgl::math::Vec3& color) {
    io::Json j = specBase("quad", color);
    j.obj["halfSize"] = numJ(halfSize);
    return j;
}

} // namespace

EditorDocument::EditorDocument() : editor_(scene_) {
    editor_.commands().setLimit(100);
}

std::uint64_t EditorDocument::cmdRevision() const {
    const auto& log = editor_.commands().log();
    for (std::size_t i = log.size(); i-- > 0;)
        if (log[i].ok) return log[i].sequence + 1; // +1: sequence 0 is a valid first entry
    return 0;
}

std::uint64_t EditorDocument::revision() const {
    return base_ + (cmdRevision() - cmdAtReset_) + external_;
}

std::string EditorDocument::projectDir() const {
    if (projectPath_.empty()) return ".";
    const std::size_t slash = projectPath_.find_last_of("/\\");
    return slash == std::string::npos ? "." : projectPath_.substr(0, slash);
}

void EditorDocument::resetContent() {
    const std::uint64_t r = revision();
    scene_.root().clearChildren();
    scene_.root().effects = scene::Effects{}; // a new / opened document must not inherit the old effect stack
    meshArena_.clear();
    textures_.clear(); // the scene is empty and the command stack is cleared below: nothing points at them
    pickData_.clear();
    meshSpecs_.clear();
    animRest_.clear();
    animClip_.clear();
    animPaused_ = false;
    meshDataArena_.clear();
    gltfResources_.clear();
    activeWater_ = nullptr;
    worlds_.clear();
    lastWorld_.clear();
    simulation_ = world::WorldSimulation{};
    editor_.clearSelection();
    editor_.commands().clear();
    cmdAtReset_ = cmdRevision();
    external_ = 0;
    base_ = r + 1;
}

const fuhgl::Texture* EditorDocument::resolveTexture(const std::string& path, std::string* err) {
    const auto hit = textures_.find(path);
    if (hit != textures_.end()) return hit->second.get();
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (err) *err = "cannot open image: " + path;
        return nullptr;
    }
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    io::ImageData img;
    std::string derr;
    if (!io::decodeImage(bytes, img, &derr) || !img.valid()) {
        if (err) *err = "cannot decode image " + path + (derr.empty() ? "" : " (" + derr + ")") + " — PNG or JPEG expected";
        return nullptr;
    }
    fuhgl::render::procedural::Image pimg;
    pimg.width = img.width;
    pimg.height = img.height;
    pimg.rgba = std::move(img.rgba);
    auto tex = std::make_unique<fuhgl::Texture>(fuhgl::render::procedural::makeTexture(pimg, true)); // needs a GL context
    const fuhgl::Texture* raw = tex.get();
    textures_[path] = std::move(tex);
    return raw;
}

bool EditorDocument::newDocument(bool demo) {
    resetContent();
    projectPath_.clear();
    projectName_ = "untitled";
    if (demo) buildDemoScene();
    base_ += 1;
    markSaved();
    return true;
}

void EditorDocument::buildDemoScene() {
    scene::Node& root = scene_.root();
    root.effects.enable(render::Effect::Taa);
    root.effects.enable(render::Effect::Tonemap);
    root.effects.enable(render::Effect::Ibl);
    root.effects.enable(render::Effect::CsmShadows);
    root.effects.params.shadowCenter = {0.f, 2.f, 0.f};
    root.effects.params.shadowRadius = 30.f;

    auto addMesh = [this](fuhgl::render::MeshData data, io::Json spec) {
        auto mesh = std::make_unique<fuhgl::render::Mesh>();
        mesh->setMeshData(data);
        auto md = std::make_unique<fuhgl::render::MeshData>(std::move(data));
        pickData_[mesh.get()] = md.get();
        meshSpecs_[mesh.get()] = std::move(spec);
        meshDataArena_.push_back(std::move(md));
        fuhgl::render::Mesh* ptr = mesh.get();
        meshArena_.push_back(std::move(mesh));
        return ptr;
    };
    scene::Node& ground = root.createChild("ground");
    scene::MeshEntry& ge = ground.attach<scene::MeshComponent>().addMesh(addMesh(fuhgl::render::shapes::quadData(20.f, {0.32f, 0.34f, 0.36f}), quadSpec(20.f, {0.32f, 0.34f, 0.36f})));
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    ge.castShadow = false;
    ge.materialId = 1;

    scene::Node& hero = root.createChild("hero");
    hero.translation = {0.f, 0.6f, 0.f};
    scene::MeshEntry& he = hero.attach<scene::MeshComponent>().addMesh(addMesh(fuhgl::render::shapes::boxData({0.6f, 0.6f, 0.6f}, {0.85f, 0.55f, 0.25f}), boxSpec({0.6f, 0.6f, 0.6f}, {0.85f, 0.55f, 0.25f})));
    he.materialId = 2;
    bindPickData();

    scene::Node& sun = root.createChild("sun");
    sun.attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.6f, -0.8f, -0.4f}, {1.f, 0.9f, 0.75f}, 3.f);
}

std::unique_ptr<fuhgl::render::Mesh> EditorDocument::resolveShape(const io::Json& spec) {
    lastShapeError_.clear();
    if (spec.type != io::Json::Type::Object) return nullptr;
    const std::string shape = spec.at("shape").asString();
    const fuhgl::math::Vec3 color = vec3Or(spec.at("color"), {0.8f, 0.8f, 0.85f});
    fuhgl::render::MeshData data;
    if (shape == "box") {
        data = fuhgl::render::shapes::boxData(vec3Or(spec.at("halfExtents"), {0.5f, 0.5f, 0.5f}), color);
    } else if (shape == "quad") {
        data = fuhgl::render::shapes::quadData(static_cast<float>(spec.at("halfSize").asNumber(0.5)), color);
    } else if (shape == "sphere") {
        data = fuhgl::render::makeSphere(static_cast<float>(spec.at("radius").asNumber(1.0)))
                   ->buildMeshData(32, color, fuhgl::render::SolidUv::Spherical);
    } else if (scene::isSolidShape(shape)) { // cylinder | cone | torus | csg
        std::string serr;
        if (!scene::solidMeshDataFromSpec(spec, data, &serr)) {
            lastShapeError_ = serr;
            return nullptr;
        }
    } else {
        return nullptr;
    }
    auto mesh = std::make_unique<fuhgl::render::Mesh>();
    if (!mesh->create()) return nullptr;
    mesh->setMeshData(data);
    auto md = std::make_unique<fuhgl::render::MeshData>(std::move(data));
    pickData_[mesh.get()] = md.get();
    meshSpecs_[mesh.get()] = spec;
    meshDataArena_.push_back(std::move(md));
    return mesh;
}

const io::Json* EditorDocument::meshSpec(const fuhgl::render::Mesh* mesh) const {
    const auto it = meshSpecs_.find(mesh);
    return it == meshSpecs_.end() ? nullptr : &it->second;
}

static void bindPickRec(scene::Node& n, const std::map<const fuhgl::render::Mesh*, const fuhgl::render::MeshData*>& map) {
    if (auto* mc = n.find<scene::MeshComponent>())
        for (scene::MeshEntry& e : mc->meshes)
            if (!e.meshData && e.mesh) {
                auto it = map.find(e.mesh);
                if (it != map.end()) e.meshData = it->second;
            }
    for (const auto& ch : n.children()) bindPickRec(*ch, map);
}

bool EditorDocument::replaceShape(const std::string& nodePath, const io::Json& spec, std::string* err) {
    scene::Node* n = command::findNodeByPath(scene_, nodePath);
    scene::MeshComponent* mc = n ? n->find<scene::MeshComponent>() : nullptr;
    if (!mc || mc->meshes.empty()) {
        if (err) *err = "node has no mesh: " + nodePath;
        return false;
    }
    auto mesh = resolveShape(spec);
    if (!mesh) {
        if (err) *err = lastShapeError_.empty() ? std::string("shape could not be built") : lastShapeError_;
        return false;
    }
    fuhgl::render::Mesh* newMesh = mesh.get();
    const fuhgl::render::MeshData* newData = pickData_[newMesh];
    fuhgl::render::Mesh* oldMesh = mc->meshes[0].mesh;
    const fuhgl::render::MeshData* oldData = mc->meshes[0].meshData;
    meshArena_.push_back(std::move(mesh));
    const auto assign = [this, nodePath](fuhgl::render::Mesh* m, const fuhgl::render::MeshData* d) {
        scene::Node* node = command::findNodeByPath(scene_, nodePath);
        scene::MeshComponent* c = node ? node->find<scene::MeshComponent>() : nullptr;
        if (!c || c->meshes.empty()) return false;
        c->meshes[0].mesh = m;
        c->meshes[0].meshData = d;
        return true;
    };
    return editor_.commands().execute(
        std::make_unique<command::LambdaCommand>(
            "replaceShape", [assign, newMesh, newData](std::string*) { return assign(newMesh, newData); },
            [assign, oldMesh, oldData]() { assign(oldMesh, oldData); }),
        err);
}

void EditorDocument::bindPickData() {
    if (!pickData_.empty()) bindPickRec(scene_.root(), pickData_);
}

bool EditorDocument::open(const std::string& path, std::string* err) {
    std::ifstream f(path);
    if (!f) {
        if (err) *err = "cannot read " + path;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    io::Json j;
    std::string perr;
    if (!io::parseJson(ss.str(), j, &perr)) {
        if (err) *err = "JSON parse error: " + perr;
        return false;
    }
    const io::Json* sceneJson = j.find("scene");
    if (!sceneJson || !sceneJson->isObject()) {
        if (err) *err = "not a .fasset file (missing \"scene\")";
        return false;
    }
    resetContent();
    std::string serr;
    if (!scene::sceneFromJson(scene_, *sceneJson, [this](const io::Json& spec) { return resolveShape(spec); }, meshArena_, &serr,
                              [this](const std::string& p) { return resolveTexture(p, nullptr); })) {
        if (err) *err = "scene load failed: " + serr;
        return false;
    }
    bindPickData();
    projectPath_ = path;
    projectName_ = baseName(path);
    std::string cerr;
    assetCache_.open(projectDir() + "/.cache", &cerr);
    base_ += 1;
    markSaved();
    return true;
}

bool EditorDocument::save(const std::string& path, std::string* err) {
    io::Json j;
    j.type = io::Json::Type::Object;
    auto str = [](const std::string& s) {
        io::Json v;
        v.type = io::Json::Type::String;
        v.str = s;
        return v;
    };
    auto num = [](double d) {
        io::Json v;
        v.type = io::Json::Type::Number;
        v.number = d;
        return v;
    };
    j.obj["format"] = str("fuhglgraphics-asset");
    j.obj["version"] = num(1);
    j.obj["name"] = str(baseName(path));
    j.obj["scene"] = scene::sceneToJson(scene_, [this](const fuhgl::render::Mesh* m) {
        const auto it = meshSpecs_.find(m);
        return it == meshSpecs_.end() ? io::Json{} : it->second;
    });
    std::string werr;
    if (!io::writeJsonFile(path, j, &werr)) {
        if (err) *err = werr;
        return false;
    }
    projectPath_ = path;
    projectName_ = baseName(path);
    std::string cerr;
    assetCache_.open(projectDir() + "/.cache", &cerr);
    markSaved();
    return true;
}

bool EditorDocument::loadGltf(const std::string& path, scene::Node* parent, std::string* err) {
    io::GltfAsset asset;
    std::string lerr;
    if (!io::loadGltf(path, asset, &lerr)) {
        if (err) *err = "glTF load failed: " + lerr;
        return false;
    }
    auto gpu = std::make_unique<io::GltfGpuResources>();
    io::GltfGpuResources* gpuPtr = gpu.get();
    std::string ierr;
    if (!io::instantiateGltf(asset, scene_, *gpuPtr, parent ? parent : &scene_.root(), &ierr)) {
        if (err) *err = "glTF instantiate failed: " + ierr;
        return false;
    }
    std::string cacheErr, cached;
    if (assetCache_.isOpen()) assetCache_.put(path, cached, &cacheErr);
    gltfResources_.push_back(std::move(gpu));
    markChanged();
    return true;
}

// ------------------------------------------------------------------------------ animation

std::vector<std::string> EditorDocument::animationClips() const {
    std::vector<std::string> names;
    for (const auto& res : gltfResources_)
        for (const anim::AnimationClip& c : res->player.clips())
            if (std::find(names.begin(), names.end(), c.name) == names.end()) names.push_back(c.name);
    std::sort(names.begin(), names.end());
    return names;
}

bool EditorDocument::playAnimation(const std::string& clip, anim::LoopMode loop, float speed) {
    bool any = false;
    for (auto& res : gltfResources_) {
        if (res->player.clip(clip)) {
            if (animRest_.empty() || !animationPlaying()) {
                // capture the rest pose of this asset's nodes once (restored on stop)
                for (scene::Node* n : res->nodePtrs)
                    if (n) animRest_.push_back({n, n->translation, n->rotation, n->scale});
            }
            any = res->player.play(clip, loop, speed) || any;
        } else {
            res->player.stop();
        }
    }
    if (!any) return false;
    animClip_ = clip;
    animPaused_ = false;
    return true;
}

void EditorDocument::stopAnimation() {
    for (auto& res : gltfResources_) res->player.stop();
    for (const RestTrs& r : animRest_) {
        r.node->translation = r.t;
        r.node->rotation = r.r;
        r.node->scale = r.s;
    }
    scene_.updateWorldTransforms();
    for (auto& res : gltfResources_) skinAsset(*res);
    animRest_.clear();
    animClip_.clear();
    animPaused_ = false;
}

float EditorDocument::animationTime() const {
    for (const auto& res : gltfResources_)
        if (res->player.isPlaying()) return res->player.time();
    return 0.f;
}

void EditorDocument::skinAsset(io::GltfGpuResources& res) {
    for (std::size_t si = 0; si < res.skeletons.size(); ++si) {
        anim::Skeleton& sk = res.skeletons[si];
        std::vector<const scene::Node*> joints;
        joints.reserve(sk.jointNodes.size());
        for (int j : sk.jointNodes)
            joints.push_back(j >= 0 && static_cast<std::size_t>(j) < res.nodePtrs.size() ? res.nodePtrs[static_cast<std::size_t>(j)] : nullptr);
        sk.updatePalette(joints);
    }
    for (auto& sm : res.skinnedMeshes) {
        if (sm.skin < 0 || static_cast<std::size_t>(sm.skin) >= res.skeletons.size()) continue;
        const anim::Skeleton& sk = res.skeletons[static_cast<std::size_t>(sm.skin)];
        if (sm.gpuSkin) {
            sm.gpuSkin->uploadPalette(sk.palette);
            continue;
        }
        if (sm.node < 0 || static_cast<std::size_t>(sm.node) >= res.nodePtrs.size() || !res.nodePtrs[static_cast<std::size_t>(sm.node)]) continue;
        scene::MeshComponent* mc = res.nodePtrs[static_cast<std::size_t>(sm.node)]->find<scene::MeshComponent>();
        if (!mc || sm.primitive >= mc->meshes.size() || !mc->meshes[sm.primitive].mesh) continue;
        fuhgl::render::MeshData out;
        anim::skinMeshCpu(sm.base, sm.weights, sk.palette, out);
        mc->meshes[sm.primitive].mesh->setMeshData(out);
    }
}

void EditorDocument::tickAnimation(float dt) {
    if (animClip_.empty() || animPaused_) return;
    bool moved = false;
    for (auto& res : gltfResources_) {
        if (!res->player.isPlaying()) continue;
        res->player.update(dt);
        std::map<std::string, scene::Node*> byName;
        for (scene::Node* n : res->nodePtrs)
            if (n) byName[n->name()] = n;
        res->player.applyTo(byName);
        moved = true;
    }
    if (!moved) return;
    scene_.updateWorldTransforms();
    for (auto& res : gltfResources_)
        if (res->player.isPlaying()) skinAsset(*res);
}

namespace {
/// First water surface in the scene (pre-order), nullptr when there is none. Looked up on every
/// tool host so that water_get_params / water_set_params keep working after water_add_to_scene
/// (each tool call gets a fresh host) and never see a surface that undo or delete has destroyed.
water::WaterSurface* findWaterSurface(scene::Node& n) {
    if (auto* w = n.find<scene::WaterComponent>()) return &w->surface;
    for (const auto& c : n.children())
        if (water::WaterSurface* s = findWaterSurface(*c)) return s;
    return nullptr;
}
} // namespace

namespace {
weather::WeatherSystem* findWeather(scene::Node& n) {
    if (auto* w = n.find<scene::WeatherComponent>()) return &w->system;
    for (const auto& c : n.children())
        if (weather::WeatherSystem* s = findWeather(*c)) return s;
    return nullptr;
}
} // namespace

weather::WeatherSystem* EditorDocument::weatherSystem() { return findWeather(scene_.root()); }

std::shared_ptr<const procedural::GeneratedWorld> EditorDocument::world(const std::string& node) const {
    const auto it = worlds_.find(node);
    return it == worlds_.end() ? nullptr : it->second;
}

mcp::ToolHost EditorDocument::makeToolHost() {
    mcp::ToolHost host;
    host.scene = &scene_;
    host.effects = &scene_.root().effects;
    host.commands = &editor_.commands(); // scene tools run as undoable commands
    activeWater_ = findWaterSurface(scene_.root());
    host.water = activeWater_;
    host.weather = findWeather(scene_.root()); // weather_get / weather_set follow the scene's WeatherComponent
    host.simulation = &simulation_;            // sim_* tools; the grid starts with sim_init
    host.worldPublish = [this](const std::string& node, std::shared_ptr<const procedural::GeneratedWorld> w) {
        worlds_[node] = std::move(w);
        lastWorld_ = node;
    };
    host.worldLookup = [this](const std::string& node) { return world(node); };
    host.meshArena = &meshArena_;
    host.meshDataArena = &meshDataArena_;
    host.meshResolver = [this](const io::Json& spec) { return resolveShape(spec); };
    host.textureResolver = [this](const std::string& path, std::string* e) { return resolveTexture(path, e); };
    host.meshDataResolver = [](const fuhgl::render::MeshData& md) {
        auto m = std::make_unique<fuhgl::render::Mesh>();
        m->setMeshData(md); // needs a current GL context
        return m;
    };
    host.waterCreate = [](water::WaterSurface& s, int resolution, float size) {
        return s.create(resolution, size); // needs a current GL context
    };
    const auto v = fuhgl::gl::version();
    host.glMajor = v.major;
    host.glMinor = v.minor;
    return host;
}

} // namespace fuhglgraphics::editor
