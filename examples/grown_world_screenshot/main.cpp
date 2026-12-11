// PA-3 preview: the "grown world" generators rendered with the GL 3.1 forward
// renderer. Run without --out for CI (depth readback only); --out writes a PNG.
//
//   --scene weathering   medieval props, clean (back row) and weathered (front row)
//   --scene overgrowth   ivy, roots and vines on a small dungeon level
//   --scene ruin         an overgrown ruin (decayed dungeon level with trees)
//   --era, --decay D, --season S
//   --seed N, --width W, --height H, --out file.png
#include <fuhglgraphics/procedural/dungeon_level.hpp>
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/overgrowth.hpp>
#include <fuhglgraphics/procedural/ruin_level.hpp>
#include <fuhglgraphics/procedural/weathering.hpp>
#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace pg = fuhglgraphics::procedural;
using namespace fuhgl::math;
using fuhgl::render::MeshData;

namespace {
struct PointLight { Vec3 position, color; float intensity, radius; };

/// Everything a scene builder fills in.
struct Scene {
    std::deque<fuhgl::render::Mesh> meshes;
    std::deque<fuhgl::render::Material> materials;
    std::vector<fuhgl::render::DrawItem> draws;
    std::vector<PointLight> lights;
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    std::size_t triangles = 0;
    // Look: sun, ambient, sky/fog.
    Vec3 sunDir{-.45f, -1.f, -.6f}, sunColor{1.f, .95f, .88f};
    float sunIntensity = 1.6f;
    Vec3 ambient{.32f, .34f, .38f}, clear{.55f, .62f, .7f}, fogColor{.55f, .62f, .7f};
    float fogDensity = 0.f;
    bool shadows = true;
    // Camera: perspective from `eye` toward `target` (auto-fit when eye is unset).
    bool haveEye = false;
    Vec3 eye{}, target{};
    float fovDeg = 45.f;
    float autoYaw = .65f, autoPitch = .5f, autoDistance = 1.25f;

    const fuhgl::render::Material* material(float metallic, float roughness, Vec3 emissive = {}) {
        auto m = fuhgl::render::materials::matte({1, 1, 1});
        m.metallic = metallic; m.roughness = roughness; m.emissive = emissive;
        materials.push_back(std::move(m));
        return &materials.back();
    }
    void mesh(const MeshData& data, const Mat4& model, const fuhgl::render::Material* mat, bool fit = true) {
        if (data.indices.empty()) return;
        meshes.emplace_back();
        meshes.back().setMeshData(data);
        draws.push_back({&meshes.back(), mat, model});
        triangles += data.indices.size() / 3;
        if (!fit) return;
        for (std::size_t i = 0; i < data.vertices.size(); i += MeshData::kFloatsPerVertex) {
            const Vec4 w = model * Vec4{data.vertices[i], data.vertices[i + 1], data.vertices[i + 2], 1.f};
            lo = {std::min(lo.x, w.x), std::min(lo.y, w.y), std::min(lo.z, w.z)};
            hi = {std::max(hi.x, w.x), std::max(hi.y, w.y), std::max(hi.z, w.z)};
        }
    }
    /// Draws every part/slot of a prop at LOD `lod`.
    void prop(const pg::PropAsset& p, const Mat4& model, int lod = 0) {
        for (const auto& part : p.parts) {
            const auto& slots = part.lods[static_cast<std::size_t>(std::min<int>(lod, static_cast<int>(part.lods.size()) - 1))].slots;
            for (std::size_t s = 0; s < slots.size(); ++s) {
                const auto& m = p.materials[s];
                mesh(slots[s], model * translate(part.pivot), material(m.metallic, m.roughness, m.emissive * .6f));
            }
        }
    }
};

struct Options {
    unsigned seed = 7;
    pg::Era era = pg::Era::Medieval;
    float decay = .6f, season = 0;
};

// ------------------------------------------------------------------ scenes
bool sceneWeathering(Scene& sc, const Options& o) {
    using K = pg::MedievalPropKind;
    const K kinds[] = {K::Barrel, K::Chest, K::PlankDoor, K::Anvil, K::Brazier, K::Bucket, K::ArchedDoor, K::Shovel};
    float x = 0;
    for (K k : kinds) {
        pg::MedievalPropParams pp;
        pp.kind = k;
        pp.seed = o.seed;
        pp.wear = 0;
        pg::MedievalPropData clean, old;
        if (!pg::generateMedievalProp(pp, clean) || !pg::generateMedievalProp(pp, old)) return false;
        const float w = clean.bounds.maximum.x - clean.bounds.minimum.x;
        x += w * .5f + .35f;
        const Mat4 back = translate(Vec3{x, 0, -1.6f}), front = translate(Vec3{x, 0, 0});
        pg::WeatheringParams wp;
        wp.seed = o.seed;
        wp.age = 1;
        wp.refine = .06f;
        for (const auto& l : clean.lights) wp.soot.push_back({l.position + Vec3{x, 0, 0}, 1.6f});
        if (!pg::weatherProp(old, wp, front)) return false;
        sc.prop(clean, back);
        sc.prop(old, front);
        for (const auto& l : old.lights) sc.lights.push_back({l.position + Vec3{x, 0, 0}, l.color, l.intensity, l.radius});
        x += w * .5f;
    }
    // Ground slab.
    MeshData ground;
    const float c[3] = {.36f, .33f, .29f};
    auto v = [&](float px, float pz) { ground.vertices.insert(ground.vertices.end(), {px, 0, pz, 0, 1, 0, c[0], c[1], c[2], 0, 0}); };
    v(-2, -4); v(x + 2, -4); v(x + 2, 3); v(-2, 3);
    ground.indices = {0, 2, 1, 0, 3, 2};
    sc.mesh(ground, Mat4{}, sc.material(0, .95f), false);
    sc.autoYaw = .0f; sc.autoPitch = .3f; sc.autoDistance = .62f; sc.fovDeg = 35.f;
    return true;
}

void drawOvergrowth(Scene& sc, const pg::OvergrowthMesh& og) {
    sc.mesh(og.stems, Mat4{}, sc.material(0, .7f), false);
    sc.mesh(og.leaves, Mat4{}, sc.material(0, .45f), false);
    sc.mesh(og.roots, Mat4{}, sc.material(0, .85f), false);
}

bool sceneOvergrowth(Scene& sc, const Options& o) {
    pg::DungeonLevelParams dp;
    dp.seed = o.seed;
    dp.gridWidth = 3; dp.gridDepth = 2; dp.roomCount = 3; dp.loops = 0;
    dp.furnish = false;
    pg::DungeonLevel lvl;
    std::string error;
    if (!pg::generateDungeonLevel(dp, lvl, &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return false; }
    pg::OvergrowthParams op;
    op.seed = o.seed;
    op.ivyStrands = 70; op.ivyLength = 5.f;
    op.rootStrands = 14; op.hangingVines = 30;
    pg::OvergrowthMesh og;
    const auto t0 = std::chrono::steady_clock::now();
    if (!pg::growOvergrowth({&lvl.floors, &lvl.walls, &lvl.trim}, op, og, &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return false; }
    std::printf("overgrowth: %zu strands, %zu leaves, %.0f ms\n", og.strands.size(), og.leafCount,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    sc.mesh(lvl.floors, Mat4{}, sc.material(0, .9f));
    sc.mesh(lvl.walls, Mat4{}, sc.material(0, .9f));
    sc.mesh(lvl.trim, Mat4{}, sc.material(0, .8f));
    drawOvergrowth(sc, og);
    sc.autoYaw = .7f; sc.autoPitch = .75f; sc.autoDistance = .85f;
    return true;
}

/// Places the level's props (weathered) and lights.
bool drawProps(Scene& sc, const std::vector<pg::DungeonPropPlacement>& props, const pg::WeatheringParams* wp) {
    for (const auto& pl : props) {
        pg::PropAsset prop;
        if (!pg::generatePlacedProp(pl, prop, 1)) return false;
        const Mat4 model = translate(pl.position) * rotate(pl.yaw, Vec3{0, 1, 0});
        if (wp && !pg::weatherProp(prop, *wp, model)) return false;
        sc.prop(prop, model);
    }
    return true;
}

bool sceneRuin(Scene& sc, const Options& o) {
    pg::RuinLevelParams rp;
    rp.level.seed = o.seed;
    rp.level.era = o.era;
    rp.level.gridWidth = 4; rp.level.gridDepth = 3; rp.level.roomCount = 6;
    rp.decay = o.decay;
    rp.season = o.season;
    pg::RuinLevel ruin;
    std::string error;
    const auto t0 = std::chrono::steady_clock::now();
    if (!pg::generateRuinLevel(rp, ruin, &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return false; }
    std::printf("ruin: %zu rooms, %zu trees, %zu props, %zu strands, %zu leaves, walls %.2f..%.2f m, %.0f ms\n", ruin.level.rooms.size(),
                ruin.trees.size(), ruin.level.props.size(), ruin.plants.strands.size(), ruin.plants.leafCount, ruin.minWallHeight,
                ruin.maxWallHeight, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    if (std::getenv("TERRAINONLY")) { sc.mesh(ruin.terrain, Mat4{}, sc.material(0, .95f)); sc.autoPitch = 1.55f; sc.autoYaw = .75f; sc.autoDistance = .62f; return true; }
    sc.mesh(ruin.level.floors, Mat4{}, sc.material(0, .85f));
    sc.mesh(ruin.level.walls, Mat4{}, sc.material(0, .9f));
    sc.mesh(ruin.level.trim, Mat4{}, sc.material(0, .8f));
    sc.mesh(ruin.rubble, Mat4{}, sc.material(0, .9f));
    sc.mesh(ruin.ground, Mat4{}, sc.material(0, .9f), false);
    sc.mesh(ruin.terrain, Mat4{}, sc.material(0, .95f), false);
    sc.mesh(ruin.treeBark, Mat4{}, sc.material(0, .9f));
    sc.mesh(ruin.treeLeaves, Mat4{}, sc.material(0, .6f));
    drawOvergrowth(sc, ruin.plants);
    pg::WeatheringParams wp;
    wp.seed = o.seed; wp.age = .8f; wp.refine = .12f;
    if (!drawProps(sc, ruin.level.props, &wp)) return false;
    for (const auto& l : ruin.level.lights) sc.lights.push_back({l.position, l.color, l.intensity * .6f, l.radius});
    sc.sunDir = {-.5f, -.9f, -.35f};
    sc.autoYaw = .75f; sc.autoPitch = std::getenv("TOPDOWN") ? 1.55f : .55f; sc.autoDistance = .62f;
    sc.clear = {.62f, .74f, .88f}; sc.fogColor = sc.clear; sc.fogDensity = .006f;
    return true;
}

const std::map<std::string, std::function<bool(Scene&, const Options&)>>& scenes() {
    static const std::map<std::string, std::function<bool(Scene&, const Options&)>> s = {
        {"weathering", sceneWeathering},
        {"overgrowth", sceneOvergrowth},
        {"ruin", sceneRuin},
    };
    return s;
}
} // namespace

int main(int argc, char** argv) {
    std::string sceneName = "weathering", output;
    Options opt;
    int width = 1600, height = 1000;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        auto number = [&](auto& value) {
            if (i + 1 >= argc) return false;
            const std::string_view v = argv[++i];
            const auto r = std::from_chars(v.data(), v.data() + v.size(), value);
            return r.ec == std::errc{} && r.ptr == v.data() + v.size();
        };
        if (arg == "--scene" && i + 1 < argc) sceneName = argv[++i];
        else if (arg == "--out" && i + 1 < argc) output = argv[++i];
        else if (arg == "--seed") { if (!number(opt.seed)) return 2; }
        else if (arg == "--era" && i + 1 < argc) { if (!pg::eraFromName(argv[++i], opt.era)) return 2; }
        else if (arg == "--decay") { if (!number(opt.decay)) return 2; }
        else if (arg == "--season") { if (!number(opt.season)) return 2; }
        else if (arg == "--width") { if (!number(width) || width < 64 || width > 4096) return 2; }
        else if (arg == "--height") { if (!number(height) || height < 64 || height > 4096) return 2; }
        else {
            std::fprintf(stderr, "Usage: grown_world_screenshot [--scene NAME] [--seed N] [--width W] [--height H] [--out file.png]\nScenes:");
            for (const auto& s : scenes()) std::fprintf(stderr, " %s", s.first.c_str());
            std::fprintf(stderr, "\n");
            return 2;
        }
    }
    const auto it = scenes().find(sceneName);
    if (it == scenes().end()) { std::fprintf(stderr, "unknown scene %s\n", sceneName.c_str()); return 2; }
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("Grown world preview", width, height)) return 77;
    fuhgl::render::ForwardRenderer renderer;
    if (!renderer.create(width, height)) return 1;

    Scene sc;
    const auto t0 = std::chrono::steady_clock::now();
    if (!it->second(sc, opt)) { std::fprintf(stderr, "scene %s failed\n", sceneName.c_str()); return 1; }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    renderer.setClearColor(sc.clear);
    renderer.setAmbient(sc.ambient);
    if (sc.fogDensity > 0) renderer.setFog(sc.fogColor, sc.fogDensity);
    renderer.addLight(fuhgl::render::Light::directional(sc.sunDir, sc.sunColor, sc.sunIntensity));
    const Vec3 center = (sc.lo + sc.hi) * .5f;
    const float radius = length(sc.hi - sc.lo) * .5f;
    if (sc.shadows) {
        renderer.enableShadows(4096);
        renderer.setShadowSceneBounds(center, radius);
    }
    std::vector<PointLight> sorted = sc.lights;
    std::size_t lit = 0;
    for (const auto& l : sorted) {
        if (lit >= 60) break;
        renderer.addLight(fuhgl::render::Light::point(l.position, l.color, l.intensity, l.radius));
        ++lit;
    }
    fuhgl::FreeCamera camera;
    camera.fovY = radians(sc.fovDeg);
    Vec3 eye = sc.eye, target = sc.target;
    if (!sc.haveEye) {
        target = center;
        const float dist = radius * sc.autoDistance / std::tan(camera.fovY * .5f);
        eye = target + Vec3{std::sin(sc.autoYaw) * std::cos(sc.autoPitch), std::sin(sc.autoPitch), std::cos(sc.autoYaw) * std::cos(sc.autoPitch)} * dist;
    }
    const Vec3 f = normalize(target - eye);
    camera.position = eye;
    camera.yaw = std::atan2(-f.x, -f.z);
    camera.pitch = std::asin(std::max(-1.f, std::min(1.f, f.y)));
    camera.nearPlane = std::max(.05f, length(target - eye) * .01f);
    camera.farPlane = length(target - eye) + radius * 4.f;

    renderer.render(camera, sc.draws, width, height);
    auto* framebuffer = renderer.target();
    if (!framebuffer) return 1;
    framebuffer->bind();
    std::vector<float> depth(static_cast<std::size_t>(width) * height, 1.f);
    fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_DEPTH_COMPONENT, fuhgl::gl::GL_FLOAT, depth.data());
    const auto visible = std::count_if(depth.begin(), depth.end(), [](float v) { return v >= 0.f && v < .999f; });
    std::printf("bounds %.1f %.1f %.1f .. %.1f %.1f %.1f\n", sc.lo.x, sc.lo.y, sc.lo.z, sc.hi.x, sc.hi.y, sc.hi.z);
    std::printf("grown world %s: %zu draws, %zu triangles, %zu lights, %.0f ms, %zu visible depth pixels\n", sceneName.c_str(),
                sc.draws.size(), sc.triangles, sc.lights.size(), ms, static_cast<std::size_t>(visible));
    if (!output.empty()) {
        std::vector<unsigned char> rgba(static_cast<std::size_t>(width) * height * 4);
        fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, rgba.data());
        if (!fuhglgraphics::screenshot::writePng(output.c_str(), rgba.data(), width, height)) return 1;
    }
    return visible < width * height / 100 ? 1 : 0;
}
