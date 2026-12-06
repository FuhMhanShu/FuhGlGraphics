// Unit tests for procedural/spawn.hpp: planSpawns() (placement rules, determinism, bounds)
// and buildSpawnPrototype() (grounded, plausible body size). Pure CPU, no GL.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/mcp/tool_catalog.hpp>
#include <fuhglgraphics/procedural/spawn.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <chrono>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <cmath>
#include <cstdio>

using namespace fuhglgraphics::procedural;
namespace io = fuhglgraphics::io;
namespace mcp = fuhglgraphics::mcp;
namespace scene = fuhglgraphics::scene;
namespace command = fuhglgraphics::command;

namespace {

WorldGenParams spawnWorldParams() {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::Landscape;
    p.seed = 42u;
    p.worldSize = 200.f;
    p.terrainGrid = 65;
    p.terrainHeight = 14.f;
    p.waterLevel = 0.22f;
    p.erosionDroplets = 400;
    p.treeCount = 30;
    p.bushCount = 20;
    p.rockCount = 10;
    p.settlementCount = 3;
    p.housesPerSettlement = 6;
    p.clutterCount = 0;
    return p;
}

bool samePlan(const SpawnPlan& a, const SpawnPlan& b) {
    if (a.points.size() != b.points.size() || a.prototypes.size() != b.prototypes.size()) return false;
    for (std::size_t i = 0; i < a.points.size(); ++i) {
        const SpawnPoint &p = a.points[i], &q = b.points[i];
        if (p.kind != q.kind || p.prototype != q.prototype || p.position.x != q.position.x || p.position.y != q.position.y ||
            p.position.z != q.position.z || p.rotY != q.rotY)
            return false;
    }
    return true;
}

void testPlanRules() {
    const GeneratedWorld w = generateWorld(spawnWorldParams());
    CHECK(!w.settlements.empty());
    SpawnParams sp;
    sp.seed = 5;
    sp.humans = 12;
    sp.creatures = 20;
    const SpawnPlan plan = planSpawns(w, sp);
    std::printf("spawn plan: %d humans, %d creatures, %zu prototypes (settlements %zu)\n", plan.humansPlaced,
                plan.creaturesPlaced, plan.prototypes.size(), w.settlements.size());
    CHECK(plan.humansPlaced > 0);
    CHECK(plan.creaturesPlaced > 0);
    CHECK(plan.humansPlaced <= sp.humans && plan.creaturesPlaced <= sp.creatures);
    CHECK(static_cast<int>(plan.points.size()) == plan.humansPlaced + plan.creaturesPlaced);
    CHECK(!plan.prototypes.empty());

    int humans = 0, creatures = 0;
    for (std::size_t i = 0; i < plan.points.size(); ++i) {
        const SpawnPoint& p = plan.points[i];
        CHECK(p.prototype >= 0 && p.prototype < static_cast<int>(plan.prototypes.size()));
        CHECK(plan.prototypes[static_cast<std::size_t>(p.prototype)].kind == p.kind);
        (p.kind == SpawnKind::Human ? humans : creatures)++;
        // stands on the terrain, on dry land, inside the world
        CHECK_NEAR(p.position.y, w.heightAt(p.position.x, p.position.z), 1e-3f);
        CHECK(p.position.y >= w.waterLevelWorld + sp.waterMargin - 1e-3f);
        CHECK(std::fabs(p.position.x) < w.sizeX * 0.5f && std::fabs(p.position.z) < w.sizeZ * 0.5f);
        // spacing
        for (std::size_t j = 0; j < i; ++j) {
            const SpawnPoint& q = plan.points[j];
            const float dx = p.position.x - q.position.x, dz = p.position.z - q.position.z;
            CHECK(dx * dx + dz * dz >= sp.minSpacing * sp.minSpacing - 1e-3f);
        }
        // never at a house position
        for (const PlacedMesh& h : w.buildings) {
            const float dx = p.position.x - h.position.x, dz = p.position.z - h.position.z;
            CHECK(dx * dx + dz * dz > 1.5f * 1.5f);
        }
        if (p.kind == SpawnKind::Creature) // wild: outside every settlement
            for (const Settlement& s : w.settlements) {
                const float dx = p.position.x - s.center.x, dz = p.position.z - s.center.y;
                CHECK(std::sqrt(dx * dx + dz * dz) > s.radius);
            }
    }
    CHECK(humans == plan.humansPlaced && creatures == plan.creaturesPlaced);
    // humans live in settlements: within 1.3 radii + the largest house footprint of some settlement
    for (const SpawnPoint& p : plan.points) {
        if (p.kind != SpawnKind::Human) continue;
        bool near = false;
        for (const Settlement& s : w.settlements) {
            const float dx = p.position.x - s.center.x, dz = p.position.z - s.center.y;
            if (std::sqrt(dx * dx + dz * dz) <= std::max(6.f, s.radius * 1.1f) + 0.01f) near = true;
        }
        CHECK(near);
    }
}

void testDeterminismAndLimits() {
    const GeneratedWorld w = generateWorld(spawnWorldParams());
    SpawnParams sp;
    sp.seed = 9;
    sp.humans = 6;
    sp.creatures = 8;
    const SpawnPlan a = planSpawns(w, sp), b = planSpawns(w, sp);
    CHECK(samePlan(a, b));
    sp.seed = 10;
    CHECK(!samePlan(a, planSpawns(w, sp))); // another seed -> another plan

    SpawnParams none;
    none.humans = 0;
    none.creatures = 0;
    const SpawnPlan empty = planSpawns(w, none);
    CHECK(empty.points.empty() && empty.prototypes.empty());

    // the creature prototype cap is respected
    SpawnParams capped;
    capped.humans = 0;
    capped.creatures = 60;
    capped.creatureVariants = 6;
    capped.maxCreaturePrototypes = 2;
    const SpawnPlan cp = planSpawns(w, capped);
    CHECK(cp.prototypes.size() <= 2);

    // a city-only world has no terrain to stand on
    WorldGenParams city;
    city.mode = WorldGenParams::Mode::City;
    city.seed = 3;
    city.cityGrid = 4;
    city.cellSize = 8.f;
    const GeneratedWorld cw = generateWorld(city);
    CHECK(planSpawns(cw, SpawnParams{}).points.empty());
}

void testPrototypes() {
    SpawnPrototype human;
    human.kind = SpawnKind::Human;
    human.seed = 11;
    human.male = true;
    human.ageYears = 34.f;
    const auto t0 = std::chrono::steady_clock::now();
    const fuhgl::render::MeshData hm = buildSpawnPrototype(human, 32, false);
    const double humanMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(hm.vertexCount() > 300 && hm.indices.size() >= 3 * 300);
    float mn = 1e30f, mx = -1e30f;
    for (std::size_t i = 0; i < hm.vertexCount(); ++i) {
        const float y = hm.vertices[i * fuhgl::render::MeshData::kFloatsPerVertex + 1];
        mn = std::min(mn, y);
        mx = std::max(mx, y);
    }
    CHECK_NEAR(mn, 0.0, 1e-4);          // feet on the ground
    CHECK(mx > 1.45f && mx < 2.1f);       // an adult in meters

    SpawnPrototype animal;
    animal.kind = SpawnKind::Creature;
    animal.seed = 12;
    animal.biome = CreatureBiome::Savanna;
    animal.climate = Climate::Temperate;
    animal.diet = Diet::Herbivore;
    animal.massKg = 80.f;
    const auto t1 = std::chrono::steady_clock::now();
    const fuhgl::render::MeshData cm = buildSpawnPrototype(animal, 32);
    const double animalMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    CHECK(cm.vertexCount() > 300);
    float cmn = 1e30f, cmx = -1e30f;
    for (std::size_t i = 0; i < cm.vertexCount(); ++i) {
        const float y = cm.vertices[i * fuhgl::render::MeshData::kFloatsPerVertex + 1];
        cmn = std::min(cmn, y);
        cmx = std::max(cmx, y);
    }
    CHECK_NEAR(cmn, 0.0, 1e-4);
    CHECK(cmx > 0.3f && cmx < 3.5f);
    std::printf("spawn prototypes @32: human %.0f ms (%zu verts, %.2f m), creature %.0f ms (%zu verts, %.2f m)\n", humanMs,
                hm.vertexCount(), mx, animalMs, cm.vertexCount(), cmx);
}

io::Json parseJ(const char* text) {
    io::Json j;
    std::string err;
    CHECK(io::parseJson(text, j, &err));
    return j;
}

scene::Node* findNode(scene::Node& n, const std::string& name) {
    if (n.name() == name) return &n;
    for (const auto& c : n.children())
        if (scene::Node* r = findNode(*c, name)) return r;
    return nullptr;
}

/// GL-free host: meshes are default-constructed (never create()d), worlds kept in a local map.
struct LifeHost {
    scene::Scene sc;
    command::CommandStack stack;
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> meshArena;
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> dataArena;
    std::map<std::string, std::shared_ptr<const GeneratedWorld>> worlds;
    mcp::ToolHost make() {
        mcp::ToolHost h;
        h.scene = &sc;
        h.commands = &stack;
        h.meshArena = &meshArena;
        h.meshDataArena = &dataArena;
        h.meshDataResolver = [](const fuhgl::render::MeshData&) { return std::make_unique<fuhgl::render::Mesh>(); };
        h.worldPublish = [this](const std::string& n, std::shared_ptr<const GeneratedWorld> w) { worlds[n] = std::move(w); };
        h.worldLookup = [this](const std::string& n) -> std::shared_ptr<const GeneratedWorld> {
            const auto it = worlds.find(n);
            return it == worlds.end() ? nullptr : it->second;
        };
        return h;
    }
};

void testWorldgenWithLifeTool() {
    LifeHost lh;
    mcp::ToolHost host = lh.make();
    std::string err;
    io::Json r = mcp::callTool("procedural_worldgen", parseJ(R"({"mode":"landscape","seed":42,"worldSize":160,"terrainGrid":65,
        "terrainHeight":14,"waterLevel":0.22,"treeCount":20,"bushCount":10,"rockCount":5,"erosionDroplets":300,
        "settlementCount":2,"housesPerSettlement":5,"clutterCount":0,"attach":true,"era":"medieval","season":0.6,
        "windSpeed":4.5,"windDirection":1.0,"humans":4,"creatures":6,"spawnResolution":24,"spawnHair":false})"), host, &err);
    CHECK(r.isObject());
    CHECK(r.at("attachedNodes").asNumber() > 0);
    const int humans = static_cast<int>(r.at("humans").asNumber()), creatures = static_cast<int>(r.at("creatures").asNumber());
    CHECK(humans > 0 && humans <= 4);
    CHECK(creatures > 0 && creatures <= 6);
    // the world is published for later world_spawn_life calls, with the era + wind knobs applied
    CHECK(lh.worlds.count("world") == 1);
    CHECK_NEAR(lh.worlds["world"]->windParams.baseSpeed, 4.5, 1e-4);
    CHECK(lh.worlds["world"]->windParams.baseDir.x > 0.5f); // heading 1.0 rad: sin(1) = 0.84
    scene::Node* life = findNode(lh.sc.root(), "world_life");
    CHECK(life != nullptr);
    if (life) {
        CHECK(static_cast<int>(life->childCount()) == humans + creatures);
        std::set<const fuhgl::render::Mesh*> distinct;
        for (const auto& c : life->children()) {
            const auto* mc = c->find<scene::MeshComponent>();
            CHECK(mc != nullptr && mc->meshes.size() == 1 && mc->meshes[0].mesh != nullptr && mc->meshes[0].meshData != nullptr);
            if (mc && !mc->meshes.empty()) distinct.insert(mc->meshes[0].mesh);
        }
        CHECK(distinct.size() < life->childCount() || life->childCount() <= 2); // bodies are shared
    }
    // two undo steps: first the life subtree, then the world
    CHECK(lh.stack.undo());
    CHECK(findNode(lh.sc.root(), "world_life") == nullptr && findNode(lh.sc.root(), "world") != nullptr);
    CHECK(lh.stack.undo());
    CHECK(findNode(lh.sc.root(), "world") == nullptr);
    CHECK(lh.stack.redo() && lh.stack.redo());
    CHECK(findNode(lh.sc.root(), "world_life") != nullptr);

    // populate again: a second life node, unique name
    host = lh.make();
    r = mcp::callTool("world_spawn_life", parseJ(R"({"world":"world","humans":3,"creatures":0,"humanVariants":2,
        "spawnResolution":24,"spawnHair":false})"), host, &err);
    CHECK(r.isObject() && r.at("attached").asBool(false));
    CHECK(r.at("node").asString() == "world_life_2");
    CHECK(r.at("humans").asNumber() > 0 && r.at("creatures").asNumber() == 0);

    // errors
    err.clear();
    CHECK(!mcp::callTool("world_spawn_life", parseJ(R"({"world":"nope"})"), host, &err).isObject());
    CHECK(err.find("no generated world") != std::string::npos);
    err.clear();
    CHECK(!mcp::callTool("procedural_worldgen", parseJ(R"({"mode":"landscape","era":"future","attach":true})"), host, &err).isObject());
    CHECK(err.find("era") != std::string::npos);
    CHECK(mcp::toolExists("world_spawn_life"));
}

} // namespace

void runSpawnTests() {
    testWorldgenWithLifeTool();
    testPlanRules();
    testDeterminismAndLimits();
    testPrototypes();
}
