// PA-3 preview: the "grown world" generators rendered with the GL 3.1 forward
// renderer. Run without --out for CI (depth readback only); --out writes a PNG.
//
//   --scene weathering   medieval props, clean (back row) and weathered (front row)
//   --scene overgrowth   ivy, roots and vines on a small dungeon level
//   --scene ruin         an overgrown ruin (decayed dungeon level with trees)
//   --scene village      a grown village (square, well, winding roads, houses by age)
//   --scene cave         a cave with stream, crystals, glowing fungi and its fauna (perspective)
//   --scene fauna        cave dwellers: flying + roosting bat, spider, olm, cave fish
//   --view street        village scene: eye level on a road, looking at the square
//   --creature KIND      fauna scene: close-up of bat, spider, olm or cave_fish
//   --era, --decay D, --season S
//   --seed N, --width W, --height H, --out file.png
#include <fuhglgraphics/procedural/cave_fauna.hpp>
#include <fuhglgraphics/procedural/dungeon_level.hpp>
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/overgrowth.hpp>
#include <fuhglgraphics/procedural/ruin_level.hpp>
#include <fuhglgraphics/procedural/village.hpp>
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
    std::string creature; ///< fauna scene: close-up of one kind ("" = all)
    std::string view;     ///< village scene: "" = overview, "street" = eye level on a road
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
    sc.autoYaw = .75f; sc.autoPitch = .55f; sc.autoDistance = .62f;
    sc.clear = {.62f, .74f, .88f}; sc.fogColor = sc.clear; sc.fogDensity = .006f;
    return true;
}

/// Draws a village (houses in their world pose, all world-space parts).
void drawVillage(Scene& sc, const pg::Village& v, bool fit) {
    for (const auto& h : v.houses) {
        const Mat4 t = pg::villageHouseTransform(h);
        sc.mesh(h.mesh.walls, t, sc.material(0, .85f), fit);
        sc.mesh(h.mesh.details, t, sc.material(0, .75f), fit);
        sc.mesh(h.mesh.roof, t, sc.material(0, .8f), fit);
        sc.mesh(h.mesh.doors, t, sc.material(0, .7f), false);
        sc.mesh(h.mesh.glass, t, sc.material(0, .15f), false);
    }
    sc.mesh(v.terrain, Mat4{}, sc.material(0, .95f), false);
    sc.mesh(v.roadSurface, Mat4{}, sc.material(0, .9f), fit);
    sc.mesh(v.square, Mat4{}, sc.material(0, .8f), fit);
    sc.mesh(v.well, Mat4{}, sc.material(0, .85f), fit);
    sc.mesh(v.fences, Mat4{}, sc.material(0, .9f), false);
    sc.mesh(v.ground, Mat4{}, sc.material(0, .9f), false);
    sc.mesh(v.treeBark, Mat4{}, sc.material(0, .9f), false);
    sc.mesh(v.treeLeaves, Mat4{}, sc.material(0, .6f), false);
    drawOvergrowth(sc, v.ivy);
    drawProps(sc, v.props, nullptr);
    for (const auto& l : v.lights) sc.lights.push_back({l.position, l.color, l.intensity, l.radius});
}

bool sceneVillage(Scene& sc, const Options& o) {
    pg::VillageParams vp;
    vp.seed = o.seed;
    vp.era = o.era;
    vp.season = o.season;
    vp.age = o.decay;
    pg::Village v;
    std::string error;
    const auto t0 = std::chrono::steady_clock::now();
    if (!pg::generateVillage(vp, v, &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return false; }
    std::printf("village: %zu roads, %zu houses, %zu props, %zu ivy leaves, %.0f ms\n", v.roads.size(), v.houses.size(),
                v.props.size(), v.ivy.leafCount,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    drawVillage(sc, v, true);
    sc.sunDir = {-.5f, -.8f, -.35f};
    sc.sunIntensity = 1.7f;
    sc.ambient = {.36f, .38f, .42f};
    sc.clear = {.62f, .74f, .88f}; sc.fogColor = sc.clear; sc.fogDensity = .004f;
    sc.autoYaw = .7f; sc.autoPitch = .62f; sc.autoDistance = .62f; sc.fovDeg = 40.f;
    if (o.view == "street" && !v.roads.empty()) {
        // walk in along the first road toward the well
        const auto& path = v.roads.front().path;
        const Vec3 at = path[std::min<std::size_t>(path.size() - 1, 9)];
        sc.haveEye = true;
        sc.eye = at + Vec3{0, 1.7f, 0};
        sc.target = v.squareCenter + Vec3{0, 1.6f, 0};
        sc.fovDeg = 55.f;
    }
    return true;
}

bool sceneCave(Scene& sc, const Options& o) {
    pg::CaveLevelParams cp;
    cp.seed = o.seed == 7 ? 21 : o.seed;
    cp.era = o.era;
    cp.river = true;
    cp.crystals = .45f;
    cp.mushrooms = .6f;
    cp.chamberCount = 7;
    pg::CaveLevel cave;
    std::string error;
    const auto t0 = std::chrono::steady_clock::now();
    if (!pg::generateCaveLevel(cp, cave, &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return false; }
    const MeshData* parts[] = {&cave.rock, &cave.floor, &cave.stones, &cave.formations, &cave.water, &cave.flow, &cave.crystals, &cave.fungi, &cave.timber, &cave.iron};
    for (int i = 0; i < 10; ++i) {
        const auto& m = cave.materials[static_cast<std::size_t>(i)];
        sc.mesh(*parts[i], Mat4{}, sc.material(m.metallic, m.roughness, m.emissive), false);
    }
    if (!drawProps(sc, cave.props, nullptr)) return false;
    for (const auto& l : cave.lights) sc.lights.push_back({l.position, l.color, l.intensity * 1.6f, l.radius * 1.8f});
    pg::CaveFaunaParams fp;
    fp.seed = cp.seed;
    fp.density = 1;
    fp.scale = 2.5f;
    fp.fish = 2;
    std::vector<pg::CaveCreaturePlacement> fauna;
    if (!pg::populateCave(cave, fp, fauna, &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return false; }
    // the stream chamber with the most creatures is the shot
    unsigned best = cave.streams.empty() ? 0u : cave.streams.front().chambers.front();
    int bestCount = -1;
    for (const auto& c : cave.chambers) {
        int n = 0;
        for (const auto& f : fauna) n += f.chamber == c.id;
        bool onStream = false;
        for (const auto& st : cave.streams) for (unsigned id : st.chambers) onStream = onStream || id == c.id;
        if (onStream) n += 4;
        for (unsigned id : cave.fungalChambers) n += id == c.id ? 6 : 0;
        for (unsigned id : cave.crystalChambers) n += id == c.id ? 5 : 0;
        if (n > bestCount) { bestCount = n; best = c.id; }
    }
    for (const auto& f : fauna) {
        pg::CaveCreature creature;
        if (!pg::generatePlacedCreature(f, 96, creature, &error)) return false;
        sc.mesh(creature.mesh, translate(f.position) * rotate(f.yaw, Vec3{0, 1, 0}), sc.material(0, creature.roughness), false);
    }
    std::printf("cave: %zu chambers, %zu creatures, %.0f ms\n", cave.chambers.size(), fauna.size(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    const auto& c = cave.chambers[best];
    sc.lo = c.center - Vec3{c.radius, 1, c.radius};
    sc.hi = c.center + Vec3{c.radius, 3, c.radius};
    sc.haveEye = true;
    sc.target = c.center + Vec3{0, .4f, 0};
    sc.eye = c.center + Vec3{-c.radius * .45f, c.radius * .95f + 2.6f, c.radius * .8f};
    sc.fovDeg = 50.f;
    sc.sunIntensity = .8f;
    sc.ambient = {.3f, .31f, .35f};
    sc.clear = sc.fogColor = {.03f, .035f, .045f};
    sc.fogDensity = .006f;
    return true;
}

/// Draws one cave creature with its placement transform.
void drawCreature(Scene& sc, const pg::CaveCreature& c, const Mat4& model) {
    sc.mesh(c.mesh, model, sc.material(0, c.roughness));
}

bool sceneFauna(Scene& sc, const Options& o) {
    struct Item { pg::CaveCreatureKind kind; pg::CaveCreaturePose pose; float scale; Vec3 at; float yaw; };
    const Item items[] = {
        {pg::CaveCreatureKind::Bat, pg::CaveCreaturePose::Flying, 3.f, {-.15f, .75f, -.2f}, 2.6f},
        {pg::CaveCreatureKind::Bat, pg::CaveCreaturePose::Roosting, 3.f, {.95f, 1.45f, -.1f}, .3f},
        {pg::CaveCreatureKind::Spider, pg::CaveCreaturePose::Default, 3.f, {-.95f, 0, .15f}, .9f},
        {pg::CaveCreatureKind::Olm, pg::CaveCreaturePose::Default, 3.f, {.1f, 0, .7f}, 1.75f},
        {pg::CaveCreatureKind::CaveFish, pg::CaveCreaturePose::Default, 3.f, {1.05f, .2f, .75f}, -1.2f},
    };
    const auto t0 = std::chrono::steady_clock::now();
    for (const Item& it : items) {
        if (!o.creature.empty() && (o.creature != pg::caveCreatureKindName(it.kind) ||
                                    (it.kind == pg::CaveCreatureKind::Bat && it.pose == pg::CaveCreaturePose::Roosting)))
            continue;
        pg::CaveCreatureParams cp;
        cp.kind = it.kind;
        cp.pose = it.pose;
        cp.seed = o.seed;
        cp.scale = it.scale;
        cp.phase = it.kind == pg::CaveCreatureKind::Bat ? 0.f : .3f;
        cp.resolution = 160;
        pg::CaveCreature c;
        std::string error;
        if (!pg::generateCaveCreature(cp, c, &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return false; }
        std::printf("%s: %zu triangles\n", pg::caveCreatureKindName(it.kind), c.mesh.indices.size() / 3);
        drawCreature(sc, c, translate(it.at) * rotate(it.yaw, Vec3{0, 1, 0}));
    }
    std::printf("fauna: %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    // Rock ledge for the roosting bat and a dark floor.
    MeshData ground;
    auto v = [&](MeshData& m, Vec3 p, Vec3 n, Vec3 c) { m.vertices.insert(m.vertices.end(), {p.x, p.y, p.z, n.x, n.y, n.z, c.x, c.y, c.z, 0, 0}); };
    const Vec3 rc{.3f, .28f, .26f};
    v(ground, {-3, 0, -2.5f}, {0, 1, 0}, rc); v(ground, {3, 0, -2.5f}, {0, 1, 0}, rc);
    v(ground, {3, 0, 2.5f}, {0, 1, 0}, rc); v(ground, {-3, 0, 2.5f}, {0, 1, 0}, rc);
    ground.indices = {0, 2, 1, 0, 3, 2};
    sc.mesh(ground, Mat4{}, sc.material(0, .9f), false);
    MeshData ledge;
    v(ledge, {.4f, 1.46f, -.6f}, {0, -1, 0}, rc); v(ledge, {1.5f, 1.46f, -.6f}, {0, -1, 0}, rc);
    v(ledge, {1.5f, 1.46f, .3f}, {0, -1, 0}, rc); v(ledge, {.4f, 1.46f, .3f}, {0, -1, 0}, rc);
    ledge.indices = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
    sc.mesh(ledge, Mat4{}, sc.material(0, .9f), false);
    sc.lights.push_back({{-.6f, 1.6f, 1.6f}, {1.f, .78f, .5f}, 2.2f, 6.f});
    sc.lights.push_back({{1.4f, .6f, 1.5f}, {.5f, .75f, 1.f}, 1.6f, 5.f});
    sc.sunIntensity = .9f;
    sc.ambient = {.2f, .2f, .24f};
    sc.clear = sc.fogColor = {.06f, .07f, .09f};
    sc.autoYaw = .12f; sc.autoPitch = .42f; sc.autoDistance = .78f; sc.fovDeg = 35.f;
    if (!o.creature.empty()) { sc.autoPitch = .55f; sc.autoDistance = 1.f; }
    return true;
}

const std::map<std::string, std::function<bool(Scene&, const Options&)>>& scenes() {
    static const std::map<std::string, std::function<bool(Scene&, const Options&)>> s = {
        {"fauna", sceneFauna},
        {"village", sceneVillage},
        {"cave", sceneCave},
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
        else if (arg == "--creature" && i + 1 < argc) opt.creature = argv[++i];
        else if (arg == "--view" && i + 1 < argc) opt.view = argv[++i];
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
    std::printf("grown world %s: %zu draws, %zu triangles, %zu lights, %.0f ms, %zu visible depth pixels\n", sceneName.c_str(),
                sc.draws.size(), sc.triangles, sc.lights.size(), ms, static_cast<std::size_t>(visible));
    if (!output.empty()) {
        std::vector<unsigned char> rgba(static_cast<std::size_t>(width) * height * 4);
        fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, rgba.data());
        if (!fuhglgraphics::screenshot::writePng(output.c_str(), rgba.data(), width, height)) return 1;
    }
    return visible < width * height / 100 ? 1 : 0;
}
