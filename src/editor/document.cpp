// Editor core (Qt-free): EditorDocument, see editor/document.hpp.

#include <fuhglgraphics/editor/document.hpp>

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/scene/serialize.hpp>

#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/render/mesh.hpp>
#include <fuhgl/render/solid.hpp>

#include <fstream>
#include <sstream>

namespace fuhglgraphics::editor {

namespace {

/// Shape-spec resolver for the MCP scene_add_shape tool: box/quad via scene::defaultShapeResolver,
/// sphere via fuhgl::render::makeSphere. Needs a current GL context (creates real GL meshes).
std::unique_ptr<fuhgl::render::Mesh> shapeResolver(const io::Json& spec) {
    if (spec.at("shape").asString() == "sphere") {
        const float radius = static_cast<float>(spec.at("radius").asNumber(1.0));
        const io::Json& c = spec.at("color");
        const fuhgl::math::Vec3 color{static_cast<float>(c.arr.size() > 0 ? c.arr[0].asNumber(0.8) : 0.8),
                                      static_cast<float>(c.arr.size() > 1 ? c.arr[1].asNumber(0.8) : 0.8),
                                      static_cast<float>(c.arr.size() > 2 ? c.arr[2].asNumber(0.85) : 0.85)};
        return std::make_unique<fuhgl::render::Mesh>(
            fuhgl::render::makeSphere(radius)->buildMesh(32, color, fuhgl::render::SolidUv::Spherical));
    }
    return scene::defaultShapeResolver(spec);
}

std::string baseName(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    std::string f = slash == std::string::npos ? path : path.substr(slash + 1);
    const std::size_t dot = f.find_last_of('.');
    if (dot != std::string::npos && dot > 0) f.erase(dot);
    return f;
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
    meshArena_.clear();
    meshDataArena_.clear();
    gltfResources_.clear();
    activeWater_ = nullptr;
    editor_.clearSelection();
    editor_.commands().clear();
    cmdAtReset_ = cmdRevision();
    external_ = 0;
    base_ = r + 1;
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

    auto groundMesh = std::make_unique<fuhgl::render::Mesh>();
    fuhgl::render::shapes::quad(*groundMesh, 20.f, {0.32f, 0.34f, 0.36f});
    fuhgl::render::Mesh* groundPtr = groundMesh.get();
    meshArena_.push_back(std::move(groundMesh));
    scene::Node& ground = root.createChild("ground");
    scene::MeshEntry& ge = ground.attach<scene::MeshComponent>().addMesh(groundPtr);
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    ge.castShadow = false;
    ge.materialId = 1;

    auto boxMesh = std::make_unique<fuhgl::render::Mesh>();
    fuhgl::render::shapes::box(*boxMesh, {0.6f, 0.6f, 0.6f}, {0.85f, 0.55f, 0.25f});
    fuhgl::render::Mesh* boxPtr = boxMesh.get();
    meshArena_.push_back(std::move(boxMesh));
    scene::Node& hero = root.createChild("hero");
    hero.translation = {0.f, 0.6f, 0.f};
    scene::MeshEntry& he = hero.attach<scene::MeshComponent>().addMesh(boxPtr);
    he.materialId = 2;

    scene::Node& sun = root.createChild("sun");
    sun.attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.6f, -0.8f, -0.4f}, {1.f, 0.9f, 0.75f}, 3.f);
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
    if (!scene::sceneFromJson(scene_, *sceneJson, &shapeResolver, meshArena_, &serr)) {
        if (err) *err = "scene load failed: " + serr;
        return false;
    }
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
    j.obj["scene"] = scene::sceneToJson(scene_);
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

mcp::ToolHost EditorDocument::makeToolHost() {
    mcp::ToolHost host;
    host.scene = &scene_;
    host.effects = &scene_.root().effects;
    host.commands = &editor_.commands(); // scene tools run as undoable commands
    host.water = activeWater_;
    host.meshArena = &meshArena_;
    host.meshDataArena = &meshDataArena_;
    host.meshResolver = &shapeResolver;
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
