// WG1b: reference scenes in the browser (Emscripten / WebGL 2), rendered by the G3
// DeferredRenderer on FuhGLCore's web SDK. One scene per page load, chosen with ?scene=:
//
//   terrain    G20 TerrainComponent (LOD levels) + crates + 600 rocks in an InstanceBatch
//              (CPU frustum culling: WebGL 2 has no compute shaders), sun with CSM shadows
//   dungeon    PA-1b generateDungeonLevel: architecture, period props, point lights
//   character  a generated human (humangen) walking in place: gait pose -> rig -> CPU skinning
//              every frame (anim::skinMeshCpu; anim::GpuSkinner would work too)
//   props      a lineup of generated medieval props with their light hints
//
// "?gbuffer=4" additionally forces the WG1a G-buffer fallback (two geometry passes).
// At frame 16 the page checks the image and writes the result to document.documentElement.dataset
// (result, scene, glError, meanLum, coverage, buildMs, firstImageMs, gbufferPasses, and per scene
// lodLevel / visibleInstances / skinDelta / items / lights); tests/web/scenes-smoke.mjs reads it.
#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/creature_rig.hpp>
#include <fuhglgraphics/procedural/dungeon_level.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/medieval_props.hpp>

#include <fuhgl/app.hpp>
#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include <fuhgl/gl/error.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/skybox.hpp>

#include "../web_capture.hpp"

#include <emscripten.h>
#include <fuhgl/gl/state.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace gr = fuhglgraphics::render;
namespace pg = fuhglgraphics::procedural;
namespace fm = fuhgl::math;
using fm::Mat4;
using fm::Vec3;

void setData(const char* key, const std::string& value) {
    EM_ASM({ document.documentElement.dataset[UTF8ToString($0)] = UTF8ToString($1); }, key, value.c_str());
}
void status(const char* result, const std::string& text) {
    setData("result", result);
    EM_ASM({ document.getElementById('status').textContent = UTF8ToString($0); }, text.c_str());
}
std::string queryParam(const char* name) {
    char* v = static_cast<char*>(EM_ASM_PTR({
        const v = new URLSearchParams(location.search).get(UTF8ToString($0)) || '';
        return stringToNewUTF8(v);
    }, name));
    std::string s = v ? v : "";
    free(v);
    return s;
}
void aim(fuhgl::FirstPersonCamera& cam, Vec3 eye, Vec3 target) {
    cam.position = eye;
    const Vec3 d = fm::normalize(target - eye);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);
}

// Meshes, materials and draw items of one scene (stable addresses: deques).
struct Scene {
    std::string name;
    std::deque<fuhgl::render::Mesh> meshes;
    std::deque<fuhgl::render::Material> materials;
    fuhgl::render::SceneView view;
    std::vector<std::uint32_t> materialIds;
    std::vector<gr::InstanceBatch*> batches;
    fuhgl::FirstPersonCamera camera;
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    float minMeanLum = 35.f; // dungeons are darker than daylight scenes
    virtual ~Scene() = default;
    virtual bool build(gr::DeferredRenderer& r) = 0;
    /// per frame: animation and camera; t in seconds since the first frame
    virtual void update(float t) { (void)t; }
    /// scene-specific numbers for the dataset; returns a failure text or ""
    virtual std::string check() { return {}; }

    const fuhgl::render::Material* material(Vec3 albedo, float metallic, float roughness, Vec3 emissive = {}) {
        materials.push_back(fuhgl::render::materials::pbr(albedo, metallic, roughness));
        materials.back().emissive = emissive;
        return &materials.back();
    }
    fuhgl::render::Mesh* mesh(const fuhgl::render::MeshData& data, const Mat4& model,
                              const fuhgl::render::Material* mat, std::uint32_t id, bool fit = true) {
        if (data.indices.empty()) return nullptr;
        meshes.emplace_back();
        meshes.back().setMeshData(data);
        view.items.push_back({&meshes.back(), mat, model});
        materialIds.push_back(id);
        if (fit)
            for (std::size_t i = 0; i < data.vertices.size(); i += fuhgl::render::MeshData::kFloatsPerVertex) {
                const fm::Vec4 w = model * fm::Vec4{data.vertices[i], data.vertices[i + 1], data.vertices[i + 2], 1.f};
                lo = {std::min(lo.x, w.x), std::min(lo.y, w.y), std::min(lo.z, w.z)};
                hi = {std::max(hi.x, w.x), std::max(hi.y, w.y), std::max(hi.z, w.z)};
            }
        return &meshes.back();
    }
    /// every part/slot of a prop asset (LOD 0) at `model`; light hints become point lights
    void prop(const pg::PropAsset& p, const Mat4& model, std::uint32_t id, float lightScale) {
        for (const auto& part : p.parts) {
            const auto& slots = part.lods.front().slots;
            for (std::size_t s = 0; s < slots.size() && s < p.materials.size(); ++s) {
                const auto& m = p.materials[s];
                mesh(slots[s], model * fm::translate(part.pivot), material({1, 1, 1}, m.metallic, m.roughness, m.emissive * .45f),
                     id);
            }
        }
        for (const auto& l : p.lights) {
            const fm::Vec4 w = model * fm::Vec4{l.position.x, l.position.y, l.position.z, 1.f};
            view.lights.push_back(fuhgl::render::Light::point({w.x, w.y, w.z}, l.color, l.intensity * lightScale, l.radius));
        }
    }
};

// --- terrain: LOD heightmap, crates, an instance batch of rocks (CPU culling) ---------------
struct TerrainScene : Scene {
    fuhglgraphics::scene::Scene graph;
    fuhglgraphics::scene::TerrainComponent* terrain = nullptr;
    fuhgl::render::Mesh rock, crate;
    gr::InstanceBatch rocks;
    std::vector<Mat4> rockWorld;
    fuhglgraphics::scene::FrameData frame;
    int lodLevel = -1;
    bool build(gr::DeferredRenderer& r) override {
        terrain = &graph.root().createChild("terrain").attach<fuhglgraphics::scene::TerrainComponent>();
        terrain->levels = 4;
        terrain->fovYDeg = 55.f;
        terrain->customDistances = {60.f, 150.f, 300.f};
        terrain->albedo = {0.55f, 0.62f, 0.42f};
        if (!terrain->create(160, 160, 160.f, 160.f, 12.f)) return false;
        fuhgl::render::shapes::box(crate, {0.8f, 0.8f, 0.8f}, {1, 1, 1});
        const fm::Vec2 spots[5] = {{-8.f, -6.f}, {6.f, -10.f}, {12.f, 4.f}, {-14.f, 8.f}, {0.f, -18.f}};
        const Vec3 colors[5] = {{0.8f, 0.45f, 0.2f}, {0.25f, 0.55f, 0.8f}, {0.3f, 0.75f, 0.35f},
                                {0.75f, 0.3f, 0.6f}, {0.85f, 0.8f, 0.3f}};
        for (int i = 0; i < 5; ++i) {
            auto& n = graph.root().createChild("crate" + std::to_string(i));
            n.translation = {spots[i].x, terrain->heightAt(spots[i].x, spots[i].y) + 0.8f, spots[i].y};
            auto& e = n.attach<fuhglgraphics::scene::MeshComponent>().addMesh(&crate);
            e.albedo = colors[i];
            e.roughness = 0.6f;
            e.materialId = static_cast<std::uint32_t>(10 + i);
        }
        graph.root().createChild("sun").attach<fuhglgraphics::scene::LightComponent>().light =
            fuhgl::render::Light::directional(fm::normalize(Vec3{-0.5f, -0.7f, -0.4f}), {1.0f, 0.92f, 0.78f}, 3.0f);
        // 600 rocks scattered over the terrain, culled on the CPU every frame
        fuhgl::render::shapes::box(rock, {0.5f, 0.35f, 0.45f}, {0.52f, 0.5f, 0.47f});
        unsigned state = 12345u;
        auto rnd = [&]() { state = state * 1664525u + 1013904223u; return static_cast<float>(state >> 8) / 16777216.f; };
        for (int i = 0; i < 600; ++i) {
            const float x = (rnd() - 0.5f) * 150.f, z = (rnd() - 0.5f) * 150.f, s = 0.5f + 1.5f * rnd();
            rockWorld.push_back(fm::translate({x, terrain->heightAt(x, z) + 0.2f * s, z}) * fm::rotate(rnd() * 6.28f, {0, 1, 0}) *
                                fm::scale({s, s, s}));
        }
        if (!rocks.create(rock, static_cast<int>(rockWorld.size()), /*allowGpu=*/false)) return false;
        rocks.setTransforms(rockWorld.data(), static_cast<int>(rockWorld.size()));
        rocks.material = material({0.52f, 0.5f, 0.47f}, 0.f, 0.9f);
        rocks.materialId = 20;
        batches.push_back(&rocks);
        r.setInstanceBatches(&batches);
        r.enableCsmShadows(1024, 3);
        r.setShadowSceneBounds({0.f, 4.f, 0.f}, 60.f);
        r.setShadowZRange(0.5f, 200.f);
        return true;
    }
    void update(float t) override {
        const float a = 0.35f + t * 0.05f;
        const Vec3 eye{std::sin(a) * 48.f, 0.f, std::cos(a) * 48.f};
        aim(camera, {eye.x, terrain->heightAt(eye.x, eye.z) + 9.f, eye.z}, {0.f, 3.f, 0.f});
        frame = fuhglgraphics::scene::FrameData{};
        graph.fillFrame(frame, &camera, 0, 0);
        view.items = frame.view.items;
        view.lights = frame.view.lights;
        view.lodEnabled = true;
        materialIds = frame.materialIds;
    }
    std::string check() override {
        lodLevel = view.lastLodLevel;
        setData("lodLevel", std::to_string(lodLevel));
        const int visible = rocks.visibleCount();
        setData("visibleInstances", std::to_string(visible) + "/" + std::to_string(rocks.instanceCount()));
        if (rocks.path() != gr::InstanceBatch::Path::Cpu) return "rocks not on the CPU culling path";
        if (visible <= 0 || visible >= rocks.instanceCount()) return "CPU culling kept " + std::to_string(visible) + " rocks";
        return {};
    }
};

// --- dungeon: generated level, period props, point lights ------------------------------------
struct DungeonScene : Scene {
    pg::DungeonLevel level;
    Vec3 center;
    float radius = 20.f;
    bool build(gr::DeferredRenderer& r) override {
        minMeanLum = 20.f;
        pg::DungeonLevelParams params;
        params.roomCount = 6;
        std::string error;
        if (!pg::generateDungeonLevel(params, level, &error)) {
            std::fprintf(stderr, "generateDungeonLevel: %s\n", error.c_str());
            return false;
        }
        const Mat4 id{};
        mesh(level.floors, id, material({1, 1, 1}, 0.f, 0.9f), 1);
        mesh(level.walls, id, material({1, 1, 1}, 0.f, 0.85f), 2);
        mesh(level.trim, id, material({1, 1, 1}, 0.f, 0.7f), 3);
        for (const auto& pl : level.props) {
            pg::PropAsset prop;
            if (!pg::generatePlacedProp(pl, prop, 1, &error)) continue;
            Scene::prop(prop, fm::translate(pl.position) * fm::rotate(pl.yaw, Vec3{0, 1, 0}), 4, 0.f);
        }
        view.lights.push_back(fuhgl::render::Light::directional({-0.45f, -1.f, -0.6f}, {1.f, 0.93f, 0.8f}, 1.2f));
        view.lights.push_back(fuhgl::render::Light::directional({0.6f, -0.4f, 0.5f}, {0.55f, 0.62f, 0.75f}, 0.4f));
        for (const auto& l : level.lights)
            view.lights.push_back(fuhgl::render::Light::point(l.position, l.color, l.intensity * 0.9f, l.radius * 1.3f));
        center = (lo + hi) * 0.5f;
        radius = std::max(hi.x - lo.x, hi.z - lo.z) * 0.5f;
        r.lighting.clusteredLights = true; // P4: more than 64 lights (WebGL 2: texture-based clusters)
        return true;
    }
    void update(float t) override {
        const float a = 0.62f + t * 0.04f;
        const float d = radius * 1.25f;
        aim(camera, center + Vec3{std::sin(a) * d * 0.7f, d * 0.95f, std::cos(a) * d * 0.7f}, center);
    }
    std::string check() override {
        setData("items", std::to_string(view.items.size()));
        setData("lights", std::to_string(view.lights.size()));
        if (level.props.empty()) return "dungeon without props";
        return {};
    }
};

// --- character: generated human walking in place, CPU skinning ------------------------------
struct CharacterScene : Scene {
    pg::Skeleton skel;
    pg::CreatureRig rig;
    pg::Gait gait;
    fuhgl::render::MeshData bind, skinned;
    fuhglgraphics::anim::SkinWeights skin;
    fuhgl::render::Mesh* body = nullptr;
    float maxDelta = 0.f;
    std::vector<float> firstPose;
    bool build(gr::DeferredRenderer& r) override {
        pg::HumanTraits traits;
        traits.sex = pg::Sex::Female;
        traits.ageYears = 32.f;
        traits.skinTone = 0.45f;
        const pg::HumanBlueprint bp = pg::deriveHumanBlueprint(traits, 7u);
        skel = pg::buildHumanSkeleton(bp);
        const pg::Anatomy an = pg::deriveHumanAnatomy(bp);
        const pg::HumanLook look = pg::deriveHumanLook(traits, 7u);
        gait = pg::deriveHumanGait(bp);
        pg::SurfaceMasks surf = pg::extractSurface(skel, an, 110, {1.f, 1.f, 1.f});
        pg::paintHuman(surf, skel, bp, look, an);
        pg::appendMesh(surf.mesh, pg::generateHair(skel, bp, look, an, {}, 7u));
        bind = std::move(surf.mesh);
        rig = pg::buildRig(skel);
        skin = pg::computeSkinWeights(bind, skel, 0.35f * an.skinBlendK);
        skinned = bind;
        body = mesh(skinned, Mat4{}, material({1, 1, 1}, 0.f, 0.6f), 2);
        if (!body) return false;
        fuhgl::render::MeshData ground = fuhgl::render::shapes::boxData({6.f, 0.1f, 6.f}, {0.42f, 0.44f, 0.40f});
        mesh(ground, fm::translate({0.f, -0.1f, 0.f}), material({1, 1, 1}, 0.f, 0.95f), 1, false);
        view.lights.push_back(fuhgl::render::Light::directional(fm::normalize(Vec3{-0.4f, -1.f, -0.5f}), {1.f, 0.95f, 0.85f}, 2.6f));
        view.lights.push_back(fuhgl::render::Light::point({1.5f, 2.2f, 2.f}, {0.6f, 0.7f, 1.f}, 3.f, 8.f));
        r.enableCsmShadows(1024, 2);
        r.setShadowSceneBounds({0.f, 1.f, 0.f}, 4.f);
        r.setShadowZRange(0.2f, 30.f);
        aim(camera, {1.25f, 1.35f, 1.9f}, {0.f, 0.9f, 0.f});
        return true;
    }
    void update(float t) override {
        const std::vector<Mat4> pal = pg::rigPalette(rig, pg::solveRigPose(rig, pg::creatureGaitPose(skel, gait, t, {})));
        fuhglgraphics::anim::skinMeshCpu(bind, skin, pal, skinned);
        body->setMeshData(skinned);
        if (firstPose.empty()) {
            firstPose = skinned.vertices;
            return;
        }
        for (std::size_t i = 0; i + 2 < skinned.vertices.size(); i += fuhgl::render::MeshData::kFloatsPerVertex) {
            const float dx = skinned.vertices[i] - firstPose[i], dy = skinned.vertices[i + 1] - firstPose[i + 1],
                        dz = skinned.vertices[i + 2] - firstPose[i + 2];
            maxDelta = std::max(maxDelta, std::sqrt(dx * dx + dy * dy + dz * dz));
        }
    }
    std::string check() override {
        setData("skinDelta", std::to_string(maxDelta));
        setData("vertices", std::to_string(bind.vertices.size() / fuhgl::render::MeshData::kFloatsPerVertex));
        if (maxDelta < 0.05f) return "the skinned character does not move (" + std::to_string(maxDelta) + " m)";
        return {};
    }
};

// --- props: a lineup of generated medieval props ---------------------------------------------
struct PropsScene : Scene {
    int count = 0;
    bool build(gr::DeferredRenderer& r) override {
        const pg::MedievalPropKind kinds[] = {
            pg::MedievalPropKind::Chest, pg::MedievalPropKind::Barrel, pg::MedievalPropKind::TrestleTable,
            pg::MedievalPropKind::Chair, pg::MedievalPropKind::Brazier, pg::MedievalPropKind::Cauldron,
            pg::MedievalPropKind::Crate, pg::MedievalPropKind::Lantern};
        float x = -7.f;
        std::uint32_t id = 10;
        for (const pg::MedievalPropKind kind : kinds) {
            pg::MedievalPropParams p;
            p.kind = kind;
            p.seed = 7u + id;
            pg::MedievalPropData d;
            std::string error;
            if (!pg::generateMedievalProp(p, d, &error)) {
                std::fprintf(stderr, "medieval prop: %s\n", error.c_str());
                continue;
            }
            const float w = d.bounds.maximum.x - d.bounds.minimum.x;
            x += w * 0.5f + 0.4f;
            Scene::prop(d, fm::translate({x - d.bounds.minimum.x - w * 0.5f, 0.f, 0.f}), id++, 0.6f);
            x += w * 0.5f + 0.4f;
            ++count;
        }
        mesh(fuhgl::render::shapes::boxData({12.f, 0.1f, 4.f}, {0.30f, 0.31f, 0.33f}), fm::translate({0.f, -0.1f, 0.f}),
             material({1, 1, 1}, 0.f, 0.9f), 1, false);
        view.lights.push_back(fuhgl::render::Light::directional(fm::normalize(Vec3{-0.3f, -1.f, -0.6f}), {1.f, 0.94f, 0.84f}, 2.4f));
        r.enableCsmShadows(1024, 2);
        const Vec3 c = (lo + hi) * 0.5f;
        r.setShadowSceneBounds(c, std::max(hi.x - lo.x, 4.f) * 0.6f);
        r.setShadowZRange(0.2f, 40.f);
        return count > 0;
    }
    void update(float t) override {
        const Vec3 c = (lo + hi) * 0.5f;
        const float span = std::max(hi.x - lo.x, 4.f);
        aim(camera, c + Vec3{std::sin(t * 0.1f) * 0.6f, span * 0.24f, span * 0.52f}, c + Vec3{0.f, -0.1f, 0.f});
    }
    std::string check() override {
        setData("props", std::to_string(count));
        setData("lights", std::to_string(view.lights.size()));
        return count >= 6 ? std::string{} : "only " + std::to_string(count) + " props generated";
    }
};

struct State {
    std::unique_ptr<Scene> scene;
    gr::DeferredRenderer renderer;
    fuhgl::Skybox sky;
    int frames = 0, width = 0, height = 0;
    fuhglgraphics::examples::WebCapture capture;
    double startMs = 0.0, buildEndMs = 0.0;
};
std::unique_ptr<fuhgl::App> app;
std::unique_ptr<State> state;
bool initRan = false;

// image + G-buffer checks (frame 16): lit, covered by geometry (material ID != 0), no GL error
std::string checkImage(State& s) {
    const int w = s.width, h = s.height;
    std::vector<unsigned char> px(static_cast<size_t>(w) * h * 4, 0);
    s.renderer.output().bind();
    fuhgl::gl::readPixels(0, 0, w, h, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::Framebuffer::unbind();
    double sum = 0.0;
    for (size_t i = 0; i < px.size(); i += 4) sum += (px[i] * 2126 + px[i + 1] * 7152 + px[i + 2] * 722) / 10000;
    const double mean = sum / (static_cast<double>(w) * h);
    const int iw = s.renderer.internalWidth(), ih = s.renderer.internalHeight();
    std::vector<unsigned char> mid(static_cast<size_t>(iw) * ih * 4, 0);
    {
        fuhgl::Framebuffer fb;
        fb.create();
        fb.setSize(iw, ih);
        fb.bind();
        fb.attachTexture2D(0, s.renderer.texMaterialId());
        fuhgl::gl::readPixels(0, 0, iw, ih, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, mid.data());
        fuhgl::Framebuffer::unbind();
    }
    long covered = 0;
    for (size_t i = 0; i < mid.size(); i += 4) covered += (mid[i] | mid[i + 1] | mid[i + 2] | mid[i + 3]) ? 1 : 0;
    const double coverage = static_cast<double>(covered) / (static_cast<double>(iw) * ih);
    setData("meanLum", std::to_string(static_cast<int>(mean)));
    setData("coverage", std::to_string(static_cast<int>(coverage * 100.0)));
    if (mean < s.scene->minMeanLum) return "image too dark (mean " + std::to_string(static_cast<int>(mean)) + ")";
    if (coverage < 0.2) return "too little geometry on screen (" + std::to_string(static_cast<int>(coverage * 100.0)) + " %)";
    return s.scene->check();
}

bool init(fuhgl::Window& window) {
    state = std::make_unique<State>();
    State& s = *state;
    s.startMs = emscripten_get_now();
    s.capture = fuhglgraphics::examples::WebCapture(EM_ASM_INT({
        return new URLSearchParams(location.search).get("capture") === "1";
    }) != 0);
    const std::string name = queryParam("scene").empty() ? "terrain" : queryParam("scene");
    setData("scene", name);
    if (name == "terrain") s.scene = std::make_unique<TerrainScene>();
    else if (name == "dungeon") s.scene = std::make_unique<DungeonScene>();
    else if (name == "character") s.scene = std::make_unique<CharacterScene>();
    else if (name == "props") s.scene = std::make_unique<PropsScene>();
    else {
        status("failed", "unknown scene '" + name + "' (terrain, dungeon, character, props)");
        return false;
    }
    s.scene->name = name;
    const fuhgl::gl::DeviceInfo info = fuhgl::gl::queryDeviceInfo();
    setData("api", fuhgl::gl::apiFamilyName(info.api.family));
    s.width = window.framebufferWidth() > 0 ? window.framebufferWidth() : 960;
    s.height = window.framebufferHeight() > 0 ? window.framebufferHeight() : 540;
    s.renderer.setMaxGBufferDrawBuffers(std::atoi(queryParam("gbuffer").c_str())); // WG1a fallback
    if (!s.renderer.create(s.width, s.height)) {
        status("failed", "DeferredRenderer::create failed: " + s.renderer.createError());
        return false;
    }
    setData("gbufferPasses", std::to_string(s.renderer.gBufferPasses()));
    s.renderer.setEffectEnabled(gr::Effect::Taa, true);
    s.renderer.setEffectEnabled(gr::Effect::Tonemap, true);
    if (s.sky.create()) {
        s.sky.makeGradient({0.16f, 0.32f, 0.64f}, {0.88f, 0.84f, 0.74f}, 128);
        s.renderer.setSkyCubemap(&s.sky.texture());
    }
    s.renderer.skyTop = {0.16f, 0.32f, 0.64f};
    s.renderer.skyBottom = {0.88f, 0.84f, 0.74f};
    if (!s.scene->build(s.renderer)) {
        status("failed", name + ": scene build failed");
        return false;
    }
    s.buildEndMs = emscripten_get_now();
    setData("buildMs", std::to_string(static_cast<int>(s.buildEndMs - s.startMs)));
    s.scene->camera.fovY = fm::radians(55.f);
    status("running", name + ": rendering");
    return true;
}

void frame(fuhgl::Window& window, float) {
    State& s = *state;
    // Leave the context and presented canvas alive. Only the opt-in capture
    // page stops submitting GL work; normal browser pages keep animating.
    if (!s.capture.shouldRender(s.frames)) return;
    const int w = window.framebufferWidth(), h = window.framebufferHeight();
    if (w <= 8 || h <= 8) return;
    if (w != s.width || h != s.height) {
        s.renderer.resize(w, h);
        s.width = w;
        s.height = h;
    }
    ++s.frames;
    Scene& sc = *s.scene;
    sc.update(static_cast<float>(s.frames) / 30.f); // fixed step: the checks do not depend on the frame rate
    sc.view.camera = &sc.camera;
    sc.view.width = w;
    sc.view.height = h;
    sc.view.aspect = static_cast<float>(w) / static_cast<float>(h);
    sc.view.ambient = {0.30f, 0.31f, 0.33f};
    s.renderer.render(sc.view, &sc.materialIds);
    fuhgl::Framebuffer::blitToDefault(s.renderer.output(), w, h);
    if (s.frames == 16) {
        std::string failure = checkImage(s);
        const fuhgl::gl::Error error = fuhgl::gl::lastError();
        setData("glError", error == fuhgl::gl::Error::NoError ? "none" : std::to_string(static_cast<int>(error)));
        if (failure.empty() && error != fuhgl::gl::Error::NoError) failure = "GL error";
        setData("firstImageMs", std::to_string(static_cast<int>(emscripten_get_now() - s.startMs)));
        if (failure.empty()) status("passed", sc.name + ": checks passed");
        else status("failed", sc.name + ": " + failure);
    }
    setData("frames", std::to_string(s.frames));
    if (s.capture.isCaptureFrame(s.frames)) {
        // Drain the submitted frame once, before the browser compositor takes
        // its screenshot. Do not stop App (that would destroy the GL context).
        fuhgl::gl::finish();
        const auto error = fuhgl::gl::lastError();
        if (error != fuhgl::gl::Error::NoError) {
            setData("glError", std::to_string(static_cast<int>(error)));
            status("failed", "GL error at capture frame");
        }
        setData("captureReady", "yes");
    }
}

} // namespace

int main() {
    app = std::make_unique<fuhgl::App>();
    app->setTitle("FuhGlGraphics – WebGL 2 reference scenes").setSize(960, 540)
        .onInit([](fuhgl::Window& w) {
            initRan = true;
            return init(w);
        })
        .onRender(frame)
        .onShutdown([](fuhgl::Window&, fuhgl::AppStopReason) { state.reset(); });
    const int result = app->run();
    if (result != 0 && !initRan) status("unsupported", "WebGL 2 or browser canvas unavailable.");
    return result;
}
