// G31 world-generator screenshot tool: builds a LANDSCAPE and a CITY with
// procedural::generateWorld() (WorldGenParams) / procedural::generateCityWorld() and attaches
// the result to a scene::Scene. Landscape: heightmap terrain (macro relief + hydraulic/thermal
// erosion) with the biome splatmap (R grass / G rock / B sand / A snow) as albedo texture,
// water surface, GPU-instanced grass weighted by the splatmap, L-system trees/bushes and
// scattered rocks, plus G38 settlements connected by an organic A* road network (road ribbons,
// bridges, milestones/lanterns/signs/walls props, hamlet houses). Roads carve their bench into
// the terrain; vegetation keeps off the road mask. G39 ambient life: causal clutter scatter
// (rockfall at cliff feet, riverbed pebbles/reeds, litter under trees, building + road-rim
// clutter) baked into one mesh, plus life zones (bird flock / fish school / insect swarm /
// fireflies / biome particles) derived from the world data and driven by a shared wind field.
// City: ground, sidewalk/asphalt roads, voronoi district plates, procedural
// houses with per-facade POM walls (Backstein/Rauhputz/Stein), reflective window glass,
// shingle roofs, park lawns with bushes. Roads use the selectable surface (Asphalt /
// Kopfsteinpflaster with POM / Pflasterstein / Matsch) with irregular edges + potholes, and
// --wet renders them dark + reflective (low roughness, metallic, SSR). Pipeline mode: the
// generateCityWorld() pipeline (terrain+zones -> road graph -> lot subdivision -> houses).
// World mode (alias panorama): ONE generateWorld(worldPresetParams(seed)) call — terrain, a
// WFC city on a leveled plate with a street gate, villages + hamlets with road-facing houses
// on house pads, one G38 road network over all of them; the app only attaches the result.
// Rendered headless (surfaceless EGL) to PNG for docs/images/.
//
// Usage: fuhglgraphics_worldgen_screenshot --prefix g31_worldgen [--width 1280] [--height 720]
//          [--frames 16] [--seed 777] [--mode both|landscape|city|pipeline|village|world|tropical|wildfire|stages|firestory] [--era modern|medieval|antique] [--style town]
//          [--fx all|none|hbao,ssr,bloom,volumetric,wetness] (village extra-effect selection)
//          [--surface asphalt|cobble|paving|dirt] [--wet]
//          [--heightmap dem.png [--vertical-exaggeration 1] [--water-meters 0]] (landscape on real
//          elevation data, see heightmap_import.hpp + tools/geo_prep/fetch_terrarium.py; adds
//          <prefix>_terrain.png, an overview of the whole imported relief)
//          [--osm features.json] [--world-size N|real] [--grid N] [--settlements N] [--trees N] (geo
//          import: OSM rivers, lakes, roads, buildings and land use, see geo_features.hpp +
//          tools/geo_prep/fetch_osm.py; adds <prefix>_town.png over the densest OSM houses)
//   writes <prefix>_landscape.png, <prefix>_roads.png (street-level at the main hamlet),
//   <prefix>_clutter.png + <prefix>_shore.png (G39 ground-level close-ups: building/road-rim
//   clutter at the hamlet, reeds/pebbles at the nearest waterline),
//   <prefix>_life.png + <prefix>_birds.png (G39c ambient life runtime: butterflies + leaves
//   over the meadow zone, the gull flock over the lake; the life layer is in every landscape shot),
//   <prefix>_world_map.png / <prefix>_panorama.png / <prefix>_world_gate.png /
//   <prefix>_world_village.png (Mode::World: whole world from above, city + road + village
//   vista, the landscape road entering the city gate, a village with road-facing houses),
//   <prefix>_city.png, <prefix>_city_street.png,
//   <prefix>_village.png and <prefix>_pipeline*.png (skipping unselected modes).
//   --mode village: big landscape + small procedural village on the lake shore with many
//   effects (water, CSM shadows, IBL, HBAO, SSR, bloom, volumetric fog, wetness).
//   --mode stages: one seed rendered after every generation stage (<prefix>_stage_1_terrain.png ... _6_life.png)
//     and the per-stage world hashes on stderr. --mode firestory: a dry thunderstorm becomes a wildfire,
//     five frames from one camera (<prefix>_fire_1_spring.png ... _5_aftermath.png), the strike comes from the
//     simulation's own lightning logic (no manual ignite).
//   --mode tropical: writes <prefix>_tropical_sunset.png — a big sea bay with a fishing
//   village on the west beach, rendered at sunset with light cloud cover (G38 weather
//   drives sun/sky/volumetric clouds, tropical climate maps drive jungle vegetation).
//
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/gpu/sim_fields.hpp>
#include <fuhglgraphics/procedural/ambient_life.hpp>
#include <fuhglgraphics/procedural/building_materials.hpp>
#include <fuhglgraphics/procedural/citygen.hpp>
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>
#include <fuhglgraphics/procedural/plant.hpp>
#include <fuhglgraphics/procedural/landmarks.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>
#include <fuhglgraphics/procedural/heightmap_import.hpp>
#include <fuhglgraphics/procedural/geo_features.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include <fuhgl/skybox.hpp>

#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>
// debug aid: print a symbolized backtrace when the headless llvmpipe render segfaults in CI
static void segvHandler(int) {
    void* bt[64];
    const int n = backtrace(bt, 64);
    backtrace_symbols_fd(bt, n, STDERR_FILENO);
    _exit(139);
}
#endif

namespace {

struct Args {
    std::string prefix = "g31_worldgen";
    int width = 1280, height = 720, frames = 16;
    unsigned seed = 777u;
    int vegetationVariants = 0; ///< C3b: --vegetation-variants N (shared vegetation prototypes)
    int cityHouseVariants = 0;  ///< C5: --city-house-variants N (shared city-house prototypes)
    fuhglgraphics::procedural::Era era = fuhglgraphics::procedural::Era::Modern; ///< --era modern|medieval|antique
    std::string mode = "both"; // both | landscape | city | pipeline | houses | village | world (= panorama) | tropical |
                               // stages | daycycle | rain | wildfire | firestory (see docs/demos.md)
    std::string style = "town"; // village | town | highrise (city house style)
    std::string surface = "asphalt"; // asphalt | cobble | paving | dirt (city road surface)
    std::string fx = "all"; // village extra effects: all | none | comma list (hbao,ssr,bloom,volumetric,wetness)
    bool wet = false; // wet roads: dark + reflective
    bool liveSim = false; // --live-sim: wildfire terrain tint sampled live from the sim field atlas (12d), not baked
    std::string only; // --mode daycycle / rain: render only this shot (e.g. "night", "street")
    std::string heightmap; // --heightmap file: landscape mode on real elevation data (heightmap_import.hpp)
    float verticalExaggeration = 1.f; // --vertical-exaggeration (imported relief)
    float waterMeters = 0.f;          // --water-meters (imported terrain: water surface in meters)
    std::string osm;                  // --osm features.json: OSM rivers/lakes/roads (geo_features.hpp)
    float worldSize = 0.f;            // --world-size N (imported terrain; -1 = real extent, 1 unit = 1 m)
    int grid = 0;                     // --grid N (imported terrain resolution)
    int settlements = -1;             // --settlements N (procedural hamlets; -1 = default)
    int trees = -1;                   // --trees N (landscape tree count; -1 = default)
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc) a.seed = static_cast<unsigned>(std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--vegetation-variants") == 0 && i + 1 < argc) a.vegetationVariants = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--city-house-variants") == 0 && i + 1 < argc) a.cityHouseVariants = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--mode") == 0 && i + 1 < argc) a.mode = argv[++i];
        else if (std::strcmp(argv[i], "--style") == 0 && i + 1 < argc) a.style = argv[++i];
        else if (std::strcmp(argv[i], "--surface") == 0 && i + 1 < argc) a.surface = argv[++i];
        else if (std::strcmp(argv[i], "--fx") == 0 && i + 1 < argc) a.fx = argv[++i];
        else if (std::strcmp(argv[i], "--wet") == 0) a.wet = true;
        else if (std::strcmp(argv[i], "--live-sim") == 0) a.liveSim = true;
        else if (std::strcmp(argv[i], "--era") == 0 && i + 1 < argc) {
            if (!fuhglgraphics::procedural::eraFromName(argv[++i], a.era))
                std::fprintf(stderr, "worldgen_screenshot: unknown --era '%s' (modern|medieval|antique)\n", argv[i]);
        }
        else if (std::strcmp(argv[i], "--only") == 0 && i + 1 < argc) a.only = argv[++i];
        else if (std::strcmp(argv[i], "--heightmap") == 0 && i + 1 < argc) a.heightmap = argv[++i];
        else if (std::strcmp(argv[i], "--vertical-exaggeration") == 0 && i + 1 < argc)
            a.verticalExaggeration = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--water-meters") == 0 && i + 1 < argc)
            a.waterMeters = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--osm") == 0 && i + 1 < argc) a.osm = argv[++i];
        else if (std::strcmp(argv[i], "--world-size") == 0 && i + 1 < argc)
            a.worldSize = std::strcmp(argv[i + 1], "real") == 0 ? (++i, -1.f) : static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--grid") == 0 && i + 1 < argc) a.grid = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--settlements") == 0 && i + 1 < argc) a.settlements = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--trees") == 0 && i + 1 < argc) a.trees = std::atoi(argv[++i]);
    }
    return a;
}

fuhglgraphics::procedural::RoadSurface surfaceFromName(const std::string& name) {
    using fuhglgraphics::procedural::RoadSurface;
    if (name == "cobble") return RoadSurface::Cobble;
    if (name == "paving") return RoadSurface::Paving;
    if (name == "dirt") return RoadSurface::Dirt;
    return RoadSurface::Asphalt;
}

void aimAt(fuhgl::FirstPersonCamera& cam, const fuhgl::math::Vec3& target) {
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(target - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);
}

// G39c: per-frame ambient life tick of the active scene (set by AmbientLifeHook while a
// mode's AmbientLifeLayer is alive) — every rendered frame advances + re-uploads the life.
std::function<void(float, const fuhgl::math::Vec3&)> g_ambientLifeTick;

/// Distance fog of renderToPng() (per world unit); imported real-scale worlds thin it out.
float gFogDensity = 0.0009f;

bool renderToPng(fuhglgraphics::scene::Scene& scn, fuhgl::FirstPersonCamera& cam,
                 fuhglgraphics::render::DeferredRenderer& renderer, int frames, int width, int height,
                 const std::string& outPath, fuhglgraphics::water::WaterSurface* water = nullptr,
                 const fuhgl::render::Environment* env = nullptr,
                 fuhglgraphics::weather::WeatherSystem* weather = nullptr,
                 float sunDiskBoost = 1.f, float exposureOverride = 0.f,
                 const std::function<void(float)>& perFrame = nullptr) {
    using namespace fuhglgraphics;
    for (int i = 0; i < frames; ++i) {
        scene::FrameData frame;
        scn.fillFrame(frame, &cam, width, height);
        frame.view.env = env; // IBL environment baked from the sky cubemap
        frame.effects.applyTo(renderer);
        // a G38 weather state overwrites EffectParams::exposure (exposureScale) in fillFrame,
        // so an explicit exposure has to be applied after applyTo()
        if (exposureOverride > 0.f) renderer.exposure = exposureOverride;
        if (!frame.weather) { // a G38 weather state owns fog/sun/sky itself
            frame.view.fogColor = {0.80f, 0.83f, 0.90f};
            frame.view.fogDensity = gFogDensity;
        }
        if (weather) {
            // HDR-boost the sun disk of a low sun so bloom picks up the sunset glow
            frame.view.sunColor = frame.view.sunColor * sunDiskBoost;
            weather->update(1.f / 60.f);
            renderer.skyTime += 1.f / 60.f;
            renderer.volumetricTime = renderer.skyTime;
        }
        if (water) water->update(1.f / 60.f);
        if (perFrame) perFrame(1.f / 60.f);
        if (g_ambientLifeTick) g_ambientLifeTick(1.f / 60.f, cam.position);
        renderer.setInstanceBatches(&frame.instanceBatches); // C2 culled instancing
        renderer.setFires(frame.fires.empty() ? nullptr : &frame.fires); // G44 (FireComponent)
        renderer.setFlowWater(frame.flowWater.empty() ? nullptr : &frame.flowWater); // geo rivers / lakes
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface,
                        frame.weather, &frame.simTint);
        renderer.setFires(nullptr);
        renderer.setFlowWater(nullptr);
    }
    fuhgl::gl::flush();
    renderer.output().bind();
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 4, 0);
    fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                          pixels.data());
    return fuhglgraphics::screenshot::writePng(outPath.c_str(), pixels.data(), width, height);
}

// arena owning all uploaded meshes of one scene
struct MeshArena {
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> meshes;
    fuhgl::render::Mesh* add(const fuhgl::render::MeshData& md) {
        meshes.push_back(std::make_unique<fuhgl::render::Mesh>());
        meshes.back()->setMeshData(md);
        return meshes.back().get();
    }
};

void addMeshNode(fuhglgraphics::scene::Scene& scene, MeshArena& arena, const std::string& name,
                 const fuhgl::render::MeshData& md, const fuhgl::math::Vec3& albedo, float roughness,
                 std::uint32_t materialId, bool castShadow) {
    fuhglgraphics::scene::Node& n = scene.root().createChild(name);
    fuhglgraphics::scene::MeshEntry& e = n.attach<fuhglgraphics::scene::MeshComponent>().addMesh(arena.add(md));
    e.albedo = albedo;
    e.roughness = roughness;
    e.materialId = materialId;
    e.castShadow = castShadow;
}

// --- G39 ambient life: causal clutter (G39a) + life zones (G39b) --------------------------

// Bakes all clutter items into one static mesh (per-item transform applied, vertex colors
// already encode the kind) so the whole scatter costs a single draw call.
fuhgl::render::MeshData bakeClutterMesh(const std::vector<fuhglgraphics::procedural::ClutterItem>& clutter) {
    fuhgl::render::MeshData out;
    for (const auto& c : clutter) {
        const fuhgl::math::Mat4 m = fuhgl::math::translate(c.position) *
                                    fuhgl::math::rotateY(c.rotY) *
                                    fuhgl::math::scale({c.scale, c.scale, c.scale});
        const fuhgl::math::Mat3 m3(m);
        const std::uint32_t base = static_cast<std::uint32_t>(out.vertexCount());
        for (std::size_t i = 0; i < c.mesh.vertexCount(); ++i) {
            const float* v = &c.mesh.vertices[i * 11];
            const fuhgl::math::Vec4 p = m * fuhgl::math::Vec4{v[0], v[1], v[2], 1.f};
            const fuhgl::math::Vec3 n = fuhgl::math::normalize(m3 * fuhgl::math::Vec3{v[3], v[4], v[5]});
            const float nv[11] = {p.x, p.y, p.z, n.x, n.y, n.z, v[6], v[7], v[8], v[9], v[10]};
            out.vertices.insert(out.vertices.end(), nv, nv + 11);
        }
        for (const std::uint32_t idx : c.mesh.indices) out.indices.push_back(base + idx);
    }
    return out;
}

void attachClutter(fuhglgraphics::scene::Scene& scene, MeshArena& arena,
                   const std::vector<fuhglgraphics::procedural::ClutterItem>& clutter) {
    if (clutter.empty()) return;
    addMeshNode(scene, arena, "clutter", bakeClutterMesh(clutter), {1.f, 1.f, 1.f}, 0.95f, 32, false);
}

// Re-scatters causal clutter on a post-processed world (village/panorama flatten pads and
// carve roads after generateWorld): reads the FINAL heightmap/flow/humidity/biome/road mask
// and the current tree + building spots.
std::vector<fuhglgraphics::procedural::ClutterItem>
rescatterClutter(const fuhglgraphics::procedural::GeneratedWorld& world,
                 const std::vector<float>* roadMask,
                 const std::vector<fuhglgraphics::procedural::PlacedMesh>& trees,
                 const std::vector<fuhgl::math::Vec2>& buildingSpots,
                 int maxItems, unsigned seed) {
    namespace pr = fuhglgraphics::procedural;
    pr::ClutterInput in;
    in.heightmap = &world.heightmap;
    in.gridW = world.gridW;
    in.gridH = world.gridH;
    in.sizeX = world.sizeX;
    in.sizeZ = world.sizeZ;
    in.heightScale = world.heightScale;
    in.waterLevel = world.waterLevelWorld / world.heightScale;
    in.flow = &world.flowmap;
    in.humidity = world.humidity.empty() ? nullptr : &world.humidity;
    in.biome = world.biome.empty() ? nullptr : &world.biome;
    in.roadMask = roadMask;
    for (const auto& t : trees) in.treeSpots.push_back({t.position.x, t.position.z});
    in.treeRadii.assign(trees.size(), 3.2f);
    in.buildingSpots = buildingSpots;
    pr::ClutterGenParams cp;
    cp.maxItems = maxItems;
    cp.seed = seed;
    pr::ClutterGenerator cg;
    return cg.generate(in, cp);
}

// G39c ambient life runtime: the LifeZones of the world as running sims (one shared wind,
// fixed 1/60 s steps) whose per-frame geometry is re-uploaded into two dynamic meshes —
// vertex-colored critters/particles + an emissive firefly-spark mesh.
struct AmbientLifeLayer {
    std::unique_ptr<fuhglgraphics::procedural::AmbientLifeSystem> sys;
    fuhgl::render::Mesh body, glow;
    fuhgl::render::MeshData bodyData, glowData;

    // (re)builds the sims for `zones` (default: the world's zones); meshes stay attached
    bool rebuild(const fuhglgraphics::procedural::GeneratedWorld& world,
                 const std::vector<fuhglgraphics::procedural::LifeZone>* zones = nullptr) {
        namespace pr = fuhglgraphics::procedural;
        const std::vector<pr::LifeZone>& zs = zones ? *zones : world.lifeZones;
        if (zs.empty()) return false;
        if (zones) {
            const pr::GeneratedWorld* w = &world;
            pr::AmbientLifeParams lp;
            lp.seed = world.seed ^ 0xA11Fu;
            sys = std::make_unique<pr::AmbientLifeSystem>(
                zs, world.windParams, [w](float x, float z) { return w->heightAt(x, z); },
                world.waterLevelWorld > 0.f ? world.waterLevelWorld : -1e9f, lp);
        } else {
            sys = std::make_unique<pr::AmbientLifeSystem>(pr::AmbientLifeSystem::fromWorld(world));
        }
        refresh(zs.front().center);
        return true;
    }
    void attach(fuhglgraphics::scene::Scene& scene, const fuhglgraphics::procedural::GeneratedWorld& world,
                const std::vector<fuhglgraphics::procedural::LifeZone>* zones = nullptr) {
        if (!rebuild(world, zones)) return;
        fuhglgraphics::scene::Node& n = scene.root().createChild("ambient_life");
        fuhglgraphics::scene::MeshComponent& mc = n.attach<fuhglgraphics::scene::MeshComponent>();
        fuhglgraphics::scene::MeshEntry& be = mc.addMesh(&body);
        be.albedo = {1.f, 1.f, 1.f};
        be.roughness = 0.75f;
        be.subsurface = 0.35f; // thin wings / leaves glow when back-lit
        be.castShadow = false;
        be.materialId = 32;
        fuhglgraphics::scene::MeshEntry& ge = mc.addMesh(&glow);
        ge.albedo = {1.f, 0.9f, 0.45f};
        ge.emissive = {4.f, 3.4f, 1.2f};
        ge.castShadow = false;
        ge.materialId = 32;
        std::fprintf(stderr, "worldgen_screenshot: ambient life: %d entities (%zu flocks, %zu schools, "
                             "%zu swarms, %zu firefly swarms, %zu particle volumes)\n",
                     sys->entityCount(), sys->birdFlocks().size(), sys->fishSchools().size(),
                     sys->insectSwarms().size(), sys->fireflySwarms().size(), sys->particleSims().size());
    }
    // re-simulate and re-upload for the current viewer (empty frames keep one degenerate tri)
    void refresh(const fuhgl::math::Vec3& viewer) {
        if (!sys) return;
        sys->setViewer(viewer);
        sys->buildMesh(bodyData, glowData, viewer);
        for (fuhgl::render::MeshData* md : {&bodyData, &glowData})
            if (md->vertexCount() == 0) {
                const float v[11] = {viewer.x, viewer.y - 1000.f, viewer.z, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
                for (int k = 0; k < 3; ++k) md->vertices.insert(md->vertices.end(), v, v + 11);
                md->indices = {0u, 1u, 2u};
            }
        body.setMeshData(bodyData);
        glow.setMeshData(glowData);
    }
    void step(float dt, const fuhgl::math::Vec3& viewer) {
        if (!sys) return;
        sys->update(dt);
        refresh(viewer);
    }
};

// RAII: routes renderToPng's per-frame tick to a layer for the lifetime of a mode's scene.
struct AmbientLifeHook {
    explicit AmbientLifeHook(AmbientLifeLayer& l) {
        g_ambientLifeTick = [&l](float dt, const fuhgl::math::Vec3& viewer) { l.step(dt, viewer); };
    }
    ~AmbientLifeHook() { g_ambientLifeTick = nullptr; }
    AmbientLifeHook(const AmbientLifeHook&) = delete;
    AmbientLifeHook& operator=(const AmbientLifeHook&) = delete;
};

// Village/world scenes are edited after generateWorld (flattened plateaus, a hand-placed
// village): ground-level zones inside a settlement move out of it, and a swallow flock
// circles above each given settlement center (unless a flock is already close).
void adaptLifeZones(std::vector<fuhglgraphics::procedural::LifeZone>& zones,
                    const fuhglgraphics::procedural::GeneratedWorld& world,
                    const std::vector<std::pair<fuhgl::math::Vec2, float>>& settlements) {
    using fuhglgraphics::procedural::LifeZone;
    for (auto& z : zones) {
        if (z.kind == LifeZone::Kind::BirdFlock || z.kind == LifeZone::Kind::FishSchool) continue;
        for (const auto& [c, r] : settlements) {
            const float dx = z.center.x - c.x, dz = z.center.z - c.y;
            const float d = std::hypot(dx, dz);
            const float need = r + z.radius * 0.6f + 4.f;
            if (d >= need) continue;
            const float ux = d > 1e-3f ? dx / d : 1.f, uz = d > 1e-3f ? dz / d : 0.f;
            const float lift = z.center.y - world.heightAt(z.center.x, z.center.z);
            z.center.x = c.x + ux * need;
            z.center.z = c.y + uz * need;
            z.center.y = world.heightAt(z.center.x, z.center.z) + lift;
        }
    }
    for (const auto& [c, r] : settlements) {
        bool near = false;
        for (const auto& z : zones)
            if (z.kind == LifeZone::Kind::BirdFlock && std::hypot(z.center.x - c.x, z.center.z - c.y) < r + 10.f)
                near = true;
        if (near) continue;
        LifeZone z;
        z.kind = LifeZone::Kind::BirdFlock;
        z.center = {c.x, world.heightAt(c.x, c.y) + 14.f, c.y};
        z.radius = std::max(16.f, r * 0.8f);
        z.count = 16;
        zones.push_back(z);
    }
}

void printLifeZones(const std::vector<fuhglgraphics::procedural::LifeZone>& zones) {
    static const char* names[] = {"bird-flock", "fish-school", "insect-swarm", "fireflies", "ambient-particles"};
    for (const auto& z : zones)
        std::fprintf(stderr,
                     "worldgen_screenshot: lifezone %s at (%.1f, %.1f, %.1f) r=%.1f count=%d ambientKind=%d\n",
                     names[static_cast<int>(z.kind)], z.center.x, z.center.y, z.center.z, z.radius,
                     z.count, z.ambientKind);
}

// --- procedural textures for the houses (POM brick walls, shingle roofs) ----------------

std::uint32_t hashPx(int x, int y, std::uint32_t seed) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8DA6B343u ^ static_cast<std::uint32_t>(y) * 0xD8163841u ^ seed;
    h ^= h >> 13; h *= 0x9E3779B1u; h ^= h >> 16;
    return h;
}

fuhgl::Texture makeTex(int size, std::uint32_t seed, const std::function<void(int, int, float, unsigned char*)>& px) {
    std::vector<unsigned char> data(static_cast<std::size_t>(size) * size * 4, 0);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            px(x, y, (hashPx(x, y, seed) & 0xffu) / 255.f, &data[(static_cast<std::size_t>(y) * size + x) * 4]);
    fuhgl::Texture t(fuhgl::Texture::Target::Tex2D);
    t.bind();
    t.setImage2D(0, fuhgl::gl::GL_RGBA8, size, size, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                 data.data());
    t.generateMipmap();
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_REPEAT);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_REPEAT);
    return t;
}

// upload a raw RGBA8 image (w*h*4 bytes, row-major) as a 2D texture
fuhgl::Texture makeTexFromRGBA(int w, int h, const std::vector<unsigned char>& rgba) {
    fuhgl::Texture t(fuhgl::Texture::Target::Tex2D);
    t.bind();
    t.setImage2D(0, fuhgl::gl::GL_RGBA8, w, h, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                 rgba.data());
    t.generateMipmap();
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return t;
}

// blend the GeneratedWorld splatmap weights (R vegetation / G rock / B sand / A snow) into an
// RGB albedo texture. The vegetation channel is colored by a soft Whittaker blend over the
// world's temperature/humidity maps (desert/grassland/forest/jungle/taiga/tundra — smooth
// transitions, no hard biome borders), rock gets sediment strata bands by world height, and
// river-sink ponds (pondMask) render as dark wet mud. A production terrain shader would
// instead mix 4 material textures with these weights (triplanar on steep slopes).
fuhgl::Texture makeSplatAlbedoTex(const fuhglgraphics::procedural::GeneratedWorld& world,
                                  const std::function<fuhgl::math::Vec3(const fuhgl::math::Vec3&, float, float)>& tint = nullptr) {
    using fuhglgraphics::procedural::GeneratedWorld;
    const int g = world.gridW;
    const fuhgl::math::Vec3 rock{0.42f, 0.40f, 0.38f}, sand{0.62f, 0.55f, 0.40f},
        snow{0.92f, 0.94f, 0.98f}, mud{0.16f, 0.13f, 0.10f};
    // Whittaker biome centers in (temperature, humidity) space + base colors
    struct BiomeC { float t, h; fuhgl::math::Vec3 c; };
    const BiomeC biomes[] = {
        {0.90f, 0.15f, {0.76f, 0.66f, 0.42f}}, // Desert
        {0.55f, 0.30f, {0.30f, 0.46f, 0.16f}}, // Grassland
        {0.50f, 0.65f, {0.16f, 0.36f, 0.14f}}, // Forest
        {0.85f, 0.80f, {0.10f, 0.30f, 0.12f}}, // Jungle
        {0.20f, 0.60f, {0.14f, 0.28f, 0.18f}}, // Taiga
        {0.10f, 0.25f, {0.45f, 0.44f, 0.40f}}, // Tundra
    };
    const bool hasClimate = world.temperature.size() == world.heightmap.size();
    std::vector<unsigned char> data(static_cast<std::size_t>(g) * g * 4, 0);
    for (int j = 0; j < g; ++j)
        for (int i = 0; i < g; ++i) {
            const std::size_t s = (static_cast<std::size_t>(i) + g * j) * 4;
            const float r = world.splatmap[s + 0] / 255.f, gr = world.splatmap[s + 1] / 255.f,
                        b = world.splatmap[s + 2] / 255.f, a = world.splatmap[s + 3] / 255.f;
            // soft Whittaker vegetation color from temperature/humidity (falloff weights)
            fuhgl::math::Vec3 veg{0.24f, 0.42f, 0.15f};
            if (hasClimate) {
                const float t = world.temperature[s / 4], h = world.humidity[s / 4];
                float wsum = 0.f;
                fuhgl::math::Vec3 acc{0.f, 0.f, 0.f};
                for (const BiomeC& bc : biomes) {
                    const float dt = t - bc.t, dh = h - bc.h;
                    const float d2 = dt * dt + dh * dh;
                    const float w = std::max(0.f, 1.f - d2 / 0.2f); // ~0.45 radius falloff
                    acc = acc + bc.c * (w * w);
                    wsum += w * w;
                }
                if (wsum > 1e-5f) veg = acc * (1.f / wsum);
            }
            // sediment strata in the rock channel: horizontal bands warped by noise, keyed on
            // world height (like Grand Canyon layers in cliffs)
            fuhgl::math::Vec3 rockC = rock;
            if (gr > 0.01f) {
                const float worldY = world.heightmap[s / 4] * world.heightScale;
                const float n = (hashPx(i * 3, j * 3, 77u) & 0xffu) / 255.f;
                const float band = 0.72f + 0.28f * std::sin(worldY * 1.8f + n * 6.2831f);
                rockC = rock * band;
            }
            const float sum = std::max(0.0001f, r + gr + b + a);
            fuhgl::math::Vec3 c = (veg * r + rockC * gr + sand * b + snow * a) * (1.f / sum);
            if (!world.pondMask.empty() && world.pondMask[s / 4]) c = c * 0.3f + mud * 0.7f; // pond
            // phase 12b: world-simulation state (burn scars, drought) on top of the biome colors
            if (tint)
                c = tint(c, (static_cast<float>(i) / (g - 1) - 0.5f) * world.sizeX,
                         (static_cast<float>(j) / (g - 1) - 0.5f) * world.sizeZ);
            // slight per-texel variation so large flat areas do not look flat
            const std::uint32_t n = hashPx(i, j, 99u);
            c = c * (0.92f + 0.16f * ((n & 0xffu) / 255.f));
            unsigned char* o = &data[s];
            o[0] = static_cast<unsigned char>(std::min(1.f, c.x) * 255.f);
            o[1] = static_cast<unsigned char>(std::min(1.f, c.y) * 255.f);
            o[2] = static_cast<unsigned char>(std::min(1.f, c.z) * 255.f);
            o[3] = 255;
        }
    return makeTexFromRGBA(g, g, data);
}

// Neutral height-ramp albedo for the early pipeline stages (Terrain / Hydrology), where the
// climate stage has not produced a splatmap yet: low ground dark soil, high ground pale rock.
fuhgl::Texture makeHeightAlbedoTex(const fuhglgraphics::procedural::GeneratedWorld& world) {
    const int g = world.gridW;
    std::vector<unsigned char> data(static_cast<std::size_t>(g) * g * 4, 255);
    const fuhgl::math::Vec3 low{0.30f, 0.25f, 0.19f}, high{0.74f, 0.72f, 0.68f};
    for (int j = 0; j < g; ++j)
        for (int i = 0; i < g; ++i) {
            const std::size_t s = static_cast<std::size_t>(i) + static_cast<std::size_t>(g) * j;
            const float h = std::min(1.f, std::max(0.f, world.heightmap[s]));
            const float t = h * h * (3.f - 2.f * h); // smoothstep
            const std::uint32_t n = hashPx(i, j, 99u);
            const float v = 0.94f + 0.12f * ((n & 0xffu) / 255.f);
            data[s * 4 + 0] = static_cast<unsigned char>(std::min(1.f, (low.x + (high.x - low.x) * t) * v) * 255.f);
            data[s * 4 + 1] = static_cast<unsigned char>(std::min(1.f, (low.y + (high.y - low.y) * t) * v) * 255.f);
            data[s * 4 + 2] = static_cast<unsigned char>(std::min(1.f, (low.z + (high.z - low.z) * t) * v) * 255.f);
        }
    return makeTexFromRGBA(g, g, data);
}

// static grid mesh built from a GeneratedWorld heightmap (pos3/normal3/color3/uv2 per vertex,
// uv = grid uv so the splatmap texture maps 1:1 onto the cells). In a production scene the
// terrain comes from scene::TerrainComponent (LodMesh LOD over the same heightmap).
// static grid mesh from a raw heightmap (pos3/normal3/color3/uv2 per vertex, uv = grid uv).
// In a production scene with a huge world use scene::TerrainComponent (LodMesh LOD) over the
// same heightmap instead; for the headless shots a static mesh keeps the render deterministic.
fuhgl::render::MeshData terrainMeshDataRaw(const std::vector<float>& heightmap, int gw, int gh,
                                           float sizeX, float sizeZ, float heightScale) {
    fuhgl::render::MeshData md;
    md.vertices.reserve(static_cast<std::size_t>(gw) * gh * fuhgl::render::MeshData::kFloatsPerVertex);
    const float cellX = sizeX / (gw - 1), cellZ = sizeZ / (gh - 1);
    auto hAt = [&](int x, int z) {
        x = std::min(gw - 1, std::max(0, x));
        z = std::min(gh - 1, std::max(0, z));
        return heightmap[static_cast<std::size_t>(x) + gw * z] * heightScale;
    };
    for (int j = 0; j < gh; ++j)
        for (int i = 0; i < gw; ++i) {
            const float x = -sizeX * 0.5f + i * cellX;
            const float z = -sizeZ * 0.5f + j * cellZ;
            const float y = hAt(i, j);
            const float dfdx = (hAt(i + 1, j) - hAt(i - 1, j)) / (2.f * cellX);
            const float dfdz = (hAt(i, j + 1) - hAt(i, j - 1)) / (2.f * cellZ);
            const fuhgl::math::Vec3 n = fuhgl::math::normalize({-dfdx, 1.f, -dfdz});
            const float vert[fuhgl::render::MeshData::kFloatsPerVertex] = {
                x, y, z, n.x, n.y, n.z, 1.f, 1.f, 1.f,
                static_cast<float>(i) / (gw - 1), static_cast<float>(j) / (gh - 1)};
            md.vertices.insert(md.vertices.end(), vert,
                               vert + fuhgl::render::MeshData::kFloatsPerVertex);
        }
    for (int j = 0; j < gh - 1; ++j)
        for (int i = 0; i < gw - 1; ++i) {
            const unsigned v00 = static_cast<unsigned>(j * gw + i), v10 = v00 + 1,
                           v01 = v00 + gw, v11 = v01 + 1;
            md.indices.push_back(v00); md.indices.push_back(v01); md.indices.push_back(v11);
            md.indices.push_back(v00); md.indices.push_back(v11); md.indices.push_back(v10);
        }
    return md;
}

fuhgl::render::MeshData terrainMeshData(const fuhglgraphics::procedural::GeneratedWorld& w) {
    return terrainMeshDataRaw(w.heightmap, w.gridW, w.gridH, w.sizeX, w.sizeZ, w.heightScale);
}

fuhgl::render::MeshData terrainMeshData(const fuhglgraphics::procedural::CityWorld& w) {
    return terrainMeshDataRaw(w.heightmap, w.gridW, w.gridH, w.sizeX, w.sizeZ, w.heightScale);
}

// normal map from a height function (wrap-around sampling), generic helper for the
// procedural road/facade height maps below
fuhgl::Texture makeNormalFromHeight(int size, const std::function<float(int, int)>& hFn) {
    return makeTex(size, 37u, [&](int x, int y, float, unsigned char* o) {
        const auto at = [&](int xx, int yy) {
            return hFn((xx + size) % size, (yy + size) % size);
        };
        const float dx = (at(x + 1, y) - at(x - 1, y)) * 2.2f;
        const float dy = (at(x, y + 1) - at(x, y - 1)) * 2.2f;
        const fuhgl::math::Vec3 n = fuhgl::math::normalize({-dx, -dy, 1.f});
        o[0] = static_cast<unsigned char>((n.x * 0.5f + 0.5f) * 255.f);
        o[1] = static_cast<unsigned char>((n.y * 0.5f + 0.5f) * 255.f);
        o[2] = static_cast<unsigned char>((n.z * 0.5f + 0.5f) * 255.f);
        o[3] = 255;
    });
}




// one procedural road surface set: albedo + height + normal (POM for the structured surfaces).
// The generator already gave the street slabs world-space uv (uvScale per surface), so the
// texture tiles in world units; wet roads are darkened by the generator vertex color and get
// a reflective material (low roughness + metallic) app-side.
struct RoadTexSet {
    fuhgl::Texture albedo, height, normal;
    bool pom = false; // attach heightMap + parallax params for this surface
};

RoadTexSet makeRoadTexSet(fuhglgraphics::procedural::RoadSurface surf, int size) {
    using fuhglgraphics::procedural::RoadSurface;
    RoadTexSet t;
    std::vector<float> h(static_cast<std::size_t>(size) * size, 0.5f);
    std::vector<float> tone(static_cast<std::size_t>(size) * size, 1.f);
    auto cellHash = [&](int cx, int cy, std::uint32_t seed) {
        return (hashPx(cx, cy, seed) & 0xffu) / 255.f;
    };
    if (surf == RoadSurface::Cobble) {
        // rounded cobblestones on a 6x6 cell grid, mortar in the gaps; height = dome per stone
        const int cells = 6;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const float fx = static_cast<float>(x) / size * cells;
                const float fy = static_cast<float>(y) / size * cells;
                const int cx = static_cast<int>(fx), cy = static_cast<int>(fy);
                const float ox = (cellHash(cx, cy, 101u) - 0.5f) * 0.36f;
                const float oy = (cellHash(cx, cy, 202u) - 0.5f) * 0.36f;
                const float dx = fx - cx - 0.5f - ox, dy = fy - cy - 0.5f - oy;
                const float d = std::sqrt(dx * dx + dy * dy);
                const float r = 0.44f;
                const std::size_t i = static_cast<std::size_t>(y) * size + x;
                tone[i] = 0.75f + 0.45f * cellHash(cx, cy, 303u);
                // height convention 1 = surface: rounded stone crowns, mortar joints ~2 cm below
                // (a fully deep joint reads as a hole field under POM)
                if (d >= r) h[i] = 0.35f; // mortar gap
                else h[i] = 0.45f + 0.55f * std::sqrt(std::max(0.f, 1.f - (d / r) * (d / r))); // dome
            }
        t.pom = true;
        t.albedo = makeTex(size, 11u, [&](int x, int y, float, unsigned char* o) {
            const std::size_t i = static_cast<std::size_t>(y) * size + x;
            if (h[i] < 0.4f) { o[0] = 42; o[1] = 40; o[2] = 38; } // mortar
            else {
                const unsigned char v = static_cast<unsigned char>(96 * tone[i] + 40);
                o[0] = v; o[1] = static_cast<unsigned char>(v * 0.97f); o[2] = static_cast<unsigned char>(v * 0.92f);
            }
            o[3] = 255;
        });
    } else if (surf == RoadSurface::Paving) {
        // square paving slabs on a 4x4 grid with beveled edges
        const int cells = 4;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const float fx = static_cast<float>(x) / size * cells;
                const float fy = static_cast<float>(y) / size * cells;
                const int cx = static_cast<int>(fx), cy = static_cast<int>(fy);
                const float lx = fx - cx, ly = fy - cy;
                const float border = std::min(std::min(lx, 1.f - lx), std::min(ly, 1.f - ly));
                const std::size_t i = static_cast<std::size_t>(y) * size + x;
                tone[i] = 0.8f + 0.3f * cellHash(cx, cy, 404u);
                h[i] = border < 0.09f ? 0.4f : 0.4f + 0.6f * std::min(1.f, (border - 0.09f) / 0.12f); // 1 = slab top
            }
        t.pom = true;
        t.albedo = makeTex(size, 23u, [&](int x, int y, float, unsigned char* o) {
            const std::size_t i = static_cast<std::size_t>(y) * size + x;
            if (h[i] < 0.45f) { o[0] = 52; o[1] = 51; o[2] = 49; }
            else {
                const unsigned char v = static_cast<unsigned char>(118 * tone[i] + 30);
                o[0] = v; o[1] = static_cast<unsigned char>(v * 0.985f); o[2] = static_cast<unsigned char>(v * 0.95f);
            }
            o[3] = 255;
        });
    } else if (surf == RoadSurface::Dirt) {
        // mud: brown noise with darker wet ruts
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * size + x;
                const float n = (hashPx(x, y, 505u) & 0xffu) / 255.f;
                const float n2 = (hashPx(x / 3, y / 3, 606u) & 0xffu) / 255.f;
                h[i] = 0.25f + 0.5f * n;
                tone[i] = n2 < 0.35f ? 0.55f : 0.85f + 0.3f * n; // dark ruts
            }
        t.albedo = makeTex(size, 53u, [&](int x, int y, float, unsigned char* o) {
            const std::size_t i = static_cast<std::size_t>(y) * size + x;
            o[0] = static_cast<unsigned char>(118 * tone[i]);
            o[1] = static_cast<unsigned char>(86 * tone[i]);
            o[2] = static_cast<unsigned char>(52 * tone[i]);
            o[3] = 255;
        });
    } else { // Asphalt
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * size + x;
                const float n = (hashPx(x, y, 707u) & 0xffu) / 255.f;
                const float crack = (hashPx(x / 2, y / 2, 808u) & 0xffu) / 255.f;
                h[i] = 0.5f + 0.06f * n;
                tone[i] = crack < 0.045f ? 0.45f : 0.85f + 0.3f * n; // sparse cracks
            }
        t.albedo = makeTex(size, 71u, [&](int x, int y, float, unsigned char* o) {
            const std::size_t i = static_cast<std::size_t>(y) * size + x;
            const unsigned char v = static_cast<unsigned char>(34 * tone[i] + 14);
            o[0] = v; o[1] = v; o[2] = static_cast<unsigned char>(v * 1.06f);
            o[3] = 255;
        });
    }
    t.height = makeTex(size, 91u, [&](int x, int y, float, unsigned char* o) {
        const unsigned char v = static_cast<unsigned char>(h[static_cast<std::size_t>(y) * size + x] * 255.f);
        o[0] = v; o[1] = v; o[2] = v; o[3] = 255;
    });
    t.normal = makeNormalFromHeight(size, [&](int x, int y) {
        return h[static_cast<std::size_t>(y) * size + x];
    });
    return t;
}

// MeshEntry material for the roads mesh of a generated world: surface texture set (+POM for
// structured surfaces) and, when wetRoads, a dark reflective material (IBL + SSR reflections)
void setupRoadEntry(fuhglgraphics::scene::MeshEntry& e, const fuhgl::Texture& albedo,
                    const fuhgl::Texture& height, const fuhgl::Texture& normal, bool pom,
                    bool wet) {
    e.albedo = {1.f, 1.f, 1.f};
    e.albedoTexture = &albedo;
    e.normalMap = &normal;
    if (pom) {
        e.heightMap = &height; // POM parallax for the cobble/paving relief
        e.parallaxScale = 0.035f;
        e.parallaxLayers = 28;
    }
    e.roughness = wet ? 0.12f : 0.92f; // wet asphalt: glossy reflections
    e.metallic = wet ? 0.4f : 0.f;
    e.castShadow = false;
    e.materialId = 3;
}


// G31 weathering (moss / soil splash / rain streaks) for building material IDs 5..8, plus the
// G38 bridge waterline (wet algae band just above `waterLevelWorld` on bridge material ID 10)
void enableWeathering(fuhglgraphics::scene::Scene& scene, float baseY, float humidity,
                      const fuhgl::math::Vec3& soil, float waterLevelWorld = 0.f) {
    scene.root().effects.enable(fuhglgraphics::render::Effect::Weathering);
    scene.root().effects.params.weatherStrength = 0.85f;
    scene.root().effects.params.weatherHumidity = humidity;
    scene.root().effects.params.weatherBaseY = baseY;
    scene.root().effects.params.weatherSoilColor = soil;
    scene.root().effects.params.waterLevelWorld = waterLevelWorld;
    scene.root().effects.params.bridgeWaterlineStrength = 1.f;
}

// reflective window glass entry (PlacedMesh::glassMesh) — metallic + near-zero roughness so
// IBL/SSR produce the sky reflection on the panes
void setupGlassEntry(fuhglgraphics::scene::MeshEntry& e) {
    e.albedo = {0.62f, 0.74f, 0.86f};
    e.roughness = 0.06f;
    e.metallic = 0.9f;
    e.castShadow = false;
    e.materialId = 9;
}


void addSunAndSky(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                  const fuhgl::math::Vec3& sunDir) {
    using namespace fuhglgraphics;
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional(-sunDir, {1.0f, 0.95f, 0.85f}, 3.0f);
    cam.fovY = fuhgl::math::radians(55.f);
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;
    scene.root().effects.enable(render::Effect::Taa);
    scene.root().effects.enable(render::Effect::Upscale);
    scene.root().effects.enable(render::Effect::Tonemap);
    scene.root().effects.enable(render::Effect::CsmShadows);
    scene.root().effects.enable(render::Effect::Ibl);
    scene.root().effects.params.exposure = 1.12f;
    scene.root().effects.params.taaBlend = 0.08f;
    scene.root().effects.params.shadowCenter = {0.f, 8.f, 0.f};
    scene.root().effects.params.shadowRadius = 160.f;
    scene.root().effects.params.shadowZNear = 1.f;
    scene.root().effects.params.shadowZFar = 600.f;
}


// --- house materials: one procedural texture set per facade material and per roof covering
//     (procedural/building_materials.hpp). The HouseGenerator writes METRIC UVs (facade /
//     roof tile meters), so a brick is 25 x 7.5 cm on every wall piece and POM sees one
//     continuous height field (height convention: 1 = surface).
struct HouseTex {
    struct Set {
        fuhgl::Texture albedo, height, normal;
        float pom = 0.02f, rough = 0.85f;
    };
    Set facade[6];
    Set roof[6];
};

fuhgl::Texture makeRepeatTex(int size, const std::vector<unsigned char>& rgba) {
    fuhgl::Texture t = makeTexFromRGBA(size, size, rgba);
    t.bind();
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_REPEAT);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_REPEAT);
    return t;
}

// albedo texels are authored in sRGB: upload as GL_SRGB8_ALPHA8 so the G-buffer samples linear
// color (an RGBA8 upload would light the sRGB values as linear -> pale, washed-out materials)
fuhgl::Texture makeSrgbRepeatTex(int size, const std::vector<unsigned char>& rgba) {
    constexpr fuhgl::gl::GLenum kSrgb8Alpha8 = 0x8C43; // GL_SRGB8_ALPHA8
    fuhgl::Texture t(fuhgl::Texture::Target::Tex2D);
    t.bind();
    t.setImage2D(0, kSrgb8Alpha8, size, size, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, rgba.data());
    t.generateMipmap();
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_REPEAT);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_REPEAT);
    return t;
}

void fillSet(HouseTex::Set& set, const fuhglgraphics::procedural::MaterialTextureSet& ms) {
    set.albedo = makeSrgbRepeatTex(ms.size, ms.albedo);
    set.height = makeRepeatTex(ms.size, ms.height);
    set.normal = makeRepeatTex(ms.size, ms.normal);
    set.pom = ms.parallaxScale;
    set.rough = ms.roughness;
}

void makeHouseTex(HouseTex& t, int size) {
    namespace pr = fuhglgraphics::procedural;
    for (int i = 0; i < 6; ++i) {
        fillSet(t.facade[i], pr::makeFacadeTextures(static_cast<pr::FacadeMaterial>(i), size));
        fillSet(t.roof[i], pr::makeRoofTextures(static_cast<pr::RoofMaterial>(i), size));
    }
}

void setupTexturedEntry(fuhglgraphics::scene::MeshEntry& e, const HouseTex::Set& set, std::uint32_t mid) {
    e.albedo = {1.f, 1.f, 1.f};
    e.albedoTexture = &set.albedo;
    e.normalMap = &set.normal;
    e.heightMap = &set.height; // POM
    e.parallaxScale = set.pom;
    e.parallaxLayers = 24;
    e.roughness = set.rough;
    e.castShadow = true;
    e.materialId = mid;
}

// one house = walls (facade set + POM) + glass + details + interior + doors + roof (covering set)
void attachHouseParts(fuhglgraphics::scene::MeshComponent& mc, MeshArena& arena, const HouseTex& tex,
                      const fuhgl::render::MeshData& walls, const fuhgl::render::MeshData& glass,
                      const fuhgl::render::MeshData& details, const fuhgl::render::MeshData& interior,
                      const fuhgl::render::MeshData& doors, const fuhgl::render::MeshData& roof,
                      int facade, int roofMaterial) {
    using fuhglgraphics::scene::MeshEntry;
    facade = std::min(5, std::max(0, facade));
    roofMaterial = std::min(5, std::max(0, roofMaterial));
    setupTexturedEntry(mc.addMesh(arena.add(walls)), tex.facade[facade], 5);
    if (glass.vertexCount() > 0) setupGlassEntry(mc.addMesh(arena.add(glass)));
    const auto plain = [&](const fuhgl::render::MeshData& md, float a, float rough) {
        if (md.vertexCount() == 0) return;
        MeshEntry& e = mc.addMesh(arena.add(md));
        e.albedo = {a, a, a};
        e.roughness = rough;
        e.castShadow = true;
        e.materialId = 8;
    };
    plain(details, 1.15f, 0.6f);
    plain(interior, 1.1f, 0.9f);
    plain(doors, 1.2f, 0.5f);
    if (roof.vertexCount() > 0) setupTexturedEntry(mc.addMesh(arena.add(roof)), tex.roof[roofMaterial], 6);
}


// G37 grass: procedural::scatterGrass() over the generated world — eco-driven tuft kinds
// (meadow / lush / dry / alpine), one instanced draw per kind (InstanceLayout::Explicit).
// Generated around every settlement + the world center (the camera views), thinned to the cap.
void attachGrass(fuhglgraphics::scene::Scene& scene, MeshArena& arena,
                 const fuhglgraphics::procedural::GeneratedWorld& world, unsigned seed) {
    namespace pr = fuhglgraphics::procedural;
    pr::GrassParams gp;
    gp.seed = seed;
    gp.density = 7.f;       // tufts per m^2 near the views: a closed lawn at eye level
    gp.maxTufts = 140000;
    for (const auto& s : world.settlements) gp.focus.push_back({s.center, s.radius + 30.f});
    const pr::GrassField field = pr::scatterGrass(world, gp);
    for (const auto& layer : field.layers) {
        fuhglgraphics::scene::Node& gn = scene.root().createChild("grass_" + layer.name);
        gn.instancing.enabled = true;
        gn.instancing.culled = true; // C2: frustum-culled instance batch
        gn.instancing.layout = fuhglgraphics::scene::InstanceLayout::Explicit;
        gn.instancing.transforms = layer.transforms;
        fuhglgraphics::scene::MeshEntry& ge = gn.attach<fuhglgraphics::scene::MeshComponent>().addMesh(arena.add(layer.tuft));
        ge.albedo = {1.f, 1.f, 1.f};
        ge.roughness = 0.95f;
        ge.castShadow = false;
        ge.materialId = 2;
    }
    std::fprintf(stderr, "worldgen_screenshot: grass: %zu tufts in %zu layers\n", field.total, field.layers.size());
}


// G37 plant for a site of a generated world: the environment vector comes from the world
// (temperature / humidity maps, prevailing wind, water within ~8 m), the life form from the
// caller (tree / shrub). Returns branches + leaves merged into one vertex-colored mesh.
fuhgl::render::MeshData ecoPlantMesh(const fuhglgraphics::procedural::GeneratedWorld& world, float x, float z,
                                     fuhglgraphics::procedural::PlantHabit habit, unsigned seed,
                                     float standDensity = 0.3f) {
    namespace pr = fuhglgraphics::procedural;
    const int g = world.gridW;
    const float u = std::min(1.f, std::max(0.f, x / world.sizeX + 0.5f)) * (g - 1);
    const float v = std::min(1.f, std::max(0.f, z / world.sizeZ + 0.5f)) * (g - 1);
    const std::size_t idx = static_cast<std::size_t>(u) + g * static_cast<std::size_t>(v);
    pr::EcoEnvironment eco;
    eco.temperature = world.temperature.empty() ? 0.6f : world.temperature[idx];
    eco.humidity = world.humidity.empty() ? 0.5f : world.humidity[idx];
    eco.windDir = fuhgl::math::normalize(fuhgl::math::Vec3{world.windParams.baseDir.x, 0.f, world.windParams.baseDir.z});
    eco.standDensity = standDensity;
    for (int k = 0; k < 8; ++k) {
        const float a = k * fuhgl::math::kPi * 0.25f;
        if (world.heightAt(x + std::cos(a) * 8.f, z + std::sin(a) * 8.f) < world.waterLevelWorld) eco.waterProximity = 1.f;
    }
    eco.seed = seed;
    pr::VegetationParams vp = pr::VegetationGenerator::randomParams(eco, seed, habit);
    if (habit == pr::PlantHabit::Tree) {
        vp.sca.attractors = 700;
        vp.sca.maxNodes = 1200;
    }
    const pr::VegetationMesh vm = pr::VegetationGenerator().generate(vp);
    fuhgl::render::MeshData md = vm.branches;
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    md.vertices.insert(md.vertices.end(), vm.leaves.vertices.begin(), vm.leaves.vertices.end());
    for (const std::uint32_t i : vm.leaves.indices) md.indices.push_back(base + i);
    return md;
}

} // namespace

// bridge close-up framing: centre + long axis of the densest cluster of bridge geometry
// (20 m voting grid over the vertices). False when there is no bridge.
bool bridgeCluster(const fuhgl::render::MeshData& md, fuhgl::math::Vec3& centre, bool& alongX) {
    const std::size_t nv = md.vertexCount();
    if (nv == 0) return false;
    auto key = [](float x, float z) {
        return (static_cast<long long>(std::floor(x / 20.f)) * 1000003LL) + static_cast<long long>(std::floor(z / 20.f));
    };
    std::vector<long long> keys(nv);
    for (std::size_t i = 0; i < nv; ++i) keys[i] = key(md.vertices[i * 11], md.vertices[i * 11 + 2]);
    std::vector<long long> sorted = keys;
    std::sort(sorted.begin(), sorted.end());
    long long best = sorted[0];
    std::size_t bestN = 0;
    for (std::size_t i = 0; i < sorted.size();) {
        std::size_t j = i;
        while (j < sorted.size() && sorted[j] == sorted[i]) ++j;
        if (j - i > bestN) { bestN = j - i; best = sorted[i]; }
        i = j;
    }
    fuhgl::math::Vec3 c{0.f, 0.f, 0.f}, mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};
    int n = 0;
    for (std::size_t i = 0; i < nv; ++i) {
        if (keys[i] != best) continue;
        const fuhgl::math::Vec3 v{md.vertices[i * 11], md.vertices[i * 11 + 1], md.vertices[i * 11 + 2]};
        c = c + v;
        mn = {std::min(mn.x, v.x), std::min(mn.y, v.y), std::min(mn.z, v.z)};
        mx = {std::max(mx.x, v.x), std::max(mx.y, v.y), std::max(mx.z, v.z)};
        ++n;
    }
    centre = c * (1.f / static_cast<float>(std::max(n, 1)));
    alongX = (mx.x - mn.x) >= (mx.z - mn.z);
    return true;
}

int main(int argc, char** argv) {
    using namespace fuhglgraphics;
#ifndef _WIN32
    std::signal(SIGSEGV, segvHandler);
#endif
    const Args args = parseArgs(argc, argv);
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif

    fuhgl::Window window;
    if (!window.create("fuhglgraphics_worldgen_screenshot", 64, 64)) {
        std::fprintf(stderr, "worldgen_screenshot: no GL context (headless without EGL?)\n");
        return 2;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "worldgen_screenshot: context below GL 3.3\n");
        return 2;
    }

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) return 1;
    renderer.enableCsmShadows(1024, 4);
    renderer.setWaterReflectionScale(0.5f);
    fuhgl::Skybox skybox;
    if (!skybox.create()) std::fprintf(stderr, "worldgen_screenshot: skybox create failed\n");
    const fuhgl::math::Vec3 skyTop{0.20f, 0.38f, 0.72f}, skyHorizon{0.82f, 0.85f, 0.92f};
    skybox.makeGradient(skyTop, skyHorizon, 256);
    if (skybox.texture().id() != 0) renderer.setSkyCubemap(&skybox.texture());
    fuhgl::render::Environment env; // IBL baked from the same sky cubemap
    if (skybox.texture().id() != 0 && !env.createFromCubemap(skybox.texture(), 16, 32, 64))
        std::fprintf(stderr, "worldgen_screenshot: IBL bake failed, continuing without env\n");
    env.intensity = 0.8f;
    renderer.skyTop = skyTop;
    renderer.skyBottom = skyHorizon;

    HouseTex houseTex; // facade + roof material sets (POM), shared by every house below
    makeHouseTex(houseTex, 256);

    fuhgl::FirstPersonCamera cam;
    const bool doLandscape = args.mode == "both" || args.mode == "landscape";
    const bool doCity = args.mode == "both" || args.mode == "city";
    const bool doPipeline = args.mode == "pipeline";
    const bool doHouses = args.mode == "houses"; // HouseGenerator material/climate showcase
    // world (alias: panorama): the composed Mode::World — one generateWorld() call
    // --mode daycycle: the Mode::World village under a G38 weather state at dawn / noon /
    // sunset / night (sun + moon key light, procedural sky with stars, volumetric clouds,
    // god rays + lens flare toward the low sun, lit windows + street lanterns at night)
    const bool dayCycle = args.mode == "daycycle";
    // --mode rain: the Mode::World under rain / thunderstorm / clearing sky — volumetric
    // clouds, rain streaks around the camera, surface-dependent wetness (wet cobbles mirror
    // with puddles, the meadow only darkens), lightning, wet reflections after the rain
    const bool rainMode = args.mode == "rain";
    const bool doWorld = args.mode == "both" || args.mode == "world" || args.mode == "panorama" || dayCycle || rainMode;
    const bool doTropical = args.mode == "tropical";
    // --mode wildfire (phase 12): a landscape after a dry summer; the coupled world simulation
    // (world::WorldSimulation) runs a wildfire driven by wind -> burn scars + drought colors
    // baked into the terrain albedo, burnt trees thinned, the live fire front as G44 fires
    const bool doWildfire = args.mode == "wildfire";

    // --- landscape: generateWorld(Landscape) -> terrain + water + grass + trees + bushes ---
    if (doLandscape) {
        procedural::WorldGenParams p;
        p.era = args.era;
        p.mode = procedural::WorldGenParams::Mode::Landscape;
        p.seed = args.seed;
        p.worldSize = 200.f;
        p.terrainGrid = 129;
        p.terrainHeight = 34.f;   // pronounced mountains
        p.warpStrength = 0.6f;
        p.heightExponent = 0.85f;
        p.waterLevel = 0.30f;     // lake
        p.lakeRadius = 55.f;      // central lake basin
        p.treeCount = 130;
        p.bushCount = 180;
        p.rockCount = 60;
        p.grassBlades = 6000; // GPU-instanced grass blades, weighted by the splatmap below
        p.treeMinDist = 6.f;
        p.riverCount = 14;        // rivers carved from mountain sources down to the lake
        p.terraceSteps = 8;       // mild terracing on high ground (mesa/canyon steps)
        p.terraceStrength = 0.5f;
        p.settlementCount = 4;     // G38: hamlets placed by terrain+climate ...
        p.housesPerSettlement = 8; // ... connected by the organic A* road network
        p.vegetationVariants = args.vegetationVariants;
        p.cityHouseVariants = args.cityHouseVariants;
        if (!args.heightmap.empty()) {
            // geo import: the measured relief replaces the noise terrain; settlements, roads,
            // vegetation and life stay procedural on top of it
            auto hm = std::make_shared<procedural::ImportedHeightmap>();
            std::string err;
            if (!procedural::loadHeightmapFile(args.heightmap, {}, *hm, &err)) {
                std::fprintf(stderr, "worldgen_screenshot: %s\n", err.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: heightmap %s %dx%d, %.1f .. %.1f m, %.2f m/px%s%s\n",
                         args.heightmap.c_str(), hm->width, hm->height, hm->minMeters, hm->maxMeters,
                         hm->metersPerPixel, hm->attribution.empty() ? "" : "\n  data: ",
                         hm->attribution.c_str());
            procedural::WorldGenParams ip = procedural::importedTerrainParams(hm, args.seed);
            ip.era = p.era;
            ip.worldSize = p.worldSize;
            ip.terrainGrid = 193;
            ip.importedVerticalExaggeration = args.verticalExaggeration;
            ip.importedWaterMeters = args.waterMeters;
            ip.treeCount = p.treeCount;
            ip.bushCount = p.bushCount;
            ip.rockCount = p.rockCount;
            ip.grassBlades = p.grassBlades;
            ip.treeMinDist = p.treeMinDist;
            ip.settlementCount = p.settlementCount;
            ip.housesPerSettlement = p.housesPerSettlement;
            ip.vegetationVariants = p.vegetationVariants;
            ip.cityHouseVariants = p.cityHouseVariants;
            if (args.worldSize < 0.f && hm->metersPerPixel > 0.f) // real scale: 1 unit = 1 m
                ip.worldSize = hm->metersPerPixel * static_cast<float>(std::min(hm->width, hm->height) - 1);
            else if (args.worldSize > 0.f)
                ip.worldSize = args.worldSize;
            if (args.grid > 1) ip.terrainGrid = args.grid;
            if (args.settlements >= 0) ip.settlementCount = args.settlements;
            if (args.trees >= 0) {
                ip.treeCount = args.trees;
                ip.bushCount = args.trees;
            }
            if (!args.osm.empty()) {
                auto features = std::make_shared<procedural::GeoFeatures>();
                if (!procedural::loadGeoFeatures(args.osm, *features, &err)) {
                    std::fprintf(stderr, "worldgen_screenshot: %s\n", err.c_str());
                    return 1;
                }
                std::fprintf(stderr,
                             "worldgen_screenshot: osm %s: %zu rivers, %zu lakes, %zu roads, %zu buildings, "
                             "%zu land-use areas\n  data: %s\n",
                             args.osm.c_str(), features->rivers.size(), features->lakes.size(),
                             features->roads.size(), features->buildings.size(), features->landuse.size(),
                             features->attribution.c_str());
                ip.geoFeatures = features;
            }
            std::fprintf(stderr, "worldgen_screenshot: imported world %.0f units, grid %d\n", ip.worldSize, ip.terrainGrid);
            gFogDensity = 0.0009f * std::min(1.f, 400.f / std::max(1.f, ip.worldSize)); // the haze of a 400-unit view
            p = ip;
        }
        procedural::WorldGenReport report;
        procedural::GeneratedWorld world = procedural::generateWorld(p, &report);
        {
            // phase 17: quantized hash after every pipeline stage (CI vs local: the first
            // differing entry names the stage where the worlds diverge)
            // libm probe: hash of the math-library results the generator relies on (CI vs local:
            // a mismatch means the C library returns different last bits on that machine)
            {
                const char* names[] = {"sinf", "cosf", "expf", "powf", "logf", "atan2f", "sin", "exp", "pow"};
                std::fprintf(stderr, "worldgen_screenshot: libm probe");
                for (int fn = 0; fn < 9; ++fn) {
                    std::uint64_t h = 1469598103934665603ull;
                    for (int i = 0; i < 20000; ++i) {
                        const float x = -40.f + 0.0041f * static_cast<float>(i);
                        float r = 0.f;
                        switch (fn) {
                            case 0: r = std::sin(x); break;
                            case 1: r = std::cos(x); break;
                            case 2: r = std::exp(x * 0.1f); break;
                            case 3: r = std::pow(std::fabs(x) + 0.01f, 0.83f); break;
                            case 4: r = std::log(std::fabs(x) + 0.01f); break;
                            case 5: r = std::atan2(x, 3.1f); break;
                            case 6: r = static_cast<float>(std::sin(static_cast<double>(x))); break;
                            case 7: r = static_cast<float>(std::exp(static_cast<double>(x) * 0.1)); break;
                            default: r = static_cast<float>(std::pow(std::fabs(static_cast<double>(x)) + 0.01, 0.83)); break;
                        }
                        std::uint32_t bits = 0;
                        std::memcpy(&bits, &r, sizeof bits);
                        for (int b = 0; b < 4; ++b) { h ^= (bits >> (8 * b)) & 0xffu; h *= 1099511628211ull; }
                    }
                    std::fprintf(stderr, " %s=%08llx", names[fn], static_cast<unsigned long long>(h & 0xffffffffull));
                }
                std::fprintf(stderr, "\n");
            }
            std::fprintf(stderr, "worldgen_screenshot: landscape stage hashes");
            for (const procedural::WorldStageRecord& r : report.stages)
                std::fprintf(stderr, " %s=%016llx", procedural::worldStageName(r.stage),
                             static_cast<unsigned long long>(r.hash));
            std::fprintf(stderr, "\n");
        }
        std::fprintf(stderr,
                     "worldgen_screenshot: landscape seed %u: grid %d, %zu trees, %zu bushes, %zu rocks, "
                     "%zu settlements, %zu hamlet houses, %zu road props, %zu clutter items, %zu life zones\n",
                     args.seed, world.gridW, world.trees.size(), world.bushes.size(),
                     world.rocks.size(), world.settlements.size(), world.buildings.size(),
                     world.roadProps.size(), world.clutter.size(), world.lifeZones.size());
        printLifeZones(world.lifeZones);
        {
            // phase 17: per-stage world hash (CI vs local determinism diagnosis)
            const procedural::WorldHash wh = procedural::worldHash(world);
            std::fprintf(stderr, "worldgen_screenshot: landscape world hash %s", wh.hex().c_str());
            for (const auto& part : wh.parts)
                std::fprintf(stderr, " %s=%016llx", part.first.c_str(), static_cast<unsigned long long>(part.second));
            std::fprintf(stderr, "\n");
        }

        // lake center of the central basin (fallback frame when no settlements were placed).
        // Only the central basin counts as "lake" (the island falloff puts the whole border
        // ring below the water level — that is the outer sea, not the lake)
        float lakeCx = 0.f, lakeCz = 0.f;
        int lakeN = 0;
        const float lakeSearchR =
            p.lakeRadius > 0.f ? p.lakeRadius * 1.25f : p.worldSize * 0.38f;
        for (int j = 0; j < world.gridH; ++j)
            for (int i = 0; i < world.gridW; ++i) {
                if (world.heightmap[static_cast<std::size_t>(i) + world.gridW * j] < p.waterLevel) {
                    const float x = (static_cast<float>(i) / (world.gridW - 1) - 0.5f) * world.sizeX;
                    const float z = (static_cast<float>(j) / (world.gridH - 1) - 0.5f) * world.sizeZ;
                    if (std::hypot(x, z) > lakeSearchR) continue;
                    lakeCx += x;
                    lakeCz += z;
                    ++lakeN;
                }
            }
        if (lakeN > 0) {
            lakeCx /= lakeN;
            lakeCz /= lakeN;
        }
        // Scatter is removed around the camera so no tree can cross the near plane
        // (that renders as a green star blob).
        // frame the most important settlement: its hamlet houses, the road corridor with
        // milestones/lanterns and bridges over water — from a low vantage looking along the
        // main road that leaves the hamlet toward the nearest other settlement (the lake and
        // mountains stay in the background; falls back to the lake center without settlements)
        fuhgl::math::Vec2 topSite{lakeCx, lakeCz};
        float topImp = -1.f;
        for (const auto& s : world.settlements)
            if (s.importance > topImp) { topImp = s.importance; topSite = s.center; }
        fuhgl::math::Vec2 roadDir{0.f, -1.f}; // direction of the main road out of the hamlet
        float bestD = 1e9f;
        for (const auto& s : world.settlements) {
            const float d = std::hypot(s.center.x - topSite.x, s.center.y - topSite.y);
            if (d > 1.f && d < bestD) {
                bestD = d;
                roadDir = {(s.center.x - topSite.x) / d, (s.center.y - topSite.y) / d};
            }
        }
        const float siteH = world.heightAt(topSite.x, topSite.y);
        const float camX = topSite.x - roadDir.x * 26.f + 9.f;
        const float camZ = topSite.y - roadDir.y * 26.f + 12.f;
        const float camY = std::max(world.heightAt(camX, camZ), world.waterLevelWorld) + 14.f;
        const auto nearCam = [&](const procedural::PlacedMesh& pm) {
            return std::hypot(pm.position.x - camX, pm.position.z - camZ) < 14.f;
        };
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(), nearCam),
                          world.trees.end());
        world.bushes.erase(std::remove_if(world.bushes.begin(), world.bushes.end(), nearCam),
                           world.bushes.end());
        world.rocks.erase(std::remove_if(world.rocks.begin(), world.rocks.end(), nearCam),
                          world.rocks.end());
        world.clutter.erase(std::remove_if(world.clutter.begin(), world.clutter.end(),
                                           [&](const procedural::ClutterItem& c) {
                                               return std::hypot(c.position.x - camX, c.position.z - camZ) < 14.f;
                                           }),
                            world.clutter.end());
        // G39 close-up cameras (ground level), aimed at actual scattered items so the shot is
        // guaranteed to show clutter: hamlet rim (nearest building-ring item to the nearest
        // house) + shore (nearest reed/pebble/driftwood, fallback: nearest water cell).
        // Their clutter must be erased BEFORE the clutter mesh is baked below, so compute here.
        float clutterCamX = 0.f, clutterCamZ = 0.f, clutterAimX = 0.f, clutterAimZ = 0.f;
        bool haveClutterCam = false;
        {
            std::size_t hi = 0;
            float hd = 1e9f;
            for (std::size_t i = 0; i < world.buildings.size(); ++i) {
                const float d = std::hypot(world.buildings[i].position.x - topSite.x,
                                           world.buildings[i].position.z - topSite.y);
                if (d < hd) { hd = d; hi = i; }
            }
            if (!world.buildings.empty()) {
                const auto& hp = world.buildings[hi].position;
                // nearest building-ring clutter (weed/gravel/tile/crate) within 10 wu of the house
                float ad = 1e9f;
                fuhgl::math::Vec2 aim{hp.x, hp.z};
                for (const auto& c : world.clutter) {
                    const int k = static_cast<int>(c.kind);
                    if (k != static_cast<int>(procedural::ClutterKind::WeedTuft) &&
                        k != static_cast<int>(procedural::ClutterKind::GravelPile) &&
                        k != static_cast<int>(procedural::ClutterKind::RoofTile) &&
                        k != static_cast<int>(procedural::ClutterKind::Crate)) continue;
                    const float d = std::hypot(c.position.x - hp.x, c.position.z - hp.z);
                    if (d < 10.f && d < ad) { ad = d; aim = {c.position.x, c.position.z}; }
                }
                const float dirx = topSite.x - aim.x, dirz = topSite.y - aim.y;
                const float dl = std::hypot(dirx, dirz) + 1e-6f;
                clutterAimX = aim.x; clutterAimZ = aim.y;
                clutterCamX = aim.x + dirx / dl * 6.f;
                clutterCamZ = aim.y + dirz / dl * 6.f;
                haveClutterCam = true;
            }
        }
        float shoreCamX = 0.f, shoreCamZ = 0.f, shoreAimX = 0.f, shoreAimZ = 0.f;
        bool haveShoreCam = false;
        {
            // best REED nest at the waterline (reeds stand at/above the water -> visible, while
            // pebbles can sit deep in the channel below the surface): maximize the water-clutter
            // count within 6 wu, on flat ground (true world slope dh/dx <= 0.35), without a rock
            // near the camera line (a rock would fill the whole frame); tie-break: near the hamlet
            auto isWaterKind = [](int k) {
                return k == static_cast<int>(procedural::ClutterKind::Reed) ||
                       k == static_cast<int>(procedural::ClutterKind::Pebble) ||
                       k == static_cast<int>(procedural::ClutterKind::Driftwood);
            };
            auto slopeAt = [&](float x, float z) {
                const float e = 1.5f;
                const float gx = (world.heightAt(x + e, z) - world.heightAt(x - e, z)) / (2.f * e);
                const float gz = (world.heightAt(x, z + e) - world.heightAt(x, z - e)) / (2.f * e);
                return std::hypot(gx, gz);
            };
            auto rockNear = [&](float x, float z, float r) {
                for (const auto& rk : world.rocks)
                    if (std::hypot(rk.position.x - x, rk.position.z - z) < r) return true;
                return false;
            };
            const procedural::ClutterItem* best = nullptr;
            int bestNest = -1;
            float bestD = 1e9f;
            for (const auto& c : world.clutter) {
                if (static_cast<int>(c.kind) != static_cast<int>(procedural::ClutterKind::Reed)) continue;
                if (c.position.y < world.waterLevelWorld - 0.1f) continue; // at/above the waterline
                if (slopeAt(c.position.x, c.position.z) > 0.35f) continue;
                const float dirx = topSite.x - c.position.x, dirz = topSite.y - c.position.z;
                const float dl = std::hypot(dirx, dirz) + 1e-6f;
                const float camx = c.position.x + dirx / dl * 6.f, camz = c.position.z + dirz / dl * 6.f;
                if (rockNear(c.position.x, c.position.z, 5.f) || rockNear(camx, camz, 5.f)) continue;
                int nest = 0;
                for (const auto& o : world.clutter)
                    if (isWaterKind(static_cast<int>(o.kind)) &&
                        std::hypot(o.position.x - c.position.x, o.position.z - c.position.z) < 6.f) ++nest;
                const float d = std::hypot(c.position.x - topSite.x, c.position.z - topSite.y);
                if (nest > bestNest || (nest == bestNest && d < bestD)) {
                    bestNest = nest; bestD = d; best = &c;
                }
            }
            if (best) {
                const float dirx = topSite.x - best->position.x, dirz = topSite.y - best->position.z;
                const float dl = std::hypot(dirx, dirz) + 1e-6f;
                shoreAimX = best->position.x; shoreAimZ = best->position.z;
                shoreCamX = best->position.x + dirx / dl * 6.f; // camera on the land side
                shoreCamZ = best->position.z + dirz / dl * 6.f;
                haveShoreCam = true;
            } else {
                // fallback: nearest sub-water cell to the hamlet
                int bi = -1, bj = -1;
                float bd = 1e9f;
                for (int j = 0; j < world.gridH; ++j)
                    for (int i = 0; i < world.gridW; ++i) {
                        if (world.heightmap[static_cast<std::size_t>(i) + world.gridW * j] >= p.waterLevel) continue;
                        const float x = (static_cast<float>(i) / (world.gridW - 1) - 0.5f) * world.sizeX;
                        const float z = (static_cast<float>(j) / (world.gridH - 1) - 0.5f) * world.sizeZ;
                        const float d = std::hypot(x - topSite.x, z - topSite.y);
                        if (d < bd) { bd = d; bi = i; bj = j; }
                    }
                if (bi >= 0) {
                    const float sx = (static_cast<float>(bi) / (world.gridW - 1) - 0.5f) * world.sizeX;
                    const float sz = (static_cast<float>(bj) / (world.gridH - 1) - 0.5f) * world.sizeZ;
                    const float dirx = topSite.x - sx, dirz = topSite.y - sz;
                    const float dl = std::hypot(dirx, dirz) + 1e-6f;
                    shoreAimX = sx; shoreAimZ = sz;
                    shoreCamX = sx + dirx / dl * 5.f;
                    shoreCamZ = sz + dirz / dl * 5.f;
                    haveShoreCam = true;
                }
            }
        }
        auto eraseClutterNear = [&](float ex, float ez, float r) {
            world.clutter.erase(std::remove_if(world.clutter.begin(), world.clutter.end(),
                                               [&](const procedural::ClutterItem& c) {
                                                   return std::hypot(c.position.x - ex, c.position.z - ez) < r;
                                               }),
                                world.clutter.end());
        };
        if (haveClutterCam) eraseClutterNear(clutterCamX, clutterCamZ, 3.f);
        if (haveShoreCam) eraseClutterNear(shoreCamX, shoreCamZ, 3.f);

        // G39c ambient-life close-ups: butterflies over the meadow swarm zone (sun behind the
        // camera, so the wings are front-lit) and the bird flock over the lake from the shore
        const fuhgl::math::Vec2 sunXZ = fuhgl::math::normalize(fuhgl::math::Vec2{0.30f, 0.85f});
        bool haveLifeCam = false, haveBirdCam = false;
        fuhgl::math::Vec3 lifeCam{}, lifeAim{}, birdCam{};
        for (const auto& z : world.lifeZones) {
            if (z.kind == procedural::LifeZone::Kind::InsectSwarm && !haveLifeCam) {
                const float cx = z.center.x + sunXZ.x * 7.f, cz = z.center.z + sunXZ.y * 7.f;
                lifeCam = {cx, std::max(world.heightAt(cx, cz), world.waterLevelWorld) + 1.7f, cz};
                lifeAim = {z.center.x, world.heightAt(z.center.x, z.center.z) + 1.1f, z.center.z};
                haveLifeCam = true;
            }
            if (z.kind == procedural::LifeZone::Kind::BirdFlock && !haveBirdCam) {
                const float cx = z.center.x + sunXZ.x * 34.f, cz = z.center.z + sunXZ.y * 34.f;
                birdCam = {cx, std::max(world.heightAt(cx, cz), world.waterLevelWorld) + 2.5f, cz};
                haveBirdCam = true;
            }
        }
        // keep the sight line to the swarm free (trees/bushes right in front of the lens)
        const auto blocksLife = [&](const procedural::PlacedMesh& pm) {
            if (!haveLifeCam) return false;
            const float dx = lifeAim.x - lifeCam.x, dz = lifeAim.z - lifeCam.z;
            const float l2 = dx * dx + dz * dz;
            const float t = std::clamp(((pm.position.x - lifeCam.x) * dx + (pm.position.z - lifeCam.z) * dz) / l2, 0.f, 1.f);
            return std::hypot(pm.position.x - (lifeCam.x + dx * t), pm.position.z - (lifeCam.z + dz * t)) < 3.f;
        };
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(), blocksLife), world.trees.end());
        world.bushes.erase(std::remove_if(world.bushes.begin(), world.bushes.end(), blocksLife), world.bushes.end());

        scene::Scene scene;
        MeshArena arena;

        // terrain: static grid mesh from the GeneratedWorld heightmap; the biome splatmap
        // (R grass / G rock / B sand / A snow, from slope + erosion flow + altitude) is
        // blended into the albedo texture. Production scenes can instead feed the same
        // heightmap into scene::TerrainComponent (LodMesh LOD) with a splatmap shader.
        const fuhgl::Texture splatTex = makeSplatAlbedoTex(world);
        scene::Node& tn = scene.root().createChild("terrain");
        fuhgl::render::Mesh terrainMesh;
        terrainMesh.setMeshData(terrainMeshData(world));
        {
            scene::MeshEntry& te = tn.attach<scene::MeshComponent>().addMesh(&terrainMesh);
            te.albedo = {1.f, 1.f, 1.f};
            te.albedoTexture = &splatTex;
            te.roughness = 1.f;
            te.castShadow = true;
            te.materialId = 1;
        }

        // lake water surface at the water level (G13 — needs Effect::Water)
        scene.root().effects.enable(render::Effect::Water);
        scene::WaterComponent* water = nullptr;
        if (world.waterLevelWorld > 0.f) {
            scene::Node& wn = scene.root().createChild("lake");
            wn.translation = {0.f, world.waterLevelWorld, 0.f};
            water = &wn.attach<scene::WaterComponent>();
            if (!water->surface.create(160, p.worldSize * 1.1f)) {
                std::fprintf(stderr, "worldgen_screenshot: water create failed\n");
                return 1;
            }
            water->surface.waves = {
                {{1.f, 0.15f}, 0.32f, 16.f, 2.0f, 0.65f},
                {{0.7f, 0.7f}, 0.20f, 8.f, 1.4f, 0.55f},
                {{-0.5f, 0.86f}, 0.11f, 4.5f, 1.0f, 0.45f},
            };
            water->surface.reflectionStrength = 0.8f;
            water->surface.foamStrength = 1.f;
            water->surface.deepColor = {0.004f, 0.05f, 0.11f};
            water->surface.shallowColor = {0.06f, 0.30f, 0.38f};
        }

        attachGrass(scene, arena, world, 0x6A55u + 1u); // G37 eco grass (instanced tufts)

        auto addPlant = [&](const std::string& prefix, const std::vector<procedural::PlacedMesh>& plants,
                            std::uint32_t materialId) {
            for (std::size_t i = 0; i < plants.size(); ++i) {
                const auto& t = plants[i];
                scene::Node& n = scene.root().createChild(prefix + std::to_string(i));
                n.translation = t.position;
                n.rotation = fuhgl::math::fromAxisAngle(t.rotY, {0.f, 1.f, 0.f});
                n.scale = {t.scale, t.scale, t.scale};
                scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(world.meshOf(t)));
                e.albedo = t.tint;
                e.roughness = 0.9f;
                e.castShadow = true;
                e.materialId = materialId;
            }
        };
        addPlant("tree", world.trees, 30);
        addPlant("bush", world.bushes, 31);
        addPlant("rock", world.rocks, 32);
        attachClutter(scene, arena, world.clutter); // G39a causal clutter, one baked mesh
        AmbientLifeLayer life; // G39c running ambient life (birds, fish, butterflies, particles)
        life.attach(scene, world);
        AmbientLifeHook lifeHook(life); // every rendered frame advances the life

        // G38 organic road network: extruded road ribbons (vertex colors carry the surface
        // material), bridge decks/posts over water, and spline props (milestones, lanterns,
        // signs, guard walls)
        if (world.roads.vertexCount() > 0) {
            scene::Node& rn = scene.root().createChild("roads");
            scene::MeshEntry& re = rn.attach<scene::MeshComponent>().addMesh(arena.add(world.roads));
            re.albedo = {1.f, 1.f, 1.f};
            re.roughness = 0.95f;
            re.castShadow = true;
            re.materialId = 1;
        }
        if (world.bridges.vertexCount() > 0) {
            scene::Node& bn = scene.root().createChild("bridges");
            scene::MeshEntry& be = bn.attach<scene::MeshComponent>().addMesh(arena.add(world.bridges));
            be.albedo = {1.f, 1.f, 1.f};
            be.roughness = 0.8f;
            be.castShadow = true;
            be.materialId = 10; // G38 waterline band in the lighting pass gates on material ID 10
        }
        addPlant("roadprop", world.roadProps, 33);

        // geo import: OSM rivers (flowing-water ribbons) and lakes (still surfaces)
        for (std::size_t i = 0; i < world.geoRivers.size(); ++i) {
            if (world.geoRivers[i].surface.vertexCount() == 0) continue;
            scene::Node& rn = scene.root().createChild("georiver" + std::to_string(i));
            auto& fw = rn.attach<scene::FlowWaterComponent>();
            fw.mesh = arena.add(world.geoRivers[i].surface);
        }
        for (std::size_t i = 0; i < world.geoLakes.size(); ++i) {
            scene::Node& ln = scene.root().createChild("geolake" + std::to_string(i));
            auto& fw = ln.attach<scene::FlowWaterComponent>();
            fw.mesh = arena.add(world.geoLakes[i].surface);
        }

        // hamlet houses of the settlements (same PlacedMesh layout as the city houses)
        for (std::size_t i = 0; i < world.buildings.size(); ++i) {
            const auto& b = world.buildings[i];
            scene::Node& n = scene.root().createChild("hamlet" + std::to_string(i));
            n.translation = b.position;
            n.rotation = fuhgl::math::fromAxisAngle(b.rotY, {0.f, 1.f, 0.f});
            n.scale = {b.scale, b.scale, b.scale};
            scene::MeshComponent& mc = n.attach<scene::MeshComponent>();
            const procedural::PlacedMesh& hs = world.houseOf(b); // C5: own or shared prototype meshes
            attachHouseParts(mc, arena, houseTex, hs.mesh, hs.glassMesh, hs.detailMesh, hs.interiorMesh, hs.doorMesh, hs.roofMesh, b.facade, b.roofMaterial);
        }
        // warm sun in the south (behind the shore camera) so the seen slopes are lit
        addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{0.30f, 0.50f, 0.85f}));

        // overview: hamlet + road corridor from a low vantage behind it (camX/camY/camZ above)
        cam.position = {camX, camY, camZ};
        aimAt(cam, {topSite.x, siteH + 3.f, topSite.y});
        const std::string path = args.prefix + "_landscape.png";
        if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, path,
                         water ? &water->surface : nullptr, &env)) {
            std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", path.c_str());
            return 1;
        }
        std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", path.c_str());

        if (!args.heightmap.empty()) {
            // geo import: the whole measured relief from a high vantage in the south (the fixed
            // landscape camera above is placed for the procedural world) -> <prefix>_terrain.png
            const float half = 0.5f * world.sizeX;
            cam.farPlane = std::max(cam.farPlane, world.sizeX * 3.f);
            cam.position = {0.f, world.heightScale * 1.35f + half * 0.35f, half * 1.25f};
            aimAt(cam, {0.f, world.heightScale * 0.35f, -half * 0.1f});
            const std::string tpath = args.prefix + "_terrain.png";
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, tpath,
                             water ? &water->surface : nullptr, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", tpath.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", tpath.c_str());
            if (!world.buildings.empty()) {
                // the densest OSM houses from an oblique bird's-eye view -> <prefix>_town.png
                fuhgl::math::Vec2 best{world.buildings[0].position.x, world.buildings[0].position.z};
                std::size_t bestN = 0;
                for (std::size_t a = 0; a < world.buildings.size(); a += std::max<std::size_t>(1, world.buildings.size() / 200)) {
                    const auto& pa = world.buildings[a].position;
                    std::size_t nb = 0;
                    for (const auto& b : world.buildings)
                        if (std::hypot(b.position.x - pa.x, b.position.z - pa.z) < 80.f) ++nb;
                    if (nb > bestN) { bestN = nb; best = {pa.x, pa.z}; }
                }
                const float gy = world.heightAt(best.x, best.y);
                cam.position = {best.x + 40.f, gy + 70.f, best.y + 110.f};
                aimAt(cam, {best.x, gy + 4.f, best.y});
                const std::string bpath = args.prefix + "_town.png";
                if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, bpath,
                                 water ? &water->surface : nullptr, &env)) {
                    std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", bpath.c_str());
                    return 1;
                }
                std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", bpath.c_str());
            }
        }

        // oblique close-up of the hamlet and its road hub -> <prefix>_roads.png
        // (road ribbons with ruts, houses, milestones/lanterns, bridges over water)
        const float rx = topSite.x + 12.f, rz = topSite.y + 14.f;
        cam.position = {rx, std::max(world.heightAt(rx, rz), world.waterLevelWorld) + 22.f, rz};
        aimAt(cam, {topSite.x - roadDir.x * 4.f, siteH + 2.f, topSite.y - roadDir.y * 4.f});
        const std::string rpath = args.prefix + "_roads.png";
        if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, rpath,
                         water ? &water->surface : nullptr, &env)) {
            std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", rpath.c_str());
            return 1;
        }
        std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", rpath.c_str());

        // bridge close-up -> <prefix>_bridge.png: deck, parapets and substructure of the
        // biggest bridge, seen obliquely from the bank
        {
            fuhgl::math::Vec3 bc;
            bool alongX = true;
            if (bridgeCluster(world.bridges, bc, alongX)) {
                const float bx = bc.x + (alongX ? 9.f : 22.f), bz = bc.z + (alongX ? 22.f : 9.f);
                cam.position = {bx, std::max(world.heightAt(bx, bz), world.waterLevelWorld) + 5.f, bz};
                aimAt(cam, bc);
                const std::string bpath = args.prefix + "_bridge.png";
                if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, bpath,
                                 water ? &water->surface : nullptr, &env)) {
                    std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", bpath.c_str());
                    return 1;
                }
                std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", bpath.c_str());
            }
        }

        // G39 ground-level close-ups -> <prefix>_clutter.png / <prefix>_shore.png.
        // Clutter items are 0.1..0.8 world units, so from a ~2 wu-high camera they fill pixels:
        // building-ring clutter + road-rim weeds at the hamlet, reeds/pebbles at the waterline.
        // (camera positions + near-camera clutter erase were computed before the bake above)
        if (haveClutterCam) {
            cam.position = {clutterCamX, std::max(world.heightAt(clutterCamX, clutterCamZ),
                                                  world.waterLevelWorld) + 3.0f, clutterCamZ};
            aimAt(cam, {clutterAimX, world.heightAt(clutterAimX, clutterAimZ) + 0.1f, clutterAimZ});
            const std::string cpath = args.prefix + "_clutter.png";
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, cpath,
                             water ? &water->surface : nullptr, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", cpath.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", cpath.c_str());
        }
        if (haveShoreCam) {
            cam.position = {shoreCamX, std::max(world.heightAt(shoreCamX, shoreCamZ),
                                                world.waterLevelWorld) + 3.2f, shoreCamZ};
            aimAt(cam, {shoreAimX, std::max(world.heightAt(shoreAimX, shoreAimZ), world.waterLevelWorld) + 0.1f,
                        shoreAimZ});
            const std::string spath = args.prefix + "_shore.png";
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, spath,
                             water ? &water->surface : nullptr, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", spath.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", spath.c_str());
        }
        if (haveLifeCam) {
            cam.position = lifeCam;
            aimAt(cam, lifeAim);
            life.refresh(cam.position);
            const std::string lpath = args.prefix + "_life.png";
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, lpath,
                             water ? &water->surface : nullptr, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", lpath.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", lpath.c_str());
        }
        if (haveBirdCam && life.sys && !life.sys->birdFlocks().empty()) {
            // aim at the live flock centroid (the flock roams inside its zone)
            const auto& bp = life.sys->birdFlocks().front().positions();
            fuhgl::math::Vec3 c{0.f, 0.f, 0.f};
            for (const auto& q : bp) c = c + q;
            c = c * (1.f / static_cast<float>(std::max<std::size_t>(1, bp.size())));
            const fuhgl::math::Vec3 back = fuhgl::math::normalize(fuhgl::math::Vec3{birdCam.x - c.x, 0.f, birdCam.z - c.z});
            // near eye level with the flock (slightly below), so lake + hills frame the birds
            cam.position = {c.x + back.x * 18.f, 0.f, c.z + back.z * 18.f};
            cam.position.y = std::max(std::max(world.heightAt(cam.position.x, cam.position.z),
                                               world.waterLevelWorld) + 2.5f, c.y - 3.f);
            aimAt(cam, {c.x, c.y - 2.f, c.z});
            life.refresh(cam.position);
            const std::string bpath = args.prefix + "_birds.png";
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, bpath,
                             water ? &water->surface : nullptr, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", bpath.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", bpath.c_str());
        }
    }

    // --- village: big landscape + a small procedural village on the lake shore ----------
    // Many effects on: water, CSM shadows, IBL, HBAO, SSR, bloom, volumetric fog, wetness.
    if (args.mode == "village") {
        procedural::WorldGenParams p;
        p.era = args.era;
        p.mode = procedural::WorldGenParams::Mode::Landscape;
        p.seed = args.seed;
        p.worldSize = 200.f;
        p.terrainGrid = 129;
        p.terrainHeight = 34.f;
        p.warpStrength = 0.6f;
        p.heightExponent = 0.85f;
        p.waterLevel = 0.30f;
        p.lakeRadius = 55.f;
        p.treeCount = 150;
        p.bushCount = 200;
        p.rockCount = 60;
        p.grassBlades = 6000;
        p.treeMinDist = 6.f;
        p.riverCount = 14;
        p.clutterCount = 0;        // G39a: re-scattered below on the flattened village plateau
        procedural::GeneratedWorld world = procedural::generateWorld(p);
        printLifeZones(world.lifeZones);

        // lake south shore (same search as the landscape shot)
        float lakeCx = 0.f, lakeCz = 0.f, lakeSouthZ = -1e9f;
        int lakeN = 0;
        const float lakeSearchR = p.lakeRadius * 1.25f;
        for (int j = 0; j < world.gridH; ++j)
            for (int i = 0; i < world.gridW; ++i) {
                if (world.heightmap[static_cast<std::size_t>(i) + world.gridW * j] < p.waterLevel) {
                    const float x = (static_cast<float>(i) / (world.gridW - 1) - 0.5f) * world.sizeX;
                    const float z = (static_cast<float>(j) / (world.gridH - 1) - 0.5f) * world.sizeZ;
                    if (std::hypot(x, z) > lakeSearchR) continue;
                    lakeCx += x;
                    lakeCz += z;
                    ++lakeN;
                    lakeSouthZ = std::max(lakeSouthZ, z);
                }
            }
        if (lakeN > 0) { lakeCx /= lakeN; lakeCz /= lakeN; } else { lakeSouthZ = p.worldSize * 0.25f; }

        // flatten a village plateau on the south shore (edit the heightmap in place so the
        // terrain mesh, the grass heightFn and the camera all see the flat ground)
        const fuhgl::math::Vec2 vc{lakeCx, lakeSouthZ + 12.f};
        const float vr = 26.f;
        const float plateauY = world.waterLevelWorld + 1.4f;
        const float plateauN = plateauY / world.heightScale;
        const int g = world.gridW;
        const auto ss = [](float e0, float e1, float x) {
            const float t = std::min(1.f, std::max(0.f, (x - e0) / (e1 - e0)));
            return t * t * (3.f - 2.f * t);
        };
        for (int j = 0; j < world.gridH; ++j)
            for (int i = 0; i < world.gridW; ++i) {
                const float x = (static_cast<float>(i) / (g - 1) - 0.5f) * world.sizeX;
                const float z = (static_cast<float>(j) / (g - 1) - 0.5f) * world.sizeZ;
                const float d = std::hypot(x - vc.x, z - vc.y);
                const float t = 1.f - ss(vr * 0.55f, vr, d);
                float& h = world.heightmap[static_cast<std::size_t>(i) + g * j];
                h = h * (1.f - t) + plateauN * t;
            }
        // drop the scatter inside the village disc so houses do not intersect trees
        const auto inVillage = [&](const fuhgl::math::Vec3& pos) {
            return std::hypot(pos.x - vc.x, pos.z - vc.y) < vr + 5.f;
        };
        const auto notInVillage = [&](const procedural::PlacedMesh& pm) { return !inVillage(pm.position); };
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(), notInVillage),
                          world.trees.end());
        world.bushes.erase(std::remove_if(world.bushes.begin(), world.bushes.end(), notInVillage),
                           world.bushes.end());
        world.rocks.erase(std::remove_if(world.rocks.begin(), world.rocks.end(), notInVillage),
                          world.rocks.end());
        // G39a: re-scatter the causal clutter on the final (flattened) terrain, around the
        // village disc and the hamlet houses
        std::vector<fuhgl::math::Vec2> clutterBuildings{{vc.x, vc.y}};
        for (const auto& b : world.buildings) clutterBuildings.push_back({b.position.x, b.position.z});
        const std::vector<procedural::ClutterItem> clutter =
            rescatterClutter(world, world.roadMask.empty() ? nullptr : &world.roadMask, world.trees,
                             clutterBuildings, 500, args.seed ^ 0xC17u);
        std::fprintf(stderr, "worldgen_screenshot: village clutter: %zu items\n", clutter.size());
        // keep the village camera itself clear of trees (a tree crossing the near plane
        // renders as a green star blob)
        const auto nearVillageCam = [&](const procedural::PlacedMesh& pm) {
            return std::hypot(pm.position.x - (vc.x + 26.f), pm.position.z - (vc.y + 30.f)) < 10.f;
        };
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(), nearVillageCam),
                          world.trees.end());

        scene::Scene scene;
        MeshArena arena;
        const fuhgl::Texture splatTex = makeSplatAlbedoTex(world);
        scene::Node& tn = scene.root().createChild("terrain");
        fuhgl::render::Mesh terrainMesh;
        terrainMesh.setMeshData(terrainMeshData(world));
        {
            scene::MeshEntry& te = tn.attach<scene::MeshComponent>().addMesh(&terrainMesh);
            te.albedoTexture = &splatTex;
            te.roughness = 1.f;
            te.castShadow = true;
            te.materialId = 1;
        }
        scene.root().effects.enable(render::Effect::Water);
        scene::Node& wn = scene.root().createChild("lake");
        wn.translation = {0.f, world.waterLevelWorld, 0.f};
        scene::WaterComponent* water = &wn.attach<scene::WaterComponent>();
        water->surface.create(160, p.worldSize * 1.1f);
        water->surface.waves = {
            {{1.f, 0.15f}, 0.32f, 16.f, 2.0f, 0.65f},
            {{0.7f, 0.7f}, 0.20f, 8.f, 1.4f, 0.55f},
            {{-0.5f, 0.86f}, 0.11f, 4.5f, 1.0f, 0.45f},
        };
        water->surface.reflectionStrength = 0.8f;
        water->surface.foamStrength = 1.f;
        water->surface.deepColor = {0.004f, 0.05f, 0.11f};
        water->surface.shallowColor = {0.06f, 0.30f, 0.38f};
        attachGrass(scene, arena, world, 0x6A55u + 2u); // G37 eco grass (instanced tufts)
        auto addPlant = [&](const std::string& prefix, const std::vector<procedural::PlacedMesh>& plants,
                            std::uint32_t materialId) {
            for (std::size_t i = 0; i < plants.size(); ++i) {
                const auto& t = plants[i];
                scene::Node& n = scene.root().createChild(prefix + std::to_string(i));
                n.translation = t.position;
                n.rotation = fuhgl::math::fromAxisAngle(t.rotY, {0.f, 1.f, 0.f});
                n.scale = {t.scale, t.scale, t.scale};
                scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(world.meshOf(t)));
                e.albedo = t.tint;
                e.roughness = 0.9f;
                e.castShadow = true;
                e.materialId = materialId;
            }
        };
        addPlant("tree", world.trees, 30);
        addPlant("bush", world.bushes, 31);
        addPlant("rock", world.rocks, 32);
        attachClutter(scene, arena, clutter); // G39a causal clutter on the flattened terrain
        // G39c ambient life: zones adapted to the flattened plateau + swallows over the village
        std::vector<procedural::LifeZone> villageZones = world.lifeZones;
        adaptLifeZones(villageZones, world, {{vc, vr}});
        AmbientLifeLayer life;
        life.attach(scene, world, &villageZones);
        AmbientLifeHook lifeHook(life);

        // the village: a loose grid of procedural houses (HouseGenerator, Village style) on the
        // plateau, facade material + roof per house, reflective glass panes. The BuildingContext
        // comes from the landscape climate maps at the plateau center (climate -> roof/windows,
        // biome -> local material, low density -> gardens/fences)
        procedural::BuildingContext vctx;
        {
            const auto sampleF = [&](const std::vector<float>& m) -> float {
                if (m.empty()) return 0.5f;
                const int gg = world.gridW;
                const float u = std::min(1.f, std::max(0.f, vc.x / world.sizeX + 0.5f)) * (gg - 1);
                const float v = std::min(1.f, std::max(0.f, vc.y / world.sizeZ + 0.5f)) * (gg - 1);
                return m[static_cast<std::size_t>(u) + gg * static_cast<std::size_t>(v)];
            };
            vctx.temperature = sampleF(world.temperature);
            vctx.humidity = sampleF(world.humidity);
            vctx.precipitation = std::min(1.f, vctx.humidity * 0.95f);
            vctx.biome = world.biome.empty() ? -1
                : static_cast<int>(world.biome[static_cast<std::size_t>(
                      std::min(1.f, std::max(0.f, vc.x / world.sizeX + 0.5f)) * (world.gridW - 1)) +
                    world.gridW * static_cast<std::size_t>(
                      std::min(1.f, std::max(0.f, vc.y / world.sizeZ + 0.5f)) * (world.gridH - 1))]);
            vctx.wealth = 0.55f;
            vctx.density = 0.25f; // village: detached houses with garden fences
            fuhgl::math::Vec3 vSoil{0.38f, 0.31f, 0.22f};
            if (!world.splatmap.empty()) {
                const int gg = world.gridW;
                const float u = std::min(1.f, std::max(0.f, vc.x / world.sizeX + 0.5f)) * (gg - 1);
                const float v = std::min(1.f, std::max(0.f, vc.y / world.sizeZ + 0.5f)) * (gg - 1);
                const std::size_t si =
                    (static_cast<std::size_t>(u) + gg * static_cast<std::size_t>(v)) * 4;
                const float r = world.splatmap[si] / 255.f, g = world.splatmap[si + 1] / 255.f,
                            b = world.splatmap[si + 2] / 255.f;
                if (g >= r && g >= b) vSoil = {0.42f, 0.38f, 0.26f};       // grass soil
                else if (r >= g && r >= b) vSoil = {0.40f, 0.36f, 0.28f};  // meadow
                if (b > r && b > g) vSoil = {0.72f, 0.62f, 0.44f};         // sand
                if (g > r && g > b) vSoil = {0.36f, 0.34f, 0.30f};          // rock
            }
            vctx.soilColor = vSoil;
        }
        procedural::HouseGenerator houseGen;
        std::uint32_t hs = args.seed ^ 0x11EAu;
        auto nextr = [&]() {
            hs = hs * 1664525u + 1013904223u;
            return static_cast<float>(hs >> 8) * (1.f / 16777216.f);
        };
        int houseCount = 0;
        for (int gz = -2; gz <= 2; ++gz)
            for (int gx = -3; gx <= 3; ++gx) {
                if (nextr() < 0.3f) continue;
                const float hx = vc.x + gx * 9.f + (nextr() - 0.5f) * 2.f;
                const float hz = vc.y + gz * 9.f + (nextr() - 0.5f) * 2.f;
                if (std::hypot(hx - vc.x, hz - vc.y) > vr - 6.f) continue;
                const std::uint32_t hseed = args.seed ^ (0x5EEDu + static_cast<std::uint32_t>(houseCount) * 7919u);
                auto hp = procedural::HouseGenerator::randomParams(procedural::HouseStyle::Village, 8.f, hseed, vctx);
                hp.seed = hseed;
                hp.width = 5.f + nextr() * 2.5f;
                hp.depth = 5.f + nextr() * 2.5f;
                const auto hm = houseGen.generate(hp);
                scene::Node& n = scene.root().createChild("vhouse" + std::to_string(houseCount));
                n.translation = {hx, plateauY, hz};
                n.rotation = fuhgl::math::fromAxisAngle(nextr() * 2.f * fuhgl::math::kPi, {0.f, 1.f, 0.f});
                scene::MeshComponent& mc = n.attach<scene::MeshComponent>();
                attachHouseParts(mc, arena, houseTex, hm.walls, hm.glass, hm.details, hm.interior, hm.doors, hm.roof, static_cast<int>(hm.spec.facade), static_cast<int>(hm.spec.roofMaterial));
                ++houseCount;
            }
        // a ring of trees around the village clearing
        for (int t = 0; t < 14; ++t) {
            const float ang = nextr() * 2.f * fuhgl::math::kPi;
            const float rad = vr + 3.f + nextr() * 6.f;
            const float tx = vc.x + std::cos(ang) * rad, tz = vc.y + std::sin(ang) * rad;
            const float th = world.heightAt(tx, tz);
            if (th < world.waterLevelWorld + 0.3f) continue;
            // G37 eco tree: species/crown from the site climate (cold tundra shore -> conifers)
            const unsigned tseed = args.seed ^ (0x7EAFu + static_cast<std::uint32_t>(t) * 131u);
            (void)nextr(); (void)nextr(); // keeps the village rng stream of the old kind/scale draws
            const fuhgl::render::MeshData pmesh = ecoPlantMesh(world, tx, tz, procedural::PlantHabit::Tree, tseed);
            scene::Node& n = scene.root().createChild("villageTree" + std::to_string(t));
            n.translation = {tx, th, tz};
            n.rotation = fuhgl::math::fromAxisAngle(nextr() * 2.f * fuhgl::math::kPi, {0.f, 1.f, 0.f});
            scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(pmesh));
            e.albedo = {0.9f, 1.f, 0.9f};
            e.roughness = 0.9f;
            e.castShadow = true;
            e.materialId = 30;
        }
        std::fprintf(stderr,
                     "worldgen_screenshot: village seed %u: %d houses on the shore (site: temp %.2f hum %.2f biome %d)\n",
                     args.seed, houseCount, vctx.temperature, vctx.humidity, vctx.biome);

        // many effects: water + reflections, CSM shadows, IBL, HBAO, SSR, bloom, volumetric
        // fog, wetness (morning damp), TAA + upscale + ACES tonemap
        addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{-0.35f, 0.30f, -0.85f}));
        scene.root().effects.enable(render::Effect::Water);
        // extra effects selectable via --fx (default: all) so CI can bisect llvmpipe crashes
        const auto fxOn = [&](const char* name) {
            return args.fx == "all" || args.fx.find(name) != std::string::npos;
        };
        if (fxOn("hbao")) scene.root().effects.enable(render::Effect::Hbao);
        if (fxOn("ssr")) scene.root().effects.enable(render::Effect::Ssr);
        if (fxOn("bloom")) scene.root().effects.enable(render::Effect::Bloom);
        if (fxOn("volumetric")) scene.root().effects.enable(render::Effect::VolumetricFog);
        if (fxOn("wetness")) scene.root().effects.enable(render::Effect::Wetness);
        enableWeathering(scene, plateauY, vctx.humidity, vctx.soilColor, world.waterLevelWorld);
        std::fprintf(stderr, "worldgen_screenshot: village fx='%s'\n", args.fx.c_str());
        scene.root().effects.params.exposure = 1.1f;
        scene.root().effects.params.shadowCenter = {vc.x, plateauY, vc.y};
        scene.root().effects.params.shadowRadius = 120.f;
        scene.root().effects.params.shadowZFar = 400.f;

        // low vantage SE of the village looking NW: village foreground, lake middle,
        // mountains + sun behind the far shore
        cam.position = {vc.x + 26.f, plateauY + 4.5f, vc.y + 30.f};
        aimAt(cam, {lakeCx - 15.f, world.waterLevelWorld + 5.f, lakeCz - 30.f});
        const std::string vPath = args.prefix + "_village.png";
        if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, vPath,
                         &water->surface, &env)) {
            std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", vPath.c_str());
            return 1;
        }
        std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", vPath.c_str());
    }

    // --- wildfire (phase 12b): generateWorld(Landscape) + world::WorldSimulation ------------
    if (doWildfire) {
        procedural::WorldGenParams p;
        p.era = args.era;
        p.mode = procedural::WorldGenParams::Mode::Landscape;
        p.seed = args.seed;
        p.worldSize = 200.f;
        p.terrainGrid = 129;
        p.terrainHeight = 14.f;   // rolling hills (no snow caps)
        p.waterLevel = 0.30f;
        p.lakeRadius = 40.f;
        p.treeCount = 260;
        p.bushCount = 200;
        p.rockCount = 40;
        p.treeMinDist = 5.f;
        p.riverCount = 8;
        p.settlementCount = 0;
        p.vegetationVariants = 12;
        procedural::GeneratedWorld world = procedural::generateWorld(p);

        // the simulation: a hot, dry summer (soil dries out), then a dry thunderstorm front
        // ignites the forest and a steady wind drives the fire across the hills
        world::SimParams sp;
        sp.resolution = 128;
        sp.seed = args.seed;
        world::WorldSimulation sim;
        if (!sim.init(world, sp)) {
            std::fprintf(stderr, "worldgen_screenshot: world simulation init failed\n");
            return 1;
        }
        world::SimInputs summer;
        summer.sun = 1.f;
        summer.airTemperature = 0.8f;
        summer.windSpeed = 4.f;
        summer.windDirection = 0.9f; // toward +X/+Z
        for (int i = 0; i < 300; ++i) sim.step(summer, 1.f); // 5 min of drying (accelerated)
        // ignite the vegetated land cells nearest to three points upwind of the lake
        // (deterministic search order), so the fire front crosses the hills toward the camera view
        int lit = 0;
        const fuhgl::math::Vec2 seeds[] = {{-70.f, -45.f}, {-55.f, -65.f}, {-80.f, -20.f}};
        for (const fuhgl::math::Vec2& sp0 : seeds) {
            bool done = false;
            for (float r = 0.f; r < 30.f && !done; r += sim.cellSize())
                for (float a = 0.f; a < 6.2831f && !done; a += 0.5f)
                    done = sim.vegetationAt(sp0.x + r * std::cos(a), sp0.y + r * std::sin(a)) > 0.3f &&
                           sim.ignite(sp0.x + r * std::cos(a), sp0.y + r * std::sin(a));
            lit += done ? 1 : 0;
        }
        world::SimInputs fireWeather = summer;
        fireWeather.windSpeed = 7.f;
        for (int i = 0; i < 80; ++i) sim.step(fireWeather, 1.f);
        const world::SimStats st = sim.stats();
        std::fprintf(stderr,
                     "worldgen_screenshot: wildfire: %d ignited, %d burning, %d burnt cells of %d, "
                     "mean moisture %.2f, vegetation %.2f, hash %016llx\n",
                     lit, st.burningCells, st.burntCells, st.cells, st.meanMoisture, st.meanVegetation,
                     static_cast<unsigned long long>(sim.hash()));

        // burnt trees/bushes thin out (seeded per placement), the rest stays
        std::uint32_t id = 0;
        const auto burnt = [&](const procedural::PlacedMesh& pm) {
            return !sim.survives(pm.position.x, pm.position.z, id++);
        };
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(), burnt), world.trees.end());
        id = 100000u;
        world.bushes.erase(std::remove_if(world.bushes.begin(), world.bushes.end(), burnt), world.bushes.end());

        // camera: behind the fire front, looking downwind over the burn scar
        std::vector<render::FireSource> fires = sim.fireSources(24, 4);
        // look at the strongest fire block from upwind, over the fresh burn scar
        const fuhgl::math::Vec3 front = fires.empty() ? fuhgl::math::Vec3{0.f, 0.f, 0.f} : fires.front().position;
        const float wdx = std::sin(fireWeather.windDirection), wdz = std::cos(fireWeather.windDirection);

        const float camX = front.x - wdx * 42.f + wdz * 14.f, camZ = front.z - wdz * 42.f - wdx * 14.f;
        const auto nearCam = [&](const procedural::PlacedMesh& pm) {
            return std::hypot(pm.position.x - camX, pm.position.z - camZ) < 12.f;
        };
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(), nearCam), world.trees.end());
        world.bushes.erase(std::remove_if(world.bushes.begin(), world.bushes.end(), nearCam), world.bushes.end());

        scene::Scene scene;
        MeshArena arena;
        // 12d --live-sim: the splat albedo stays untinted; the drought/burn-scar tint is applied
        // in the G-buffer pass by sampling the live sim field atlas (kept current per frame below)
        const fuhgl::Texture splatTex = makeSplatAlbedoTex(
            world, [&](const fuhgl::math::Vec3& c, float x, float z) {
                return args.liveSim ? c : sim.surfaceTint(c, x, z);
            });
        scene::Node& tn = scene.root().createChild("terrain");
        fuhgl::render::Mesh terrainMesh;
        terrainMesh.setMeshData(terrainMeshData(world));
        {
            scene::MeshEntry& te = tn.attach<scene::MeshComponent>().addMesh(&terrainMesh);
            te.albedo = {1.f, 1.f, 1.f};
            te.albedoTexture = &splatTex;
            te.roughness = 1.f;
            te.castShadow = true;
            te.materialId = 1;
            if (args.liveSim) te.simTint = true; // 12d: sample the live field atlas in the G-buffer pass
        }
        scene.root().effects.enable(render::Effect::Water);
        scene::WaterComponent* water = nullptr;
        if (world.waterLevelWorld > 0.f) {
            scene::Node& wn = scene.root().createChild("lake");
            wn.translation = {0.f, world.waterLevelWorld, 0.f};
            water = &wn.attach<scene::WaterComponent>();
            if (!water->surface.create(160, p.worldSize * 1.1f)) return 1;
            water->surface.reflectionStrength = 0.8f;
            water->surface.deepColor = {0.004f, 0.05f, 0.11f};
            water->surface.shallowColor = {0.06f, 0.30f, 0.38f};
        }
        auto addPlant = [&](const std::string& prefix, const std::vector<procedural::PlacedMesh>& plants,
                            std::uint32_t materialId) {
            for (std::size_t i = 0; i < plants.size(); ++i) {
                const auto& t = plants[i];
                scene::Node& n = scene.root().createChild(prefix + std::to_string(i));
                n.translation = t.position;
                n.rotation = fuhgl::math::fromAxisAngle(t.rotY, {0.f, 1.f, 0.f});
                n.scale = {t.scale, t.scale, t.scale};
                scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(world.meshOf(t)));
                // drought browns the surviving crowns a little (same tint as the ground)
                e.albedo = sim.surfaceTint(t.tint * 0.5f, t.position.x, t.position.z) * 2.f;
                e.roughness = 0.9f;
                e.castShadow = true;
                e.materialId = materialId;
            }
        };
        addPlant("tree", world.trees, 30);
        addPlant("bush", world.bushes, 31);
        addPlant("rock", world.rocks, 32);
        // the live fire front: one G44 fire (flame volume + heat haze + flickering light) per block
        for (std::size_t i = 0; i < fires.size(); ++i) {
            scene::Node& fn = scene.root().createChild("fire" + std::to_string(i));
            scene::FireComponent& fc = fn.attach<scene::FireComponent>();
            fc.fire = fires[i];
            fc.fire.radius = std::min(fc.fire.radius, 2.5f);
            fc.fire.height = 3.f + 5.f * fires[i].intensity;
            fc.fire.intensity = 1.5f + fires[i].intensity;
            fc.fire.plumeHeight = 3.f * fc.fire.height;
            fc.fire.hazeStrength = 0.4f; // keep the burn scar behind the plume readable
            fc.emitLight = i < 6; // a few lights carry the glow
            fc.lightIntensity = 40.f;
            fc.lightRange = 18.f;
        }
        addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{-0.35f, 0.35f, 0.85f}));
        for (render::Effect e : {render::Effect::Fire, render::Effect::HeatHaze, render::Effect::Bloom})
            scene.root().effects.enable(e);
        scene.root().effects.params.bloomThreshold = 1.4f;

        cam.position = {camX, std::max(world.heightAt(camX, camZ), world.waterLevelWorld) + 20.f, camZ};
        aimAt(cam, {front.x + wdx * 8.f, front.y + 1.f, front.z + wdz * 8.f});
        const std::string path = args.prefix + "_wildfire.png";
        // 12d --live-sim: the atlas follows the simulation every frame (the fire front keeps
        // moving across the warmup frames, deterministically), the terrain samples it live
        gpu::SimFieldTexture liveSimTex;
        if (args.liveSim && !liveSimTex.create(sim)) {
            std::fprintf(stderr, "worldgen_screenshot: live-sim atlas creation failed\n");
            return 1;
        }
        if (args.liveSim) renderer.setSimFields(&liveSimTex);
        const auto liveTick = [&](float) {
            if (!args.liveSim) return;
            sim.step(fireWeather, 1.f / 60.f);
            liveSimTex.update(sim);
        };
        if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, path,
                         water ? &water->surface : nullptr, &env, nullptr, 1.f, 0.f, liveTick)) {
            std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", path.c_str());
            return 1;
        }
        std::fprintf(stderr, "worldgen_screenshot: wrote %s (%zu fires, %zu trees left)\n", path.c_str(),
                     fires.size(), world.trees.size());
    }

    // --- stages (showcase): ONE seed, rendered after every stage of the generation pipeline,
    //     always from the same camera. `--mode stages --seed 1337` writes <prefix>_stage_1_terrain.png
    //     ... <prefix>_stage_6_life.png and prints the per-stage hashes (the determinism proof
    //     quoted in the README). Plain vertex-coloured materials: it shows the DATA each stage adds,
    //     not the final look (that is --mode world).
    if (args.mode == "stages") {
        using procedural::WorldStage;
        const WorldStage order[] = {WorldStage::Terrain, WorldStage::Hydrology, WorldStage::Climate,
                                    WorldStage::Settlements, WorldStage::Vegetation, WorldStage::Done};
        const char* labels[] = {"terrain", "hydrology", "climate", "settlements", "vegetation", "life"};
        for (int si = 0; si < 6; ++si) {
            procedural::WorldGenParams p = procedural::worldPresetParams(args.seed);
            p.era = args.era;
            p.stopAfter = order[si];
            procedural::WorldGenReport report;
            const procedural::GeneratedWorld world = procedural::generateWorld(p, &report);
            const procedural::WorldHash wh = procedural::worldHash(world);
            std::fprintf(stderr, "worldgen_screenshot: stages seed %u after %s: world hash %s (exact %016llx)\n",
                         args.seed, labels[si], wh.hex().c_str(), static_cast<unsigned long long>(wh.exact));
            for (const procedural::WorldStageRecord& r : report.stages)
                std::fprintf(stderr, "worldgen_screenshot: stage hash %s %016llx %.1f ms\n",
                             procedural::worldStageName(r.stage), static_cast<unsigned long long>(r.hash), r.ms);

            scene::Scene scene;
            MeshArena arena;
            const bool hasSplat = world.splatmap.size() == static_cast<std::size_t>(world.gridW) * world.gridW * 4;
            const fuhgl::Texture terrainTex = hasSplat ? makeSplatAlbedoTex(world) : makeHeightAlbedoTex(world);
            fuhgl::render::Mesh terrainMesh;
            terrainMesh.setMeshData(terrainMeshData(world));
            {
                scene::MeshEntry& te = scene.root().createChild("terrain").attach<scene::MeshComponent>().addMesh(&terrainMesh);
                te.albedoTexture = &terrainTex;
                te.roughness = 1.f;
                te.castShadow = true;
                te.materialId = 1;
            }
            scene.root().effects.enable(render::Effect::Water);
            scene::Node& wn = scene.root().createChild("water");
            wn.translation = {0.f, world.waterLevelWorld, 0.f};
            scene::WaterComponent* water = &wn.attach<scene::WaterComponent>();
            water->surface.create(192, p.worldSize * 1.1f);
            water->surface.waves = {
                {{1.f, 0.15f}, 0.22f, 16.f, 2.0f, 0.55f},
                {{0.7f, 0.7f}, 0.14f, 8.f, 1.4f, 0.45f},
                {{-0.5f, 0.86f}, 0.08f, 4.5f, 1.0f, 0.35f},
            };
            water->surface.reflectionStrength = 0.8f;
            water->surface.deepColor = {0.004f, 0.05f, 0.11f};
            water->surface.shallowColor = {0.06f, 0.30f, 0.38f};

            // plain materials: the colour comes from a small facade / roof table, not from textures
            const fuhgl::math::Vec3 facadeCol[6] = {{0.55f, 0.30f, 0.22f}, {0.82f, 0.77f, 0.66f}, {0.58f, 0.57f, 0.54f},
                                                    {0.46f, 0.33f, 0.21f}, {0.72f, 0.58f, 0.40f}, {0.62f, 0.62f, 0.62f}};
            const fuhgl::math::Vec3 roofCol[6] = {{0.55f, 0.22f, 0.15f}, {0.25f, 0.27f, 0.30f}, {0.36f, 0.29f, 0.22f},
                                                  {0.62f, 0.52f, 0.27f}, {0.45f, 0.47f, 0.50f}, {0.30f, 0.30f, 0.30f}};
            auto addPart = [&](scene::MeshComponent& mc, const fuhgl::render::MeshData& md,
                               const fuhgl::math::Vec3& albedo, float rough, std::uint32_t mid) {
                if (md.vertexCount() == 0) return;
                scene::MeshEntry& e = mc.addMesh(arena.add(md));
                e.albedo = albedo;
                e.roughness = rough;
                e.castShadow = true;
                e.materialId = mid;
            };
            auto addPlaced = [&](scene::Node& parent, const std::string& prefix,
                                 const std::vector<procedural::PlacedMesh>& v, std::uint32_t mid) {
                for (std::size_t i = 0; i < v.size(); ++i) {
                    const procedural::PlacedMesh& t = v[i];
                    scene::Node& n = parent.createChild(prefix + std::to_string(i));
                    n.translation = t.position;
                    n.rotation = fuhgl::math::fromAxisAngle(t.rotY, {0.f, 1.f, 0.f});
                    n.scale = {t.scale, t.scale, t.scale};
                    scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(world.meshOf(t)));
                    e.albedo = t.tint;
                    e.roughness = 0.9f;
                    e.castShadow = true;
                    e.materialId = mid;
                }
            };
            auto addHouse = [&](scene::Node& parent, const std::string& name, const procedural::PlacedMesh& b) {
                scene::Node& n = parent.createChild(name);
                n.translation = b.position;
                n.rotation = fuhgl::math::fromAxisAngle(b.rotY, {0.f, 1.f, 0.f});
                n.scale = {b.scale, b.scale, b.scale};
                scene::MeshComponent& mc = n.attach<scene::MeshComponent>();
                const int f = std::min(5, std::max(0, b.facade)), r = std::min(5, std::max(0, b.roofMaterial));
                addPart(mc, b.mesh, facadeCol[f], 0.9f, 7);
                addPart(mc, b.roofMesh, roofCol[r], 0.85f, 6);
                addPart(mc, b.detailMesh, {0.30f, 0.22f, 0.16f}, 0.8f, 8);
            };
            if (world.roads.vertexCount() > 0) addMeshNode(scene, arena, "roads", world.roads, {0.50f, 0.44f, 0.36f}, 0.95f, 1, false);
            if (world.bridges.vertexCount() > 0) addMeshNode(scene, arena, "bridges", world.bridges, {0.45f, 0.38f, 0.30f}, 0.8f, 10, true);
            for (std::size_t i = 0; i < world.buildings.size(); ++i) addHouse(scene.root(), "house" + std::to_string(i), world.buildings[i]);
            for (std::size_t ci = 0; ci < world.cities.size(); ++ci) {
                const procedural::PlacedCity& c = world.cities[ci];
                scene::Node& cn = scene.root().createChild("city" + std::to_string(ci));
                cn.translation = c.origin;
                scene::MeshComponent& cmc = cn.attach<scene::MeshComponent>();
                addPart(cmc, c.ground, {0.46f, 0.43f, 0.38f}, 1.f, 2);
                addPart(cmc, c.pavements, {0.62f, 0.60f, 0.56f}, 1.f, 2);
                addPart(cmc, c.districts, {0.50f, 0.47f, 0.42f}, 1.f, 4);
                addPart(cmc, c.roads, {0.34f, 0.33f, 0.32f}, 0.95f, 3);
                addPart(cmc, c.walls, {0.66f, 0.63f, 0.58f}, 0.9f, 5);
                for (std::size_t i = 0; i < c.buildings.size(); ++i) addHouse(cn, "chouse" + std::to_string(i), c.buildings[i]);
                for (std::size_t i = 0; i < c.landmarks.size(); ++i) {
                    const procedural::PlacedMesh& lm = c.landmarks[i];
                    scene::Node& ln = cn.createChild("landmark" + std::to_string(i));
                    ln.translation = lm.position;
                    ln.rotation = fuhgl::math::fromAxisAngle(lm.rotY, {0.f, 1.f, 0.f});
                    scene::MeshComponent& lmc = ln.attach<scene::MeshComponent>();
                    addPart(lmc, lm.mesh, {0.70f, 0.67f, 0.62f}, 0.85f, 5);
                    addPart(lmc, lm.roofMesh, {0.42f, 0.30f, 0.24f}, 0.85f, 6);
                    addPart(lmc, lm.detailMesh, {0.55f, 0.50f, 0.44f}, 0.55f, 5);
                }
                addPlaced(cn, "parkbush", c.bushes, 7);
            }
            for (std::size_t i = 0; i < world.landmarks.size(); ++i) {
                const procedural::PlacedMesh& lm = world.landmarks[i];
                scene::Node& ln = scene.root().createChild("wlandmark" + std::to_string(i));
                ln.translation = lm.position;
                ln.rotation = fuhgl::math::fromAxisAngle(lm.rotY, {0.f, 1.f, 0.f});
                scene::MeshComponent& lmc = ln.attach<scene::MeshComponent>();
                addPart(lmc, lm.mesh, {0.70f, 0.67f, 0.62f}, 0.85f, 5);
                addPart(lmc, lm.roofMesh, {0.42f, 0.30f, 0.24f}, 0.85f, 6);
                addPart(lmc, lm.detailMesh, {0.55f, 0.50f, 0.44f}, 0.55f, 5);
            }
            addPlaced(scene.root(), "tree", world.trees, 30);
            addPlaced(scene.root(), "bush", world.bushes, 31);
            addPlaced(scene.root(), "rock", world.rocks, 32);
            addPlaced(scene.root(), "roadprop", world.roadProps, 33);
            attachClutter(scene, arena, world.clutter);

            addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{-0.75f, 0.50f, 0.40f}));
            scene.root().effects.params.shadowRadius = 260.f;
            scene.root().effects.params.shadowCenter = {0.f, world.waterLevelWorld, 0.f};
            cam.position = {0.f, p.worldSize * 0.54f, p.worldSize * 0.48f};
            aimAt(cam, {0.f, world.waterLevelWorld, -p.worldSize * 0.02f});
            const std::string path = args.prefix + "_stage_" + std::to_string(si + 1) + "_" + labels[si] + ".png";
            renderer.resetTemporalHistory();
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, path, &water->surface, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", path.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", path.c_str());
        }
    }

    // --- firestory (showcase): a dry storm becomes a wildfire --------------------------------
    //     `--mode firestory --seed 1337` writes five frames from ONE camera:
    //       <prefix>_fire_1_spring.png    healthy vegetation, clear sky
    //       <prefix>_fire_2_storm.png     parched land under a dry thunderstorm, the strike
    //       <prefix>_fire_3_ignition.png  20 s later: the strike cell burns
    //       <prefix>_fire_4_wildfire.png  110 s later: the wind has pushed the front downhill
    //       <prefix>_fire_5_aftermath.png the fire is out: burn scars, charred trees
    //     Nothing is ignited by hand: the simulation receives SimInputs::lightningFlash pulses and
    //     picks the strike cell itself (seeded). The tool only scans simulation seeds for a strike
    //     that lands on dry fuel inside the view (the seed it picked is printed).
    if (args.mode == "firestory") {
        procedural::WorldGenParams p;
        p.era = args.era;
        p.mode = procedural::WorldGenParams::Mode::Landscape;
        p.seed = args.seed;
        p.worldSize = 200.f;
        p.terrainGrid = 129;
        p.terrainHeight = 14.f;
        p.waterLevel = 0.30f;
        p.lakeRadius = 40.f;
        p.treeCount = 320;
        p.bushCount = 240;
        p.rockCount = 40;
        p.treeMinDist = 5.f;
        p.riverCount = 8;
        p.settlementCount = 0;
        p.vegetationVariants = 12;
        const procedural::GeneratedWorld world = procedural::generateWorld(p);

        world::SimInputs spring;   // wet spring: soil fills, vegetation grows
        spring.rain = 0.5f; spring.sun = 0.5f; spring.airTemperature = 0.6f; spring.windSpeed = 1.f;
        world::SimInputs summer;   // hot dry summer
        summer.sun = 1.f; summer.airTemperature = 0.8f; summer.windSpeed = 4.f; summer.windDirection = 0.9f;
        world::SimInputs storm = summer; // dry thunderstorm: strong wind, no rain
        storm.windSpeed = 7.f;
        world::SimInputs cooldown;       // the storm moves on, rain puts the last embers out
        cooldown.rain = 0.6f; cooldown.sun = 0.3f; cooldown.airTemperature = 0.45f; cooldown.windSpeed = 2.f; cooldown.windDirection = 0.9f;

        world::WorldSimulation sim;
        std::vector<unsigned char> blobSpring, blobDry, blobIgnition, blobWildfire, blobAfter;
        fuhgl::math::Vec3 strike{0.f, 0.f, 0.f};
        bool found = false;
        unsigned simSeed = args.seed;
        for (int attempt = 0; attempt < 80 && !found; ++attempt, ++simSeed) {
            world::SimParams sp;
            sp.resolution = 128;
            sp.seed = simSeed;
            if (!sim.init(world, sp)) { std::fprintf(stderr, "worldgen_screenshot: simulation init failed\n"); return 1; }
            for (int i = 0; i < 200; ++i) sim.step(spring, 1.f);
            sim.serialize(blobSpring);
            for (int i = 0; i < 500; ++i) sim.step(summer, 1.f);
            sim.serialize(blobDry);
            for (int k = 0; k < 40; ++k) { // strike after strike (one rising flash edge each)
                world::SimInputs flash = storm;
                flash.lightningFlash = 1.f;
                sim.step(flash, 0.5f);
                sim.step(storm, 0.5f);
                if (sim.stats().ignitions == 0) continue;
                const std::vector<render::FireSource> fs = sim.fireSources(1, 1);
                if (!fs.empty() && std::fabs(fs.front().position.x) < world.sizeX * 0.30f &&
                    std::fabs(fs.front().position.z) < world.sizeZ * 0.30f &&
                    fs.front().position.y > world.waterLevelWorld + 1.f) {
                    strike = fs.front().position;
                    found = true;
                }
                break; // first ignition decides: in view -> accept, else next simulation seed
            }
        }
        if (!found) { std::fprintf(stderr, "worldgen_screenshot: firestory: no usable lightning strike found\n"); return 1; }
        std::fprintf(stderr, "worldgen_screenshot: firestory: simulation seed %u, strike %d at (%.1f, %.1f, %.1f)\n",
                     simSeed - 1, sim.stats().strikes, strike.x, strike.y, strike.z);
        auto logState = [&](const char* what) {
            const world::SimStats st = sim.stats();
            std::fprintf(stderr, "worldgen_screenshot: firestory: %-9s burning %d burnt %d of %d cells, vegetation %.2f, hash %016llx\n",
                         what, st.burningCells, st.burntCells, st.cells, st.meanVegetation,
                         static_cast<unsigned long long>(sim.hash()));
        };
        for (int i = 0; i < 8; ++i) sim.step(storm, 1.f);
        sim.serialize(blobIgnition);
        logState("ignition");
        for (int i = 0; i < 52; ++i) sim.step(storm, 1.f);
        sim.serialize(blobWildfire);
        logState("wildfire");
        for (int i = 0; i < 600 && sim.stats().burningCells > 0; ++i) sim.step(cooldown, 1.f);
        for (int i = 0; i < 30; ++i) sim.step(cooldown, 1.f);
        sim.serialize(blobAfter);
        logState("aftermath");

        // one camera for all five frames: centred on the final burn scar (centroid + radius of the
        // burnt cells), upwind and a little to the side, so the whole fire front stays in view
        float scx = strike.x, scz = strike.z, scr = 10.f;
        {
            double sx = 0.0, sz = 0.0;
            int n = 0;
            for (float z = -world.sizeZ * 0.5f; z < world.sizeZ * 0.5f; z += 1.f)
                for (float x = -world.sizeX * 0.5f; x < world.sizeX * 0.5f; x += 1.f)
                    if (sim.charAt(x, z) > 0.5f) { sx += x; sz += z; ++n; }
            if (n > 0) {
                scx = static_cast<float>(sx / n);
                scz = static_cast<float>(sz / n);
                // robust radius: 85th percentile of the distances (a lone spot fire must not push the camera away)
                std::vector<float> dist;
                for (float z = -world.sizeZ * 0.5f; z < world.sizeZ * 0.5f; z += 1.f)
                    for (float x = -world.sizeX * 0.5f; x < world.sizeX * 0.5f; x += 1.f)
                        if (sim.charAt(x, z) > 0.5f) dist.push_back(std::hypot(x - scx, z - scz));
                std::sort(dist.begin(), dist.end());
                scr = std::max(10.f, dist[dist.size() * 85 / 100]);
            }
            std::fprintf(stderr, "worldgen_screenshot: firestory: burn scar centre (%.1f, %.1f), radius %.1f m\n", scx, scz, scr);
        }
        const float wdx = std::sin(storm.windDirection), wdz = std::cos(storm.windDirection);
        const float camDist = std::max(48.f, scr * 2.4f + 22.f);
        const float camX = scx - wdx * camDist + wdz * camDist * 0.30f, camZ = scz - wdz * camDist - wdx * camDist * 0.30f;
        const float camGround = std::max(world.heightAt(camX, camZ), world.waterLevelWorld);
        const float camHeight = camDist * 0.42f;
        const fuhgl::math::Vec3 lookAt{scx, world.heightAt(scx, scz) + 1.f, scz};

        struct FireShot { const char* name; const std::vector<unsigned char>* blob; weather::WeatherType type; float tod; bool bolt; };
        const FireShot shots[] = {
            {"spring", &blobSpring, weather::WeatherType::Clear, 11.5f, false},
            {"storm", &blobDry, weather::WeatherType::Thunderstorm, 18.2f, true},
            {"ignition", &blobIgnition, weather::WeatherType::Thunderstorm, 18.2f, false},
            {"wildfire", &blobWildfire, weather::WeatherType::Thunderstorm, 18.4f, false},
            {"aftermath", &blobAfter, weather::WeatherType::PartlyCloudy, 7.0f, false},
        };
        int frameNo = 0;
        for (const FireShot& sh : shots) {
            ++frameNo;
            if (!args.only.empty() && args.only != sh.name) continue;
            std::string err;
            if (!sim.deserialize(*sh.blob, &err)) { std::fprintf(stderr, "worldgen_screenshot: restore failed: %s\n", err.c_str()); return 1; }
            // burnt trees / bushes thin out (seeded per placement), nothing near the camera
            std::vector<procedural::PlacedMesh> trees = world.trees, bushes = world.bushes;
            std::uint32_t id = 0;
            const auto burnt = [&](const procedural::PlacedMesh& pm) { return !sim.survives(pm.position.x, pm.position.z, id++); };
            trees.erase(std::remove_if(trees.begin(), trees.end(), burnt), trees.end());
            id = 100000u;
            bushes.erase(std::remove_if(bushes.begin(), bushes.end(), burnt), bushes.end());
            const auto nearCam = [&](const procedural::PlacedMesh& pm) {
                return std::hypot(pm.position.x - camX, pm.position.z - camZ) < 12.f;
            };
            trees.erase(std::remove_if(trees.begin(), trees.end(), nearCam), trees.end());
            bushes.erase(std::remove_if(bushes.begin(), bushes.end(), nearCam), bushes.end());

            scene::Scene scene;
            MeshArena arena;
            const fuhgl::Texture splatTex = makeSplatAlbedoTex(
                world, [&](const fuhgl::math::Vec3& c, float x, float z) { return sim.surfaceTint(c, x, z); });
            fuhgl::render::Mesh terrainMesh;
            terrainMesh.setMeshData(terrainMeshData(world));
            {
                scene::MeshEntry& te = scene.root().createChild("terrain").attach<scene::MeshComponent>().addMesh(&terrainMesh);
                te.albedo = {1.f, 1.f, 1.f};
                te.albedoTexture = &splatTex;
                te.roughness = 1.f;
                te.castShadow = true;
                te.materialId = 1;
            }
            scene.root().effects.enable(render::Effect::Water);
            scene::Node& wn = scene.root().createChild("lake");
            wn.translation = {0.f, world.waterLevelWorld, 0.f};
            scene::WaterComponent* water = &wn.attach<scene::WaterComponent>();
            if (!water->surface.create(160, p.worldSize * 1.1f)) return 1;
            water->surface.reflectionStrength = 0.2f;
            water->surface.deepColor = {0.004f, 0.05f, 0.11f};
            water->surface.shallowColor = {0.06f, 0.30f, 0.38f};
            auto addPlant = [&](const std::string& prefix, const std::vector<procedural::PlacedMesh>& plants, std::uint32_t mid) {
                for (std::size_t i = 0; i < plants.size(); ++i) {
                    const procedural::PlacedMesh& t = plants[i];
                    scene::Node& n = scene.root().createChild(prefix + std::to_string(i));
                    n.translation = t.position;
                    n.rotation = fuhgl::math::fromAxisAngle(t.rotY, {0.f, 1.f, 0.f});
                    n.scale = {t.scale, t.scale, t.scale};
                    scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(world.meshOf(t)));
                    e.albedo = sim.surfaceTint(t.tint * 0.5f, t.position.x, t.position.z) * 2.f; // drought browns the crowns
                    e.roughness = 0.9f;
                    e.castShadow = true;
                    e.materialId = mid;
                }
            };
            addPlant("tree", trees, 30);
            addPlant("bush", bushes, 31);
            addPlant("rock", world.rocks, 32);
            // no instanced grass here: it is not driven by the simulation and would hide the burn scar
            const std::vector<render::FireSource> fires = sim.fireSources(24, 4);
            for (std::size_t i = 0; i < fires.size(); ++i) {
                scene::FireComponent& fc = scene.root().createChild("fire" + std::to_string(i)).attach<scene::FireComponent>();
                fc.fire = fires[i];
                fc.fire.radius = std::min(fc.fire.radius, 2.5f);
                fc.fire.height = 3.f + 5.f * fires[i].intensity;
                fc.fire.intensity = 1.5f + fires[i].intensity;
                fc.fire.plumeHeight = 3.f * fc.fire.height;
                fc.fire.hazeStrength = 0.4f;
                fc.emitLight = i < 6;
                fc.lightIntensity = 40.f;
                fc.lightRange = 18.f;
            }
            addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{-0.35f, 0.35f, 0.85f}));
            scene::WeatherComponent& wcomp = scene.root().createChild("weather").attach<scene::WeatherComponent>();
            wcomp.system = weather::WeatherSystem(args.seed);
            weather::WeatherParams wp = weather::presetFor(sh.type);
            wp.rainIntensity = 0.f; // dry thunderstorm: lightning without rain
            wp.fogDensity = 0.0009f;
            wp.wetness = sh.type == weather::WeatherType::PartlyCloudy ? 0.5f : 0.f;
            if (sh.type == weather::WeatherType::Thunderstorm) wp.cloudCoverage = 0.85f;
            if (sh.type == weather::WeatherType::PartlyCloudy) wp.cloudCoverage = 0.5f;
            wcomp.system.setDayOfYear(200);
            wcomp.system.setParams(wp);
            wcomp.system.setTimeOfDay(sh.tod);
            for (render::Effect e : {render::Effect::Sky, render::Effect::VolumetricFog, render::Effect::Bloom,
                                     render::Effect::Fire, render::Effect::HeatHaze, render::Effect::Lightning})
                scene.root().effects.enable(e);
            scene.root().effects.params.bloomThreshold = 1.4f;
            scene.root().effects.params.shadowCenter = {strike.x, strike.y, strike.z};
            scene.root().effects.params.shadowRadius = 120.f;
            renderer.bloomThreshold = 1.4f;
            renderer.volumetricSteps = 32;
            renderer.volumetricMaxDist = 220.f;

            // the strike frame: time the weather system's flash into the last rendered frame and put
            // the bolt on the cell the simulation picked
            fuhgl::render::Mesh boltMesh;
            if (sh.bolt) {
                weather::WeatherSystem probe = wcomp.system;
                int k = 0;
                while (k < 20000 && !(k >= args.frames && probe.lightningFlash() > 0.45f && probe.lightningFlash() < 0.7f)) { probe.update(1.f / 60.f); ++k; }
                for (int i = 0; i < k - args.frames + 1; ++i) wcomp.system.update(1.f / 60.f);
                const fuhgl::math::Vec3 dir{0.08f, -1.f, 0.05f};
                boltMesh.setMeshData(weather::makeLightningBolt(args.seed * 7u + 3u, dir, 30.f));
                scene::Node& bn = scene.root().createChild("bolt");
                bn.scale = {1.0f, 3.2f, 1.0f}; // 96 m tall, thin; the bolt ends on the strike cell
                bn.translation = strike + fuhgl::math::Vec3{-0.08f * 30.f * bn.scale.x, 30.f * bn.scale.y, -0.05f * 30.f * bn.scale.z};
                scene::MeshEntry& be = bn.attach<scene::MeshComponent>().addMesh(&boltMesh);
                be.castShadow = false;
                be.materialId = 0;
                be.emissive = {14.f, 16.f, 22.f};
            }
            cam.position = {camX, camGround + camHeight, camZ};
            aimAt(cam, lookAt);
            const std::string path = args.prefix + "_fire_" + std::to_string(frameNo) + "_" + sh.name + ".png";
            renderer.resetTemporalHistory();
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, path, &water->surface, &env, &wcomp.system)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", path.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s (%zu fires, %zu trees)\n", path.c_str(), fires.size(), trees.size());
        }
    }

    // --- tropical: a big sea bay with a fishing village on the west beach, rendered at
    //     sunset with light cloud cover. The G38 weather state drives sun light, the
    //     procedural sky, volumetric clouds and fog; the tropical climate maps (hot +
    //     humid shore) drive the jungle vegetation. Writes <prefix>_tropical_sunset.png --
    if (doTropical) {
        procedural::WorldGenParams p;
        p.era = args.era;
        p.mode = procedural::WorldGenParams::Mode::Landscape;
        p.seed = args.seed;
        p.worldSize = 420.f;        // big enough for a land strip west of the bay
        p.terrainGrid = 193;
        p.terrainHeight = 22.f;
        p.warpStrength = 0.5f;
        p.heightExponent = 0.8f;
        p.waterLevel = 0.33f;       // the sea (a bit higher -> wider beach band)
        p.lakeCarve = 0.22f;
        p.lakeRadius = 120.f;       // one big bay: the far shore stays below the horizon
        p.erosionDroplets = 3000;
        p.thermalPasses = 3;
        p.riverCount = 6;
        p.treeCount = 1100;         // humid shore -> jungle biome -> dense broadleaf G37 trees
        p.bushCount = 900;
        p.rockCount = 40;
        p.grassBlades = 18000;
        p.treeMinDist = 5.f;
        p.settlementCount = 0;      // the fishing village is placed explicitly below
        p.clutterCount = 0;         // G39a: re-scattered below on the flattened beach plateau
        p.tempNoiseScale = 0.004f;  // little temperature variation: stays hot at the equator
        p.humidityRiverBoost = 0.9f;
        p.lapseRate = 0.3f;         // hills stay warm, so the shore stays jungle
        procedural::GeneratedWorld world = procedural::generateWorld(p);
        printLifeZones(world.lifeZones);
        const int g = world.gridW;

        // sea center + west rim of the bay (NOT the outer ocean at the map edge): the
        // beach and village face east, toward the low evening sun over the water
        float seaCx = 0.f, seaCz = 0.f, westX = 1e9f, westZ = 0.f;
        int seaN = 0;
        const float searchR = p.lakeRadius * 0.95f; // bay interior only
        for (int j = 0; j < world.gridH; ++j)
            for (int i = 0; i < world.gridW; ++i) {
                if (world.heightmap[static_cast<std::size_t>(i) + world.gridW * j] >= p.waterLevel) continue;
                const float x = (static_cast<float>(i) / (g - 1) - 0.5f) * world.sizeX;
                const float z = (static_cast<float>(j) / (g - 1) - 0.5f) * world.sizeZ;
                if (std::hypot(x, z) > searchR) continue;
                seaCx += x; seaCz += z; ++seaN;
                if (x < westX) { westX = x; westZ = z; }
            }
        if (seaN > 0) { seaCx /= seaN; seaCz /= seaN; } else { westX = -p.lakeRadius; westZ = 0.f; }
        std::fprintf(stderr,
                     "worldgen_screenshot: tropical seed %u: sea center (%.1f, %.1f), west shore (%.1f, %.1f)\n",
                     args.seed, seaCx, seaCz, westX, westZ);

        // flatten a beach plateau for the fishing village just inland of the west bay rim
        fuhgl::math::Vec2 vc{westX - 10.f, westZ};
        for (int t = 0; t < 4 && world.heightAt(vc.x, vc.y) < world.waterLevelWorld + 0.5f; ++t)
            vc.x -= 5.f; // walk inland until the ground is safely above the water
        const float vr = 20.f;
        const float plateauY = world.waterLevelWorld + 1.3f;
        const float plateauN = plateauY / world.heightScale;
        const auto ss = [](float e0, float e1, float x) {
            const float t = std::min(1.f, std::max(0.f, (x - e0) / (e1 - e0)));
            return t * t * (3.f - 2.f * t);
        };
        for (int j = 0; j < world.gridH; ++j)
            for (int i = 0; i < world.gridW; ++i) {
                const float x = (static_cast<float>(i) / (g - 1) - 0.5f) * world.sizeX;
                const float z = (static_cast<float>(j) / (g - 1) - 0.5f) * world.sizeZ;
                const float d = std::hypot(x - vc.x, z - vc.y);
                const float t = 1.f - ss(vr * 0.55f, vr, d);
                float& h = world.heightmap[static_cast<std::size_t>(i) + g * j];
                h = h * (1.f - t) + plateauN * t;
            }
        // keep the village disc clear of scatter, then re-scatter clutter on the final terrain
        const auto inVillage = [&](const fuhgl::math::Vec3& pos) {
            return std::hypot(pos.x - vc.x, pos.z - vc.y) < vr + 5.f;
        };
        const auto notInVillage = [&](const procedural::PlacedMesh& pm) { return !inVillage(pm.position); };
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(), notInVillage),
                          world.trees.end());
        world.bushes.erase(std::remove_if(world.bushes.begin(), world.bushes.end(), notInVillage),
                           world.bushes.end());
        world.rocks.erase(std::remove_if(world.rocks.begin(), world.rocks.end(), notInVillage),
                          world.rocks.end());
        // beach camera spot well west of the village (>= 22 wu from the village center, so
        // the houses are clearly midground and none blocks the lens): the lowest dry-land
        // cell on the beach strip (2D scan, the land strip west of the bay is narrow)
        float camX = vc.x - 30.f, camZ = vc.y + 10.f, camGround = 1e9f;
        for (float dz = 4.f; dz <= 24.f; dz += 8.f)
            for (float x = vc.x - 48.f; x <= vc.x - 22.f; x += 2.f) {
                const float gy = world.heightAt(x, vc.y + dz);
                if (gy < world.waterLevelWorld + 0.4f) continue; // stay on dry land
                if (gy < camGround) { camGround = gy; camX = x; camZ = vc.y + dz; }
            }
        if (camGround > 1e8f) { // no dry cell: hover just above the waterline
            camGround = world.waterLevelWorld;
            camX = vc.x - 26.f; camZ = vc.y + 10.f;
        }
        // keep a view corridor from the village toward the sea/sun (east) free of trees,
        // so the low sun and its god rays stay visible over the rooftops
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(),
                                         [&](const procedural::PlacedMesh& pm) {
                                             return pm.position.x > vc.x + vr * 0.5f &&
                                                    pm.position.x < vc.x + 55.f &&
                                                    std::fabs(pm.position.z - vc.y) < 28.f;
                                         }),
                          world.trees.end());
        // keep trees clear of the camera line (a tree crossing the near plane renders as a
        // green star blob); the beach camera sits west of the village looking east
        world.trees.erase(std::remove_if(world.trees.begin(), world.trees.end(),
                                         [&](const procedural::PlacedMesh& pm) {
                                             return std::hypot(pm.position.x - camX,
                                                               pm.position.z - camZ) < 9.f;
                                         }),
                          world.trees.end());
        std::vector<fuhgl::math::Vec2> clutterBuildings{{vc.x, vc.y}};
        const std::vector<procedural::ClutterItem> clutter =
            rescatterClutter(world, nullptr, world.trees, clutterBuildings, 600, args.seed ^ 0xC17u);

        scene::Scene scene;
        MeshArena arena;
        const fuhgl::Texture splatTex = makeSplatAlbedoTex(world);
        scene::Node& tn = scene.root().createChild("terrain");
        fuhgl::render::Mesh terrainMesh;
        terrainMesh.setMeshData(terrainMeshData(world));
        {
            scene::MeshEntry& te = tn.attach<scene::MeshComponent>().addMesh(&terrainMesh);
            te.albedoTexture = &splatTex;
            te.roughness = 1.f;
            te.castShadow = true;
            te.materialId = 1;
        }

        // the sea: one big tropical water surface (turquoise shallows)
        scene::Node& wn = scene.root().createChild("sea");
        wn.translation = {0.f, world.waterLevelWorld, 0.f};
        scene::WaterComponent* water = &wn.attach<scene::WaterComponent>();
        if (!water->surface.create(200, p.worldSize * 1.2f)) {
            std::fprintf(stderr, "worldgen_screenshot: sea create failed\n");
            return 1;
        }
        water->surface.waves = {
            {{1.f, 0.20f}, 0.20f, 18.f, 2.2f, 0.60f},
            {{0.6f, 0.8f}, 0.12f, 9.f, 1.5f, 0.50f},
            {{-0.4f, 0.9f}, 0.07f, 5.f, 1.1f, 0.40f},
        };
        water->surface.reflectionStrength = 0.85f;
        water->surface.foamStrength = 0.8f;
        water->surface.deepColor = {0.004f, 0.10f, 0.16f};
        water->surface.shallowColor = {0.06f, 0.45f, 0.48f};

        attachGrass(scene, arena, world, 0x6A55u + 3u); // G37 eco grass (instanced tufts)

        auto addPlant = [&](const std::string& prefix, const std::vector<procedural::PlacedMesh>& plants,
                            std::uint32_t materialId) {
            for (std::size_t i = 0; i < plants.size(); ++i) {
                const auto& t = plants[i];
                scene::Node& n = scene.root().createChild(prefix + std::to_string(i));
                n.translation = t.position;
                n.rotation = fuhgl::math::fromAxisAngle(t.rotY, {0.f, 1.f, 0.f});
                n.scale = {t.scale, t.scale, t.scale};
                scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(world.meshOf(t)));
                e.albedo = t.tint;
                e.roughness = 0.9f;
                e.castShadow = true;
                e.materialId = materialId;
            }
        };
        addPlant("tree", world.trees, 30);
        addPlant("bush", world.bushes, 31);
        addPlant("rock", world.rocks, 32);
        attachClutter(scene, arena, clutter);

        // the fishing village: rustic Village-style houses on the plateau, smaller huts down
        // at the beach strip; the BuildingContext comes from the shore climate maps
        procedural::BuildingContext vctx;
        {
            const auto sampleF = [&](const std::vector<float>& m) -> float {
                if (m.empty()) return 0.5f;
                const float u = std::min(1.f, std::max(0.f, vc.x / world.sizeX + 0.5f)) * (g - 1);
                const float v = std::min(1.f, std::max(0.f, vc.y / world.sizeZ + 0.5f)) * (g - 1);
                return m[static_cast<std::size_t>(u) + g * static_cast<std::size_t>(v)];
            };
            vctx.temperature = sampleF(world.temperature);
            vctx.humidity = sampleF(world.humidity);
            vctx.precipitation = std::min(1.f, vctx.humidity * 0.95f);
            vctx.biome = world.biome.empty() ? -1
                : static_cast<int>(world.biome[static_cast<std::size_t>(
                      std::min(1.f, std::max(0.f, vc.x / world.sizeX + 0.5f)) * (g - 1)) +
                    g * static_cast<std::size_t>(
                      std::min(1.f, std::max(0.f, vc.y / world.sizeZ + 0.5f)) * (g - 1))]);
            vctx.wealth = 0.4f;   // poor fishing village
            vctx.density = 0.25f;
            vctx.soilColor = {0.72f, 0.62f, 0.44f}; // sandy soil
        }
        std::fprintf(stderr, "worldgen_screenshot: tropical beach climate: T=%.2f H=%.2f biome=%d\n",
                     vctx.temperature, vctx.humidity, vctx.biome);
        procedural::HouseGenerator houseGen;
        std::uint32_t hs = args.seed ^ 0x11EAu;
        auto nextr = [&]() {
            hs = hs * 1664525u + 1013904223u;
            return static_cast<float>(hs >> 8) * (1.f / 16777216.f);
        };
        int houseCount = 0;
        std::vector<fuhgl::math::Vec2> houseSpots; // for keeping garden plants clear of doors
        auto placeHouse = [&](const procedural::HouseMesh& hm, float x, float y, float z, float rotY) {
            scene::Node& n = scene.root().createChild("fhouse" + std::to_string(houseCount++));
            n.translation = {x, y, z};
            n.rotation = fuhgl::math::fromAxisAngle(rotY, {0.f, 1.f, 0.f});
            scene::MeshComponent& mc = n.attach<scene::MeshComponent>();
            attachHouseParts(mc, arena, houseTex, hm.walls, hm.glass, hm.details, hm.interior, hm.doors, hm.roof, static_cast<int>(hm.spec.facade), static_cast<int>(hm.spec.roofMaterial));
        };
        // houses only on the sea side of the village center (gx >= 0), so none stands
        // between the beach camera and the village
        for (int gz = -3; gz <= 3; ++gz)
            for (int gx = 0; gx <= 2; ++gx) {
                if (nextr() < 0.2f) continue;
                const float hx = vc.x + gx * 7.f + (nextr() - 0.5f) * 2.f;
                const float hz = vc.y + gz * 7.f + (nextr() - 0.5f) * 2.f;
                if (std::hypot(hx - vc.x, hz - vc.y) > vr - 4.f) continue;
                const float groundY = world.heightAt(hx, hz);
                if (groundY < world.waterLevelWorld + 0.8f) continue; // keep houses on dry sand
                const bool beachHut = hx > vc.x + vr * 0.5f; // small huts down at the waterline
                const std::uint32_t hseed =
                    args.seed ^ (0x5EEDu + static_cast<std::uint32_t>(houseCount) * 7919u);
                auto hp = procedural::HouseGenerator::randomParams(procedural::HouseStyle::Village,
                                                                    8.f, hseed, vctx);
                hp.seed = hseed;
                hp.width = beachHut ? 4.f + nextr() * 1.5f : 6.f + nextr() * 2.5f;
                hp.depth = beachHut ? 3.5f + nextr() * 1.5f : 5.f + nextr() * 2.5f;
                auto hm = houseGen.generate(hp);
                hm.spec.facade = procedural::FacadeMaterial::Plaster; // whitewashed tropical huts
                placeHouse(hm, hx, groundY, hz, nextr() * 2.f * fuhgl::math::kPi);
                houseSpots.push_back({hx, hz});
            }
        // dense tropical planting around the village: a broadleaf tree ring around the
        // clearing plus garden plants (bushes/small trees) between and around the houses,
        // kept 2.5 wu clear of the house spots
        // G37 eco plants: the tropical site climate grows palms by the water, rainforest
        // crowns and lush broadleaf shrubs — the same generator as the world scatter
        int plantCount = 0;
        auto placePlant = [&](procedural::PlantHabit habit, float x, float z, float /*scale*/) {
            const float th = world.heightAt(x, z);
            if (th < world.waterLevelWorld + 0.15f) return;
            const unsigned pseed = args.seed ^ (0x7EAFu + static_cast<std::uint32_t>(plantCount) * 131u);
            const fuhgl::render::MeshData pmesh = ecoPlantMesh(world, x, z, habit, pseed, 0.5f);
            scene::Node& n = scene.root().createChild("vplant" + std::to_string(plantCount++));
            n.translation = {x, th, z};
            n.rotation = fuhgl::math::fromAxisAngle(nextr() * 2.f * fuhgl::math::kPi, {0.f, 1.f, 0.f});
            scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(pmesh));
            e.albedo = {0.85f, 1.f, 0.85f};
            e.roughness = 0.9f;
            e.castShadow = true;
            e.materialId = 30;
        };
        for (int t = 0; t < 60; ++t) { // broadleaf tree ring around the clearing
            const float ang = nextr() * 2.f * fuhgl::math::kPi;
            const float rad = vr + 2.f + nextr() * 9.f;
            const float tx = vc.x + std::cos(ang) * rad, tz = vc.y + std::sin(ang) * rad;
            if (tx > vc.x + vr * 0.6f) continue; // keep the sea view (sun) open on the east
            placePlant(procedural::PlantHabit::Tree, tx, tz, 0.7f + 0.6f * nextr());
        }
        for (int t = 0; t < 60; ++t) { // garden plants in the village disc, clear of houses
            const float ang = nextr() * 2.f * fuhgl::math::kPi;
            const float rad = vr * 0.3f + nextr() * (vr * 0.85f);
            const float bx = vc.x + std::cos(ang) * rad, bz = vc.y + std::sin(ang) * rad;
            bool nearHouse = false;
            for (const auto& hs : houseSpots)
                if (std::hypot(bx - hs.x, bz - hs.y) < 2.5f) { nearHouse = true; break; }
            if (nearHouse) continue;
            placePlant(nextr() < 0.75f ? procedural::PlantHabit::Shrub : procedural::PlantHabit::Tree,
                       bx, bz, 0.4f + 0.5f * nextr());
        }
        std::fprintf(stderr, "worldgen_screenshot: tropical seed %u: %d garden plants around %d houses\n",
                     args.seed, plantCount, houseCount);
        std::fprintf(stderr, "worldgen_screenshot: tropical seed %u: %d houses on the beach\n",
                     args.seed, houseCount);

        // G38 weather: sunset (low sun toward +X, over the sea) + light cloud cover; the
        // weather state drives the sun light, the procedural sky, volumetric clouds and fog
        scene::WeatherComponent& wcomp =
            scene.root().createChild("weather").attach<scene::WeatherComponent>();
        wcomp.system = weather::WeatherSystem(args.seed ^ 0x7A0Fu);
        wcomp.system.setTimeOfDay(17.4f); // sun ~6 deg up: clearly blue zenith, warm glow at the horizon/sea
        weather::WeatherParams wp = weather::presetFor(weather::WeatherType::PartlyCloudy);
        wp.cloudCoverage = 0.22f;  // few scattered clouds: the sky stays blue
        wp.cloudDensity = 0.20f;   // light volumetric haze only
        wp.fogDensity = 0.0005f;   // clear air
        wp.wetness = 0.25f;        // damp beach at dusk (Wetness + SSR puddles)
        wp.sunVisibility = 1.f;
        wp.windSpeed = 2.5f;
        wcomp.system.setParams(wp);

        // warm sunset sky cubemap + IBL (the procedural G38 sky overrides the cubemap)
        fuhgl::Skybox sunsetSky;
        fuhgl::render::Environment envSunset;
        const fuhgl::render::Environment* envUse = &env;
        if (sunsetSky.create()) {
            sunsetSky.makeGradient({0.16f, 0.20f, 0.42f}, {1.0f, 0.52f, 0.22f}, 256);
            if (sunsetSky.texture().id() != 0) {
                renderer.setSkyCubemap(&sunsetSky.texture());
                if (envSunset.createFromCubemap(sunsetSky.texture(), 16, 32, 64)) {
                    envSunset.intensity = 0.55f;
                    envUse = &envSunset;
                }
            }
        }

        cam.fovY = fuhgl::math::radians(55.f);
        scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;
        // full effect stack of the framework for the beauty shot
        scene.root().effects.enable(render::Effect::Taa);
        scene.root().effects.enable(render::Effect::Upscale);
        scene.root().effects.enable(render::Effect::Tonemap); // HDR chain -> ACES (HDR stays on)
        scene.root().effects.enable(render::Effect::CsmShadows);
        scene.root().effects.enable(render::Effect::ContactShadows); // raymarched on the sun light
        scene.root().effects.enable(render::Effect::Ibl);
        scene.root().effects.enable(render::Effect::Sky);
        scene.root().effects.enable(render::Effect::VolumetricFog);
        scene.root().effects.enable(render::Effect::Water);
        scene.root().effects.enable(render::Effect::Bloom);
        scene.root().effects.enable(render::Effect::Hbao);
        scene.root().effects.enable(render::Effect::Ssr);      // glossy wet sand + water
        scene.root().effects.enable(render::Effect::Wetness);  // damp beach at dusk
        scene.root().effects.enable(render::Effect::Gi);       // screen-space GI
        scene.root().effects.enable(render::Effect::Subsurface); // backlit leaves at sunset
        scene.root().effects.enable(render::Effect::LensFlare); // glow/ghosts/streak at the sun
        scene.root().effects.enable(render::Effect::Anamorphic);
        scene.root().effects.enable(render::Effect::ChromaticAberration);
        enableWeathering(scene, plateauY, vctx.humidity, vctx.soilColor, world.waterLevelWorld);
        // two warm lantern point lights in the village square (the directional sun comes
        // from the weather state; point lights survive WeatherSystem::applyTo)
        for (int l = 0; l < 2; ++l) {
            scene::Node& ln = scene.root().createChild("lantern" + std::to_string(l));
            ln.translation = {vc.x + (l == 0 ? 6.f : -5.f), plateauY + 2.3f, vc.y + (l == 0 ? 5.f : -6.f)};
            ln.attach<scene::LightComponent>().light =
                fuhgl::render::Light::point({0.f, 0.f, 0.f}, {1.0f, 0.55f, 0.25f}, 26.f, 20.f);
        }
        // crepuscular god rays toward the low sun (tonemap pass)
        renderer.godRays.enabled = true;
        renderer.godRays.strength = 0.18f; // crepuscular rays toward the sun, without hazing the sky
        renderer.godRays.decay = 0.95f;
        renderer.godRays.samples = 48;
        scene.root().effects.params.lensFlareStrength = 0.35f; // (Effects::applyTo writes the renderer each frame)
        scene.root().effects.params.anamorphicStrength = 0.25f;
        // exposure is applied via renderToPng's override (weather would overwrite the param)
        scene.root().effects.params.taaBlend = 0.08f;
        scene.root().effects.params.shadowCenter = {vc.x, plateauY, vc.y};
        scene.root().effects.params.shadowRadius = 140.f;
        scene.root().effects.params.shadowZNear = 1.f;
        scene.root().effects.params.shadowZFar = 500.f;
        renderer.bloomThreshold = 1.3f; // only the sun disk itself blooms
        renderer.bloomStrength = 0.5f;
        renderer.volumetricSteps = 16;
        renderer.volumetricMaxDist = 30.f; // short volume: ground haze only, the sky stays blue
        renderer.ssrMaxSteps = 16;
        renderer.ssrMaxDist = 45.f;

        // beach vantage west of the village at sand level, looking east and only slightly
        // down: beach in the foreground, village midground, sea + low sun beyond
        cam.position = {camX, camGround + 3.0f, camZ};
        aimAt(cam, {vc.x + 12.f, world.waterLevelWorld + 1.5f, vc.y});
        const std::string tPath = args.prefix + "_tropical_sunset.png";
        if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, tPath,
                         &water->surface, envUse, &wcomp.system, 4.f, 1.0f)) {
            std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", tPath.c_str());
            return 1;
        }
        std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", tPath.c_str());
    }

    // --- panorama: big vegetated landscape + WFC city at a river + village at the lake,
    //     connected by a G38 least-cost road (bridges over water) ------------------------
    // --- world "aus einem Guss": generateWorld(Mode::World) — ONE call builds the terrain,
    //     the settlement hierarchy (WFC city on a leveled plate with a street gate, villages,
    //     hamlets with road-facing houses on house pads), one G38 road network between all of
    //     them, vegetation + clutter that keep off every footprint. The app only attaches it.
    if (doWorld) {
        procedural::WorldGenParams p = procedural::worldPresetParams(args.seed);
        p.era = args.era;
        p.roadSurface = surfaceFromName(args.surface == "asphalt" ? "cobble" : args.surface); // old-town cobble
        p.wetRoads = args.wet;
        const procedural::GeneratedWorld world = procedural::generateWorld(p);
        printLifeZones(world.lifeZones);
        std::size_t cityHouses = 0;
        for (const auto& c : world.cities) cityHouses += c.buildings.size();
        std::fprintf(stderr,
                     "worldgen_screenshot: world seed %u: grid %d, %zu settlements, %zu cities (%zu houses), "
                     "%zu village/hamlet houses, %zu trees, %zu bushes, %zu rocks, %zu road props, %zu clutter\n",
                     args.seed, world.gridW, world.settlements.size(), world.cities.size(), cityHouses,
                     world.buildings.size(), world.trees.size(), world.bushes.size(), world.rocks.size(),
                     world.roadProps.size(), world.clutter.size());
        for (const auto& s : world.settlements)
            std::fprintf(stderr, "worldgen_screenshot:   %s at (%.1f, %.1f), %zu houses\n",
                         s.kind == procedural::SettlementKind::City ? "city"
                         : s.kind == procedural::SettlementKind::Village ? "village" : "hamlet",
                         s.center.x, s.center.y, s.houseCount);
        {
            // facade / roof material histogram (era rules check): brick plaster stone wood adobe concrete
            int fac[6] = {0, 0, 0, 0, 0, 0}, roof[6] = {0, 0, 0, 0, 0, 0};
            auto count = [&](const procedural::PlacedMesh& b) {
                if (b.facade >= 0 && b.facade < 6) ++fac[b.facade];
                if (b.roofMaterial >= 0 && b.roofMaterial < 6) ++roof[b.roofMaterial];
            };
            for (const auto& b : world.buildings) count(b);
            for (const auto& c : world.cities) for (const auto& b : c.buildings) count(b);
            std::fprintf(stderr,
                         "worldgen_screenshot: era %s facades brick %d plaster %d stone %d wood %d adobe %d concrete %d"
                         " | roofs tiles %d slate %d shingles %d thatch %d metal %d membrane %d\n",
                         procedural::eraName(p.era), fac[0], fac[1], fac[2], fac[3], fac[4], fac[5], roof[0], roof[1],
                         roof[2], roof[3], roof[4], roof[5]);
        }

        scene::Scene scene;
        MeshArena arena;
        const fuhgl::Texture splatTex = makeSplatAlbedoTex(world);
        scene::Node& tn = scene.root().createChild("terrain");
        fuhgl::render::Mesh terrainMesh;
        terrainMesh.setMeshData(terrainMeshData(world));
        {
            scene::MeshEntry& te = tn.attach<scene::MeshComponent>().addMesh(&terrainMesh);
            te.albedoTexture = &splatTex;
            te.roughness = 1.f;
            te.castShadow = true;
            te.materialId = 1;
        }
        scene.root().effects.enable(render::Effect::Water);
        scene::Node& wn = scene.root().createChild("water");
        wn.translation = {0.f, world.waterLevelWorld, 0.f};
        scene::WaterComponent* water = &wn.attach<scene::WaterComponent>();
        water->surface.create(192, p.worldSize * 1.1f);
        water->surface.waves = {
            {{1.f, 0.15f}, 0.22f, 16.f, 2.0f, 0.55f},
            {{0.7f, 0.7f}, 0.14f, 8.f, 1.4f, 0.45f},
            {{-0.5f, 0.86f}, 0.08f, 4.5f, 1.0f, 0.35f},
        };
        water->surface.reflectionStrength = 0.8f;
        water->surface.foamStrength = 0.8f;
        water->surface.deepColor = {0.004f, 0.05f, 0.11f};
        water->surface.shallowColor = {0.06f, 0.30f, 0.38f};
        attachGrass(scene, arena, world, 0x6A55u + 4u); // G37 eco grass (instanced tufts)
        auto addPlaced = [&](scene::Node& parent, const std::string& prefix,
                             const std::vector<procedural::PlacedMesh>& v, const fuhgl::math::Vec3& albedo,
                             std::uint32_t materialId) {
            for (std::size_t i = 0; i < v.size(); ++i) {
                const auto& t = v[i];
                scene::Node& n = parent.createChild(prefix + std::to_string(i));
                n.translation = t.position;
                n.rotation = fuhgl::math::fromAxisAngle(t.rotY, {0.f, 1.f, 0.f});
                n.scale = {t.scale, t.scale, t.scale};
                scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(world.meshOf(t)));
                e.albedo = {t.tint.x * albedo.x, t.tint.y * albedo.y, t.tint.z * albedo.z};
                e.roughness = 0.9f;
                e.castShadow = true;
                e.materialId = materialId;
            }
        };
        // one house = walls (facade POM set) + glass + details + interior + doors + roof
        auto addHouse = [&](scene::Node& parent, const std::string& name, const procedural::PlacedMesh& b) {
            scene::Node& n = parent.createChild(name);
            n.translation = b.position;
            n.rotation = fuhgl::math::fromAxisAngle(b.rotY, {0.f, 1.f, 0.f});
            n.scale = {b.scale, b.scale, b.scale};
            scene::MeshComponent& mc = n.attach<scene::MeshComponent>();
            attachHouseParts(mc, arena, houseTex, b.mesh, b.glassMesh, b.detailMesh, b.interiorMesh, b.doorMesh, b.roofMesh, b.facade, b.roofMaterial);
        };
        addPlaced(scene.root(), "tree", world.trees, {1.f, 1.f, 1.f}, 30);
        addPlaced(scene.root(), "bush", world.bushes, {1.f, 1.f, 1.f}, 31);
        addPlaced(scene.root(), "rock", world.rocks, {1.f, 1.f, 1.f}, 32);
        addPlaced(scene.root(), "roadprop", world.roadProps, {1.f, 1.f, 1.f}, 33);
        attachClutter(scene, arena, world.clutter);
        // G39c ambient life: keep ground critters out of cities/villages, swallows above them
        std::vector<procedural::LifeZone> worldZones = world.lifeZones;
        {
            std::vector<std::pair<fuhgl::math::Vec2, float>> sites;
            for (const auto& st : world.settlements)
                if (st.kind != procedural::SettlementKind::Hamlet) sites.push_back({st.center, st.radius});
            adaptLifeZones(worldZones, world, sites);
        }
        AmbientLifeLayer life;
        life.attach(scene, world, &worldZones);
        AmbientLifeHook lifeHook(life);
        if (world.roads.vertexCount() > 0)
            addMeshNode(scene, arena, "roads", world.roads, {1.f, 1.f, 1.f}, 0.95f, 1, true);
        if (world.bridges.vertexCount() > 0)
            addMeshNode(scene, arena, "bridges", world.bridges, {1.f, 1.f, 1.f}, 0.8f, 10, true);
        for (std::size_t i = 0; i < world.buildings.size(); ++i)
            addHouse(scene.root(), "house" + std::to_string(i), world.buildings[i]);
        // cities: city-local meshes under one node at the plate origin (like a Mode::City world)
        // NOTE: roadTex must outlive the scene — MeshEntries keep &roadTex.albedo
        const RoadTexSet roadTex = makeRoadTexSet(p.roadSurface, 256);
        for (std::size_t ci = 0; ci < world.cities.size(); ++ci) {
            const procedural::PlacedCity& c = world.cities[ci];
            scene::Node& cn = scene.root().createChild("city" + std::to_string(ci));
            cn.translation = c.origin;
            auto cityMesh = [&](const char* name, const fuhgl::render::MeshData& md, std::uint32_t mid) {
                if (md.vertexCount() == 0) return;
                scene::Node& n = cn.createChild(name);
                scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(md));
                e.albedo = {1.f, 1.f, 1.f};
                e.roughness = 1.f;
                e.materialId = mid;
                e.castShadow = false;
            };
            cityMesh("ground", c.ground, 2);
            cityMesh("pavements", c.pavements, 2);
            cityMesh("districts", c.districts, 4);
            {
                scene::Node& rn = cn.createChild("streets");
                scene::MeshEntry& re = rn.attach<scene::MeshComponent>().addMesh(arena.add(c.roads));
                setupRoadEntry(re, roadTex.albedo, roadTex.height, roadTex.normal, roadTex.pom, c.wetRoads);
            }
            for (std::size_t i = 0; i < c.buildings.size(); ++i)
                addHouse(cn, "chouse" + std::to_string(i), c.buildings[i]);
            addPlaced(cn, "parkbush", c.bushes, {0.8f, 1.f, 0.8f}, 7);
            // era landmarks (church / temple) + city wall: plain vertex-colored masonry
            for (std::size_t i = 0; i < c.landmarks.size(); ++i) {
                const procedural::PlacedMesh& lm = c.landmarks[i];
                scene::Node& ln = cn.createChild("landmark" + std::to_string(i));
                ln.translation = lm.position;
                ln.rotation = fuhgl::math::fromAxisAngle(lm.rotY, {0.f, 1.f, 0.f});
                scene::MeshComponent& mc = ln.attach<scene::MeshComponent>();
                for (const fuhgl::render::MeshData* md : {&lm.mesh, &lm.roofMesh, &lm.detailMesh}) {
                    if (md->vertexCount() == 0) continue;
                    scene::MeshEntry& e = mc.addMesh(arena.add(*md));
                    e.albedo = {1.f, 1.f, 1.f};
                    e.roughness = md == &lm.detailMesh ? 0.55f : 0.85f;
                    e.castShadow = true;
                    e.materialId = 5;
                }
            }
            if (c.walls.vertexCount() > 0) {
                scene::Node& wn = cn.createChild("citywall");
                scene::MeshEntry& e = wn.attach<scene::MeshComponent>().addMesh(arena.add(c.walls));
                e.albedo = {1.f, 1.f, 1.f};
                e.roughness = 0.9f;
                e.castShadow = true;
                e.materialId = 5;
            }
        }
        // world-level civic buildings (castle on its hill)
        for (std::size_t i = 0; i < world.landmarks.size(); ++i) {
            const procedural::PlacedMesh& lm = world.landmarks[i];
            scene::Node& ln = scene.root().createChild("wlandmark" + std::to_string(i));
            ln.translation = lm.position;
            ln.rotation = fuhgl::math::fromAxisAngle(lm.rotY, {0.f, 1.f, 0.f});
            scene::MeshComponent& mc = ln.attach<scene::MeshComponent>();
            for (const fuhgl::render::MeshData* md : {&lm.mesh, &lm.roofMesh, &lm.detailMesh}) {
                if (md->vertexCount() == 0) continue;
                scene::MeshEntry& e = mc.addMesh(arena.add(*md));
                e.albedo = {1.f, 1.f, 1.f};
                e.roughness = 0.85f;
                e.castShadow = true;
                e.materialId = 5;
            }
        }
        addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{-0.35f, 0.62f, 0.45f}));
        scene.root().effects.params.shadowRadius = 220.f;
        scene.root().effects.enable(render::Effect::Ssr);
        enableWeathering(scene, world.waterLevelWorld, 0.55f, {0.36f, 0.29f, 0.21f}, world.waterLevelWorld);

        auto shoot = [&](const std::string& suffix) {
            const std::string path = args.prefix + suffix;
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, path,
                             &water->surface, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", path.c_str());
                return false;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", path.c_str());
            return true;
        };
        auto groundY = [&](float x, float z) { return std::max(world.heightAt(x, z), world.waterLevelWorld); };

        // pick the city + the nearest village (fallback: any settlement)
        const procedural::PlacedCity* city = world.cities.empty() ? nullptr : &world.cities[0];
        const procedural::Settlement* vil = nullptr;
        float bestD = 1e9f;
        for (const auto& s : world.settlements) {
            if (s.kind == procedural::SettlementKind::City) continue;
            const float d = city ? std::hypot(s.center.x - city->origin.x, s.center.y - city->origin.z)
                                 : static_cast<float>(s.kind == procedural::SettlementKind::Village ? 0 : 1);
            const float rank = d - (s.kind == procedural::SettlementKind::Village ? 60.f : 0.f);
            if (rank < bestD) { bestD = rank; vil = &s; }
        }
        const fuhgl::math::Vec2 cityC = city ? fuhgl::math::Vec2{city->origin.x, city->origin.z}
                                             : fuhgl::math::Vec2{0.f, 0.f};
        const fuhgl::math::Vec2 vilC = vil ? vil->center : fuhgl::math::Vec2{0.f, 0.f};

        if (dayCycle && vil) {
            // G38 weather drives the existing directional light (sun by day, moon by night),
            // the procedural sky, fog, volumetric clouds and the sun optics
            scene::WeatherComponent& wcomp = scene.root().createChild("weather").attach<scene::WeatherComponent>();
            wcomp.system = weather::WeatherSystem(args.seed);
            weather::WeatherParams wp = weather::presetFor(weather::WeatherType::PartlyCloudy);
            wp.cloudCoverage = 0.38f;
            wp.cloudDensity = 0.55f;
            wp.fogDensity = 0.0012f;
            wcomp.system.setParams(wp);
            wcomp.system.setDayOfYear(172); // midsummer: long day, high noon sun
            wcomp.system.setMoonPhase(0.5f);
            scene.root().effects.enable(render::Effect::Sky);
            scene.root().effects.enable(render::Effect::VolumetricFog);
            scene.root().effects.enable(render::Effect::Bloom);
            scene.root().effects.enable(render::Effect::Hbao);
            scene.root().effects.enable(render::Effect::LensFlare);
            scene.root().effects.enable(render::Effect::Anamorphic);
            scene.root().effects.params.godRays = true;
            scene.root().effects.params.godRaySamples = 48;
            scene.root().effects.params.exposure = 1.f;
            renderer.bloomThreshold = 1.4f;
            renderer.bloomStrength = 0.5f;
            renderer.volumetricSteps = 32;
            renderer.volumetricMaxDist = 260.f;
            scene.root().effects.params.shadowCenter = {vilC.x, world.heightAt(vilC.x, vilC.y), vilC.y};
            scene.root().effects.params.shadowRadius = 140.f;

            // night lighting: warm lit windows (a seeded subset) + lanterns at the village houses
            std::vector<scene::MeshEntry*> windows;
            std::function<void(scene::Node&)> collect = [&](scene::Node& n) {
                for (scene::MeshComponent* mc : n.findAll<scene::MeshComponent>())
                    for (scene::MeshEntry& e : mc->meshes)
                        if (e.materialId == 9) windows.push_back(&e);
                for (const auto& c : n.children()) collect(*c);
            };
            collect(scene.root());
            std::vector<scene::LightComponent*> lanterns;
            {
                int placed = 0;
                for (const auto& bd : world.buildings) {
                    if (placed >= 24) break;
                    if (std::hypot(bd.position.x - vilC.x, bd.position.z - vilC.y) > vil->radius * 1.3f) continue;
                    // lantern a few metres in front of the house (its local +Z faces the road)
                    const float fx = std::sin(bd.rotY), fz = std::cos(bd.rotY);
                    const float lx = bd.position.x + fx * 5.f, lz = bd.position.z + fz * 5.f;
                    scene::Node& ln = scene.root().createChild("nightlamp" + std::to_string(placed));
                    ln.translation = {lx, world.heightAt(lx, lz) + 2.6f, lz};
                    scene::LightComponent& lc = ln.attach<scene::LightComponent>();
                    lc.light = fuhgl::render::Light::point({0.f, 0.f, 0.f}, {1.0f, 0.62f, 0.30f}, 0.f, 9.f);
                    lanterns.push_back(&lc);
                    ++placed;
                }
            }
            auto setNight = [&](float night) {
                for (std::size_t i = 0; i < windows.size(); ++i) {
                    // ~60 % of the windows are lit, flickering-free warm interior light
                    const unsigned h = static_cast<unsigned>(i) * 2654435761u;
                    const bool lit = (h >> 16) % 10 < 6;
                    const float k = lit ? night * (0.8f + 0.4f * static_cast<float>((h >> 8) % 100) / 100.f) : 0.f;
                    windows[i]->emissive = fuhgl::math::Vec3{2.6f, 1.55f, 0.62f} * k;
                }
                for (scene::LightComponent* lc : lanterns) lc->light.intensity = 1.2f * night;
            };

            struct Shot { const char* name; float tod; bool intoSun; };
            const Shot shots[] = {{"dawn", 4.9f, true}, {"noon", 13.f, false},
                                  {"sunset", 19.3f, true}, {"night", 23.4f, false}};
            for (const Shot& sh : shots) {
                if (!args.only.empty() && args.only != sh.name) continue;
                wcomp.system.setTimeOfDay(sh.tod);
                setNight(wcomp.system.nightFactor());
                const fuhgl::math::Vec3 sd = wcomp.system.sunDirection();
                fuhgl::math::Vec2 toCam;
                if (sh.intoSun) {
                    // stand on the far side of the village and look across the roofs into the sun
                    const float l = std::max(1e-3f, std::hypot(sd.x, sd.z));
                    toCam = {-sd.x / l, -sd.z / l};
                } else {
                    const fuhgl::math::Vec2 toC{cityC.x - vilC.x, cityC.y - vilC.y};
                    const float tl = std::max(1.f, std::hypot(toC.x, toC.y));
                    toCam = {toC.x / tl, toC.y / tl};
                }
                const float r = vil->radius * 1.35f;
                const float camX = vilC.x + toCam.x * r, camZ = vilC.y + toCam.y * r;
                cam.position = {camX, groundY(camX, camZ) + 14.f, camZ};
                aimAt(cam, {vilC.x, world.heightAt(vilC.x, vilC.y) + (sh.intoSun ? 6.f : 1.f), vilC.y});
                const std::string path = args.prefix + "_daycycle_" + sh.name + ".png";
                renderer.resetTemporalHistory(); // a new time of day: no ghosting of the last shot
                if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, path,
                                 &water->surface, &env, &wcomp.system)) {
                    std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", path.c_str());
                    return 1;
                }
                std::fprintf(stderr, "worldgen_screenshot: wrote %s (tod %.1f, sun el %.2f, night %.2f)\n",
                             path.c_str(), wcomp.system.timeOfDay(), sd.y, wcomp.system.nightFactor());
            }
        }

        if (rainMode && vil && city) {
            scene::WeatherComponent& wcomp = scene.root().createChild("weather").attach<scene::WeatherComponent>();
            wcomp.system = weather::WeatherSystem(args.seed);
            wcomp.system.setDayOfYear(200);
            auto& fx = scene.root().effects;
            for (render::Effect e : {render::Effect::Sky, render::Effect::VolumetricFog, render::Effect::Bloom,
                                     render::Effect::Hbao, render::Effect::LensFlare, render::Effect::Wetness,
                                     render::Effect::Particles, render::Effect::Lightning, render::Effect::Ssr})
                fx.enable(e);
            fx.params.godRays = true;
            fx.params.godRaySamples = 48;
            fx.params.exposure = 1.f;
            fx.params.wetnessPuddle = 1.f;
            renderer.bloomThreshold = 1.4f;
            renderer.bloomStrength = 0.5f;
            renderer.volumetricSteps = 32;
            renderer.volumetricMaxDist = 220.f;
            renderer.wetnessNoiseScale = 4.5f;

            // surface classes for the rain response (render::WetSurface): give the shared
            // world material IDs distinct slots first
            std::function<void(scene::Node&)> remap = [&](scene::Node& n) {
                const std::string& nm = n.name();
                std::uint32_t id = 0;
                if (nm == "roads") id = 11;                          // landscape roads (cobble)
                else if (nm.rfind("grass_", 0) == 0) id = 12;        // instanced grass tufts
                if (id)
                    for (scene::MeshComponent* mc : n.findAll<scene::MeshComponent>())
                        for (scene::MeshEntry& e : mc->meshes) e.materialId = id;
                for (const auto& c : n.children()) remap(*c);
            };
            remap(scene.root());
            using render::WetSurface;
            renderer.setWetSurface(1, WetSurface::porous());      // terrain (green parts: vegetation by albedo)
            renderer.setWetSurface(2, WetSurface::sealed());      // city ground / plazas / pavements
            renderer.setWetSurface(3, WetSurface::sealed());      // city streets (cobble)
            renderer.setWetSurface(4, WetSurface::sealed());      // districts
            renderer.setWetSurface(5, WetSurface::sealed());      // walls (vertical: no film anyway)
            renderer.setWetSurface(6, {1.f, 0.25f, 0.f});         // roofs: glossy, water runs off
            renderer.setWetSurface(7, WetSurface::wood());
            renderer.setWetSurface(8, WetSurface::wood());        // details / doors
            renderer.setWetSurface(9, WetSurface::dry());         // glass
            renderer.setWetSurface(10, WetSurface::sealed());     // bridges
            renderer.setWetSurface(11, {1.f, 0.30f, 0.8f});       // cobble roads: film + puddles in the ruts
            renderer.setWetSurface(12, WetSurface::vegetation()); // grass
            renderer.setWetSurface(30, WetSurface::vegetation()); // trees
            renderer.setWetSurface(31, WetSurface::vegetation()); // bushes
            renderer.setWetSurface(32, {0.8f, 0.3f, 0.f});        // rocks / clutter: wet stone
            renderer.setWetSurface(33, WetSurface::sealed());     // road props

            scene::ParticleEmitterComponent& rainComp =
                scene.root().createChild("rain").attach<scene::ParticleEmitterComponent>();
            if (!rainComp.system.create(40000, weather::rainVolumeConfig(wcomp.system.params(), cam.position, 16.f))) {
                std::fprintf(stderr, "worldgen_screenshot: rain particle system create failed\n");
                return 1;
            }
            auto rainTick = [&](float dt) {
                const fuhgl::math::Vec3 c{cam.position.x, cam.position.y - 8.f, cam.position.z};
                rainComp.system.setEmitter(weather::rainVolumeConfig(wcomp.system.params(), c, 16.f));
                rainComp.system.update(dt);
            };
            std::function<void(float)> perFrame = rainTick;

            // optional emissive lightning bolt (shown in the storm shot's flash frame)
            fuhgl::render::Mesh boltMesh;
            scene::Node& boltNode = scene.root().createChild("bolt");
            scene::MeshEntry* boltEntry = nullptr;

            const fuhgl::math::Vec2 g = city->gates.empty() ? cityC : city->gates[0];
            fuhgl::math::Vec2 out{g.x - cityC.x, g.y - cityC.y};
            if (std::fabs(out.x) > std::fabs(out.y)) out = {out.x > 0.f ? 1.f : -1.f, 0.f};
            else out = {0.f, out.y > 0.f ? 1.f : -1.f};

            struct RainShot { const char* name; weather::WeatherType type; float tod; float rain; float wet; };
            const RainShot shots[] = {
                {"street", weather::WeatherType::Rain, 15.f, 0.8f, 1.f},        // city gate street in the rain
                {"village", weather::WeatherType::Rain, 13.f, 0.6f, 0.9f},      // village: road vs meadow
                {"storm", weather::WeatherType::Thunderstorm, 17.5f, 1.f, 1.f}, // cloud towers + lightning
                {"after", weather::WeatherType::PartlyCloudy, 18.8f, 0.f, 0.9f},// sun after the rain
            };
            for (const RainShot& sh : shots) {
                if (!args.only.empty() && args.only != sh.name) continue;
                weather::WeatherParams wp = weather::presetFor(sh.type);
                wp.rainIntensity = sh.rain;
                wp.wetness = sh.wet;
                if (sh.type == weather::WeatherType::PartlyCloudy) { wp.cloudCoverage = 0.45f; wp.sunVisibility = 1.f; }
                if (sh.type == weather::WeatherType::Thunderstorm) wp.cloudCoverage = 0.82f; // towers, not a flat deck
                wcomp.system = weather::WeatherSystem(args.seed);
                wcomp.system.setDayOfYear(200);
                wcomp.system.setParams(wp);
                wcomp.system.setTimeOfDay(sh.tod);
                const std::string nm = sh.name;
                if (nm == "street" || nm == "after") {
                    // inside the gate, eye level, looking down the straight gate street
                    // (after the rain: turned toward the low sun if it shines down the street)
                    const float cx = g.x - out.x * 8.f, cz = g.y - out.y * 8.f;
                    cam.position = {cx, city->origin.y + 1.7f, cz};
                    fuhgl::math::Vec2 look{-out.x, -out.y};
                    if (nm == "after") {
                        const fuhgl::math::Vec3 sd = wcomp.system.sunDirection();
                        const fuhgl::math::Vec2 s2{sd.x, sd.z};
                        // look along the street axis that faces the sun more
                        if (s2.x * look.x + s2.y * look.y < 0.f) look = {-look.x, -look.y};
                    }
                    aimAt(cam, {cx + look.x * 40.f, city->origin.y + 1.1f, cz + look.y * 40.f});
                } else if (nm == "village") {
                    const fuhgl::math::Vec2 toC{cityC.x - vilC.x, cityC.y - vilC.y};
                    const float tl = std::max(1.f, std::hypot(toC.x, toC.y));
                    const float r = vil->radius * 0.9f;
                    const float camX = vilC.x + toC.x / tl * r, camZ = vilC.y + toC.y / tl * r;
                    cam.position = {camX, groundY(camX, camZ) + 4.f, camZ};
                    aimAt(cam, {vilC.x, world.heightAt(vilC.x, vilC.y) + 1.f, vilC.y});
                } else { // storm: from the village edge toward the city, sky in the upper half
                    const fuhgl::math::Vec2 toC{cityC.x - vilC.x, cityC.y - vilC.y};
                    const float tl = std::max(1.f, std::hypot(toC.x, toC.y));
                    const float camX = vilC.x - toC.x / tl * 10.f, camZ = vilC.y - toC.y / tl * 10.f;
                    cam.position = {camX, groundY(camX, camZ) + 12.f, camZ};
                    aimAt(cam, {cityC.x, city->origin.y + 60.f, cityC.y});
                }
                // the storm: time the seeded strike so it lands in the last rendered frame
                if (boltEntry) boltEntry->emissive = {0.f, 0.f, 0.f};
                if (nm == "storm") {
                    weather::WeatherSystem probe = wcomp.system;
                    int k = 0;
                    while (k < 20000 && !(k >= args.frames && probe.lightningFlash() > 0.45f && probe.lightningFlash() < 0.7f)) { probe.update(1.f / 60.f); ++k; }
                    for (int i = 0; i < k - args.frames + 1; ++i) wcomp.system.update(1.f / 60.f);
                    const fuhgl::math::Vec3 fwd = fuhgl::math::normalize(fuhgl::math::Vec3{cityC.x - cam.position.x, 0.f, cityC.y - cam.position.z});
                    // a 30 m bolt scaled x4 (thicker channel) -> ~120 m from the rain clouds down to
                    // the hills, close enough to show through the storm haze
                    boltMesh.setMeshData(weather::makeLightningBolt(args.seed * 7u + 3u, {0.08f, -1.f, 0.05f}, 30.f));
                    const fuhgl::math::Vec3 side{-fwd.z, 0.f, fwd.x};
                    boltNode.translation = cam.position + fwd * 150.f - side * 45.f + fuhgl::math::Vec3{0.f, 95.f, 0.f};
                    boltNode.scale = {4.f, 4.f, 4.f};
                    if (!boltEntry) {
                        boltEntry = &boltNode.attach<scene::MeshComponent>().addMesh(&boltMesh);
                        boltEntry->castShadow = false;
                        boltEntry->materialId = 0;
                    }
                    boltEntry->emissive = {14.f, 16.f, 22.f};
                }
                // fill the rain volume before the first frame
                for (int i = 0; i < 90; ++i) rainTick(1.f / 30.f);
                renderer.resetTemporalHistory();
                const std::string path = args.prefix + "_rain_" + nm + ".png";
                if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, path, &water->surface,
                                 &env, &wcomp.system, 1.f, 0.f, perFrame)) {
                    std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", path.c_str());
                    return 1;
                }
                std::fprintf(stderr, "worldgen_screenshot: wrote %s (rain %.2f wet %.2f flash %.2f)\n", path.c_str(),
                             wcomp.system.params().rainIntensity, wcomp.system.params().wetness,
                             wcomp.system.lightningFlash());
            }
        }

        if (!dayCycle && !rainMode) {
        // 1. world map: the whole world from high above (oblique), everything in one frame
        cam.position = {0.f, p.worldSize * 0.62f, p.worldSize * 0.62f};
        aimAt(cam, {0.f, world.waterLevelWorld, -p.worldSize * 0.04f});
        if (!shoot("_world_map.png")) return 1;

        // 2. panorama: the city in front, the road to the nearest village across the middle
        //    ground — camera on the perpendicular of the city-village axis
        {
            const fuhgl::math::Vec2 d{vilC.x - cityC.x, vilC.y - cityC.y};
            const float dl = std::max(1.f, std::hypot(d.x, d.y));
            const fuhgl::math::Vec2 dn{d.x / dl, d.y / dl};
            fuhgl::math::Vec2 perp{-dn.y, dn.x};
            // look from the side that faces the world center (more terrain behind the subject)
            const fuhgl::math::Vec2 mid{(cityC.x + vilC.x) * 0.5f, (cityC.y + vilC.y) * 0.5f};
            if (perp.x * mid.x + perp.y * mid.y > 0.f) perp = {-perp.x, -perp.y};
            const float back = std::max(90.f, dl * 0.7f);
            const float camX = mid.x + perp.x * back, camZ = mid.y + perp.y * back;
            cam.position = {camX, groundY(camX, camZ) + 48.f, camZ};
            aimAt(cam, {mid.x, world.waterLevelWorld + 4.f, mid.y});
            if (!shoot("_panorama.png")) return 1;
        }

        // 3. city gate: on the landscape road a little outside the gate, looking into the
        //    gate street (the G38 road hands over to the WFC street grid)
        if (city && !city->gates.empty()) {
            const fuhgl::math::Vec2 g = city->gates[0];
            fuhgl::math::Vec2 out{g.x - cityC.x, g.y - cityC.y};
            // the gate direction is axis aligned: snap to the dominant axis
            if (std::fabs(out.x) > std::fabs(out.y)) out = {out.x > 0.f ? 1.f : -1.f, 0.f};
            else out = {0.f, out.y > 0.f ? 1.f : -1.f};
            const fuhgl::math::Vec2 side{-out.y, out.x};
            const float camX = g.x + out.x * 22.f + side.x * 7.f, camZ = g.y + out.y * 22.f + side.y * 7.f;
            cam.position = {camX, groundY(camX, camZ) + 7.f, camZ};
            aimAt(cam, {g.x - out.x * 14.f, city->origin.y + 2.5f, g.y - out.y * 14.f});
            if (!shoot("_world_gate.png")) return 1;
        }

        // 3b. era landmark (church / temple) of the first city, seen from the street in front
        for (const procedural::PlacedCity& c : world.cities) {
            if (c.landmarks.empty()) continue;
            // the era's main civic building (church / temple / school: first in the era list)
            const procedural::CivicKind mainKind = procedural::eraCivicBuildings(p.era).front();
            const procedural::PlacedMesh* lmp = &c.landmarks.front();
            for (const auto& l : c.landmarks)
                if (l.roofType == static_cast<int>(mainKind)) lmp = &l;
            const procedural::PlacedMesh& lm = *lmp;
            const fuhgl::math::Vec3 lp = c.origin + lm.position;
            const float fx = std::sin(lm.rotY), fz = std::cos(lm.rotY); // facing direction (local +z)
            // above the roofs of the dense city, in front of the portal / pronaos
            // of 8 directions around the building, the one whose camera spot is farthest from
            // any (possibly tall) house — high-rise centres would otherwise block the view
            float bestClear = -1.f, camX = lp.x + fx * 24.f, camZ = lp.z + fz * 24.f;
            for (int k = 0; k < 8; ++k) {
                const float a = std::atan2(fx, fz) + static_cast<float>(k) * 0.785398f;
                const float cx2 = lp.x + std::sin(a) * 24.f, cz2 = lp.z + std::cos(a) * 24.f;
                float clear = 1e9f;
                for (const auto& b : c.buildings)
                    clear = std::min(clear, std::hypot(c.origin.x + b.position.x - cx2, c.origin.z + b.position.z - cz2));
                if (clear > bestClear + 0.5f) { bestClear = clear; camX = cx2; camZ = cz2; }
            }
            cam.position = {camX, c.origin.y + 26.f, camZ};
            aimAt(cam, {lp.x, c.origin.y + 6.f, lp.z});
            if (!shoot("_world_landmark.png")) return 1;
            break;
        }

        // 3c. the castle on its hill (Burg / fort / Schloss), seen from below at a distance
        for (const auto& lm : world.landmarks) {
            if (lm.roofType != static_cast<int>(procedural::CivicKind::Castle)) continue;
            const float fx = std::sin(lm.rotY), fz = std::cos(lm.rotY);
            const float camX = lm.position.x + fx * 46.f + fz * 18.f, camZ = lm.position.z + fz * 46.f - fx * 18.f;
            cam.position = {camX, std::max(groundY(camX, camZ), world.waterLevelWorld) + 14.f, camZ};
            aimAt(cam, {lm.position.x, lm.position.y + 7.f, lm.position.z});
            if (!shoot("_world_castle.png")) return 1;
            break;
        }

        // 4. village: road-facing houses on their pads along the village road
        if (vil) {
            const fuhgl::math::Vec2 toC{cityC.x - vilC.x, cityC.y - vilC.y};
            const float tl = std::max(1.f, std::hypot(toC.x, toC.y));
            const float r = vil->radius * 1.35f;
            const float camX = vilC.x + toC.x / tl * r, camZ = vilC.y + toC.y / tl * r;
            cam.position = {camX, groundY(camX, camZ) + 20.f, camZ};
            aimAt(cam, {vilC.x, world.heightAt(vilC.x, vilC.y) + 1.f, vilC.y});
            if (!shoot("_world_village.png")) return 1;
        }

        // 5. meadow at eye level: G37 grass tufts + shrubs + trees at the village edge, looking
        //    across the grassland towards the houses
        if (vil) {
            const fuhgl::math::Vec2 toC{cityC.x - vilC.x, cityC.y - vilC.y};
            const float tl = std::max(1.f, std::hypot(toC.x, toC.y));
            fuhgl::math::Vec2 dir{toC.x / tl, toC.y / tl};
            // walk out from the village until the ground is grassland (no road, no water)
            // stand point: ring search around the village, scored by the grass weight of the
            // splatmap, clear of houses / roads / water, about level with the village
            (void)dir;
            const int gg = world.gridW;
            auto grassAt = [&](float x, float z) {
                const float u = std::min(1.f, std::max(0.f, x / world.sizeX + 0.5f)) * (gg - 1);
                const float v = std::min(1.f, std::max(0.f, z / world.sizeZ + 0.5f)) * (gg - 1);
                return world.splatmap[(static_cast<std::size_t>(u) + gg * static_cast<std::size_t>(v)) * 4] / 255.f;
            };
            const float vy = world.heightAt(vilC.x, vilC.y);
            float camX = vilC.x, camZ = vilC.y, bestScore = -1e9f;
            for (int k = 0; k < 48; ++k) {
                const float a = k * 2.f * fuhgl::math::kPi / 48.f;
                for (float r = vil->radius * 0.6f; r < vil->radius + 30.f; r += 3.f) {
                    const float x = vilC.x + std::cos(a) * r, z = vilC.y + std::sin(a) * r;
                    const float y = world.heightAt(x, z);
                    if (y < world.waterLevelWorld + 1.f || world.roadDistanceAt(x, z) < 5.f) continue;
                    float nearHouse = 1e9f;
                    for (const auto& bd : world.buildings)
                        nearHouse = std::min(nearHouse, std::hypot(bd.position.x - x, bd.position.z - z));
                    if (nearHouse < 9.f) continue;
                    // lush grass around the stand point, roughly level with the village
                    float g = 0.f;
                    for (int q = 0; q < 8; ++q)
                        g += grassAt(x + std::cos(q * 0.785f) * 4.f, z + std::sin(q * 0.785f) * 4.f);
                    const float score = g - std::fabs(y - vy) * 0.25f - nearHouse * 0.02f;
                    if (score > bestScore) { bestScore = score; camX = x; camZ = z; }
                }
            }
            // look at the village across the meadow when it is in view (level), else downhill
            fuhgl::math::Vec2 look{vilC.x - camX, vilC.y - camZ};
            if (world.heightAt(camX, camZ) > vy + 2.5f) {
                const float e = 2.f;
                look = {-(world.heightAt(camX + e, camZ) - world.heightAt(camX - e, camZ)),
                        -(world.heightAt(camX, camZ + e) - world.heightAt(camX, camZ - e))};
            }
            const float ln = std::max(1e-3f, std::hypot(look.x, look.y));
            look = {look.x / ln, look.y / ln};
            cam.position = {camX, groundY(camX, camZ) + 1.6f, camZ};
            aimAt(cam, {camX + look.x * 30.f, groundY(camX + look.x * 30.f, camZ + look.y * 30.f) + 1.2f, camZ + look.y * 30.f});
            // G39c: butterflies + pollen over this meadow, in front of the lens
            {
                const float mx = camX + look.x * 6.f, mz = camZ + look.y * 6.f;
                procedural::LifeZone bz;
                bz.kind = procedural::LifeZone::Kind::InsectSwarm;
                bz.center = {mx, world.heightAt(mx, mz) + 1.5f, mz};
                bz.radius = 6.f;
                bz.count = 40;
                procedural::LifeZone pz;
                pz.kind = procedural::LifeZone::Kind::AmbientParticles;
                pz.center = {mx, world.heightAt(mx, mz), mz};
                pz.radius = 14.f;
                pz.count = 60;
                pz.ambientKind = static_cast<int>(procedural::AmbientKind::Pollen);
                worldZones.push_back(bz);
                worldZones.push_back(pz);
                life.rebuild(world, &worldZones);
            }
            if (!shoot("_world_meadow.png")) return 1;
        }

        } // !dayCycle
    }

    // --- houses: HouseGenerator showcase — one house per climate/material context on a lawn:
    //     temperate brick, painted plaster town house, alpine stone, cold log cabin (Blockbau),
    //     tropical pile dwelling with thatch ("paradise": timber, never stone), desert adobe.
    //     Metric facade/roof UVs + one POM texture set per material.
    if (doHouses) {
        struct Site { const char* name; procedural::BuildingContext ctx; procedural::HouseStyle style; float w, d; int floors; };
        auto ctxOf = [](float temp, float hum, int biome, float water, float wealth, float density,
                        procedural::LocalMaterial mat = procedural::LocalMaterial::Auto) {
            procedural::BuildingContext c;
            c.localMaterial = mat;
            c.temperature = temp; c.humidity = hum; c.precipitation = hum * 0.9f; c.biome = biome;
            c.waterProximity = water; c.wealth = wealth; c.density = density;
            return c;
        };
        const Site sites[] = {
            {"brick", ctxOf(0.5f, 0.45f, 3, 0.f, 0.55f, 0.3f, procedural::LocalMaterial::Brick), procedural::HouseStyle::Village, 7.f, 6.f, 2},
            {"plaster", ctxOf(0.55f, 0.4f, -1, 0.f, 0.75f, 0.5f), procedural::HouseStyle::Town, 7.f, 6.5f, 3},
            {"stone", ctxOf(0.25f, 0.45f, 8, 0.f, 0.5f, 0.3f, procedural::LocalMaterial::Stone), procedural::HouseStyle::Village, 7.f, 6.f, 2},
            {"logcabin", ctxOf(0.3f, 0.55f, 6, 0.f, 0.45f, 0.2f, procedural::LocalMaterial::Wood), procedural::HouseStyle::Village, 6.5f, 5.5f, 1},
            {"tropical", ctxOf(0.85f, 0.8f, 5, 0.8f, 0.5f, 0.2f, procedural::LocalMaterial::Wood), procedural::HouseStyle::Village, 6.5f, 5.5f, 1},
            {"adobe", ctxOf(0.9f, 0.12f, 2, 0.f, 0.5f, 0.3f, procedural::LocalMaterial::Adobe), procedural::HouseStyle::Village, 7.f, 6.f, 2},
        };
        scene::Scene scene;
        MeshArena arena;
        addMeshNode(scene, arena, "lawn",
                    [] { auto md = fuhgl::render::shapes::boxData({60.f, 0.05f, 30.f}, {0.30f, 0.45f, 0.20f}); return md; }(),
                    {1.f, 1.f, 1.f}, 1.f, 2, false);
        procedural::HouseGenerator gen;
        const int n = static_cast<int>(sizeof(sites) / sizeof(sites[0]));
        fuhgl::math::Vec3 brickFront{0.f, 0.f, 0.f};
        for (int i = 0; i < n; ++i) {
            const unsigned hs = args.seed * 31u + static_cast<unsigned>(i) * 977u;
            auto hp = procedural::HouseGenerator::randomParams(sites[i].style, 9.f, hs, sites[i].ctx);
            hp.seed = hs;
            hp.width = sites[i].w;
            hp.depth = sites[i].d;
            hp.floors = sites[i].floors;
            if (sites[i].ctx.biome < 0) hp.facade = procedural::FacadeMaterial::Plaster; // no site hint: explicit
            const procedural::HouseMesh hm = gen.generate(hp);
            std::fprintf(stderr,
                         "worldgen_screenshot: house %-9s facade %d roof %d (type %d) rooms %d windows %d doors %d "
                         "furniture %d stilts %d logs %d\n",
                         sites[i].name, static_cast<int>(hm.spec.facade), static_cast<int>(hm.spec.roofMaterial),
                         static_cast<int>(hm.spec.roofType), hm.spec.roomCount, hm.spec.windowCount,
                         hm.spec.doorCount, hm.spec.furniture, hm.spec.onStilts ? 1 : 0, hm.spec.logCorners ? 1 : 0);
            scene::Node& node = scene.root().createChild(std::string("house_") + sites[i].name);
            const float x = (i - (n - 1) * 0.5f) * 11.f;
            node.translation = {x, 0.05f, 0.f};
            if (i == 0) brickFront = {x, 2.f, sites[i].d * 0.5f};
            attachHouseParts(node.attach<scene::MeshComponent>(), arena, houseTex, hm.walls, hm.glass, hm.details,
                             hm.interior, hm.doors, hm.roof, static_cast<int>(hm.spec.facade),
                             static_cast<int>(hm.spec.roofMaterial));
        }
        addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{0.45f, 0.6f, 0.65f}));
        scene.root().effects.enable(render::Effect::Ssr);
        enableWeathering(scene, 0.05f, 0.5f, {0.36f, 0.29f, 0.21f}, 0.f);
        auto shoot = [&](const std::string& suffix) {
            const std::string path = args.prefix + suffix;
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, path, nullptr, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", path.c_str());
                return false;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", path.c_str());
            return true;
        };
        cam.position = {0.f, 13.f, 30.f};
        aimAt(cam, {0.f, 3.f, 0.f});
        if (!shoot("_houses.png")) return 1;
        // grazing close-up of the brick facade: POM relief (bricks stand out, mortar recessed)
        cam.position = {brickFront.x + 4.5f, 1.7f, brickFront.z + 3.2f};
        aimAt(cam, {brickFront.x - 1.f, 2.2f, brickFront.z});
        if (!shoot("_house_facade.png")) return 1;
        // the tropical pile dwelling + log cabin
        cam.position = {(3 - (n - 1) * 0.5f) * 11.f + 5.5f, 4.5f, 14.f};
        aimAt(cam, {(3 - (n - 1) * 0.5f) * 11.f + 5.5f, 2.6f, 0.f});
        if (!shoot("_house_timber.png")) return 1;
    }

    // --- city: generateWorld(City) -> WFC layout, roads, district plates, houses, parks ---
    if (doCity) {
        procedural::WorldGenParams p;
        p.era = args.era;
        p.mode = procedural::WorldGenParams::Mode::City;
        p.seed = args.seed;
        p.houseStyle = args.style == "village" ? procedural::HouseStyle::Village
                     : args.style == "highrise" ? procedural::HouseStyle::Highrise
                                                 : procedural::HouseStyle::Town;
        p.cityGrid = 12;
        p.cellSize = 8.f;
        p.buildingHeight = 8.f;
        p.blocksPerDistrict = 28;
        p.roadSurface = surfaceFromName(args.surface); // Asphalt/Cobble/Paving/Dirt
        p.wetRoads = args.wet; // wet streets: rendered dark + reflective
        const procedural::GeneratedWorld world = procedural::generateWorld(p);
        std::fprintf(stderr, "worldgen_screenshot: city seed %u: %dx%d cells, %zu houses, %zu park bushes\n",
                     args.seed, world.cityW, world.cityH, world.buildings.size(), world.bushes.size());

        scene::Scene scene;
        MeshArena arena;
        addMeshNode(scene, arena, "ground", world.cityGround, {1.f, 1.f, 1.f}, 1.f, 2, false);
        addMeshNode(scene, arena, "pavements", world.pavements, {1.f, 1.f, 1.f}, 1.f, 2, false);
        if (world.districts.vertexCount() > 0)
            addMeshNode(scene, arena, "districts", world.districts, {1.f, 1.f, 1.f}, 1.f, 4, false);
        // streets: the selected surface texture (cobble/paving with POM), wet = reflective
        const RoadTexSet roadTex = makeRoadTexSet(world.roadSurface, 256);
        {
            scene::Node& rn = scene.root().createChild("roads");
            scene::MeshEntry& re =
                rn.attach<scene::MeshComponent>().addMesh(arena.add(world.roads));
            setupRoadEntry(re, roadTex.albedo, roadTex.height, roadTex.normal, roadTex.pom,
                           world.wetRoads);
        }

        fuhgl::math::Vec3 streetSpot{0.f, 0.f, 0.f};
        bool haveStreet = false;
        for (int z = 0; z < world.cityH && !haveStreet; ++z)
            for (int x = 0; x < world.cityW && !haveStreet; ++x) {
                const auto& c = world.cells[static_cast<std::size_t>(x) + world.cityW * z];
                if (c.tile >= 0 && world.tiles[c.tile].name != "block" && world.tiles[c.tile].name != "plaza") {
                    streetSpot = {(x - (world.cityW - 1) * 0.5f) * world.cityCellSize, 0.f,
                                  (z - (world.cityH - 1) * 0.5f) * world.cityCellSize};
                    haveStreet = true;
                }
            }

        // houses: walls entry with the per-facade POM material (Backstein/Rauhputz/Stein from
        // PlacedMesh::facade), glass entry (reflective), roof entry with shingle texture
        for (std::size_t i = 0; i < world.buildings.size(); ++i) {
            const auto& b = world.buildings[i];
            scene::Node& n = scene.root().createChild("house" + std::to_string(i));
            n.translation = b.position;
            n.rotation = fuhgl::math::fromAxisAngle(b.rotY, {0.f, 1.f, 0.f});
            n.scale = {b.scale, b.scale, b.scale};
            scene::MeshComponent& mc = n.attach<scene::MeshComponent>();
            attachHouseParts(mc, arena, houseTex, b.mesh, b.glassMesh, b.detailMesh, b.interiorMesh, b.doorMesh, b.roofMesh, b.facade, b.roofMaterial);
        }
        // park bushes
        for (std::size_t i = 0; i < world.bushes.size(); ++i) {
            const auto& b = world.bushes[i];
            scene::Node& n = scene.root().createChild("parkbush" + std::to_string(i));
            n.translation = b.position;
            n.rotation = fuhgl::math::fromAxisAngle(b.rotY, {0.f, 1.f, 0.f});
            n.scale = {b.scale, b.scale, b.scale};
            scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(arena.add(b.mesh));
            e.albedo = {0.8f, 1.f, 0.8f};
            e.roughness = 0.9f;
            e.castShadow = true;
            e.materialId = 7;
        }
        addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{-0.4f, 0.65f, 0.5f}));
        scene.root().effects.enable(render::Effect::Ssr); // screen-space reflections (wet roads, glass)
        enableWeathering(scene, 0.05f, 0.55f, {0.36f, 0.29f, 0.21f}, 0.f); // houses sit on the y=0 plate

        // oblique overview of the whole WFC layout
        cam.position = {0.f, 80.f, 100.f};
        aimAt(cam, {0.f, 0.f, 0.f});
        const std::string ovPath = args.prefix + "_city.png";
        if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, ovPath, nullptr, &env)) {
            std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", ovPath.c_str());
            return 1;
        }
        std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", ovPath.c_str());

        // street-level view from the first street cell toward the city center
        cam.position = {streetSpot.x, 2.4f, streetSpot.z + world.cityCellSize * 2.2f};
        aimAt(cam, {streetSpot.x * 0.3f, 2.2f, streetSpot.z * 0.3f});
        const std::string stPath = args.prefix + "_city_street.png";
        if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, stPath, nullptr, &env)) {
            std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", stPath.c_str());
            return 1;
        }
        std::fprintf(stderr, "worldgen_screenshot: wrote %s (GL %d.%d %s)\n", stPath.c_str(),
                     fuhgl::gl::version().major, fuhgl::gl::version().minor,
                     fuhgl::gl::queryDeviceInfo().renderer.c_str());
    }

    // --- pipeline city: generateCityWorld (terrain+zones -> road graph -> lots -> houses) ---
    if (doPipeline) {
        procedural::CityGenParams p;
        p.seed = args.seed;
        p.worldSize = 240.f;
        p.cityRadius = 95.f;
        p.roadGrid = 9;
        p.roadSurface = surfaceFromName(args.surface);
        p.wetRoads = args.wet;
        p.houseClutter = 0.35f; // thousands of houses: keep the prop density moderate
        const procedural::CityWorld world = procedural::generateCityWorld(p);
        std::fprintf(stderr,
                     "worldgen_screenshot: pipeline seed %u: %zu road nodes, %zu edges, %zu lots, %zu houses\n",
                     args.seed, world.roads.nodes.size(), world.roads.edges.size(), world.lots.size(),
                     world.houses.size());

        scene::Scene scene;
        MeshArena arena;
        // terrain from the pipeline heightmap as a static grid mesh (LodMesh LOD is flaky
        // under headless llvmpipe for this shot; production scenes use TerrainComponent)
        scene::Node& tn = scene.root().createChild("terrain");
        fuhgl::render::Mesh terrainMesh;
        terrainMesh.setMeshData(terrainMeshData(world));
        {
            scene::MeshEntry& te = tn.attach<scene::MeshComponent>().addMesh(&terrainMesh);
            te.albedo = {0.20f, 0.28f, 0.14f}; // grass green: roads/houses stay readable on it
            te.roughness = 1.f;
            te.castShadow = true;
            te.materialId = 1;
        }
        scene.root().effects.enable(render::Effect::Water);
        // lake around the plateau — placed a bit below the nominal level with small waves so
        // wave crests can never reach the plateau (water over the city would look broken)
        scene::Node& wn = scene.root().createChild("lake");
        wn.translation = {0.f, world.waterLevelWorld - 0.5f, 0.f};
        scene::WaterComponent& wc = wn.attach<scene::WaterComponent>();
        if (!wc.surface.create(160, p.worldSize * 1.1f)) {
            std::fprintf(stderr, "worldgen_screenshot: water create failed\n");
            return 1;
        }
        wc.surface.waves = {
            {{1.f, 0.15f}, 0.16f, 16.f, 2.0f, 0.65f},
            {{0.7f, 0.7f}, 0.10f, 8.f, 1.4f, 0.55f},
        };
        wc.surface.reflectionStrength = 0.8f;
        wc.surface.foamStrength = 1.f;
        wc.surface.deepColor = {0.004f, 0.05f, 0.11f};
        wc.surface.shallowColor = {0.06f, 0.30f, 0.38f};

        addMeshNode(scene, arena, "sidewalks", world.sidewalkMesh, {1.f, 1.f, 1.f}, 1.f, 2, false);
        addMeshNode(scene, arena, "lots", world.lotMesh, {1.f, 1.f, 1.f}, 1.f, 4, false);
        const RoadTexSet roadTex = makeRoadTexSet(world.roadSurface, 256);
        {
            scene::Node& rn = scene.root().createChild("roads");
            scene::MeshEntry& re =
                rn.attach<scene::MeshComponent>().addMesh(arena.add(world.roadMesh));
            setupRoadEntry(re, roadTex.albedo, roadTex.height, roadTex.normal, roadTex.pom,
                           world.wetRoads);
        }
        // houses: bake every house's transform into merged static meshes — walls split per
        // facade material (Backstein/Rauhputz/Stein POM), plus details, roofs and the
        // reflective glass — one draw item each instead of ~4 per house (~6500 houses here);
        // merging static geometry is the recommended app-side performance pattern and keeps
        // the headless render deterministic
        fuhgl::render::MeshData wallsAll[6], detAll, roofAll[6], glassAll;
        auto appendT = [](fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src,
                          const fuhgl::math::Mat4& m) {
            const fuhgl::math::Mat3 m3(m);
            const std::uint32_t base = static_cast<std::uint32_t>(dst.vertexCount());
            for (std::size_t i = 0; i < src.vertexCount(); ++i) {
                const float* v = &src.vertices[i * 11];
                const fuhgl::math::Vec4 p = m * fuhgl::math::Vec4{v[0], v[1], v[2], 1.f};
                const fuhgl::math::Vec3 n =
                    fuhgl::math::normalize(m3 * fuhgl::math::Vec3{v[3], v[4], v[5]});
                dst.vertices.push_back(p.x);
                dst.vertices.push_back(p.y);
                dst.vertices.push_back(p.z);
                dst.vertices.push_back(n.x);
                dst.vertices.push_back(n.y);
                dst.vertices.push_back(n.z);
                for (int k = 6; k < 11; ++k) dst.vertices.push_back(v[k]);
            }
            for (const std::uint32_t idx : src.indices) dst.indices.push_back(base + idx);
        };
        for (const auto& b : world.houses) {
            const fuhgl::math::Mat4 m = fuhgl::math::translate(b.position) *
                                        fuhgl::math::rotateY(b.rotY) *
                                        fuhgl::math::scale({b.scale, b.scale, b.scale});
            const int fi = std::min(5, std::max(0, b.facade));
            const int ri = std::min(5, std::max(0, b.roofMaterial));
            appendT(wallsAll[fi], b.mesh, m);
            if (b.glassMesh.vertexCount() > 0) appendT(glassAll, b.glassMesh, m);
            if (b.detailMesh.vertexCount() > 0) appendT(detAll, b.detailMesh, m);
            if (b.roofMesh.vertexCount() > 0) appendT(roofAll[ri], b.roofMesh, m);
        }
        for (int fi = 0; fi < 6; ++fi) {
            if (wallsAll[fi].vertexCount() == 0) continue;
            scene::Node& n = scene.root().createChild("houseWalls" + std::to_string(fi));
            setupTexturedEntry(n.attach<scene::MeshComponent>().addMesh(arena.add(wallsAll[fi])),
                               houseTex.facade[fi], 5);
        }
        if (glassAll.vertexCount() > 0) {
            scene::Node& n = scene.root().createChild("houseGlass");
            scene::MeshEntry& gl = n.attach<scene::MeshComponent>().addMesh(arena.add(glassAll));
            setupGlassEntry(gl);
        }
        if (detAll.vertexCount() > 0) {
            scene::Node& n = scene.root().createChild("houseDetails");
            scene::MeshEntry& det = n.attach<scene::MeshComponent>().addMesh(arena.add(detAll));
            det.albedo = {1.4f, 1.4f, 1.4f};
            det.roughness = 0.4f;
            det.materialId = 8;
        }
        for (int ri = 0; ri < 6; ++ri) {
            if (roofAll[ri].vertexCount() == 0) continue;
            scene::Node& n = scene.root().createChild("houseRoofs" + std::to_string(ri));
            setupTexturedEntry(n.attach<scene::MeshComponent>().addMesh(arena.add(roofAll[ri])),
                               houseTex.roof[ri], 6);
        }
        addSunAndSky(scene, cam, fuhgl::math::normalize(fuhgl::math::Vec3{-0.3f, 0.55f, 0.6f}));
        scene.root().effects.enable(render::Effect::Ssr); // reflections on wet roads / glass
        enableWeathering(scene, world.waterLevelWorld * 1.05f, 0.55f, {0.36f, 0.29f, 0.21f},
                        world.waterLevelWorld); // city plateau

        // overview steeply down onto the plateau, same camera as the (stable) WFC city
        // overview: road grid + houses fill the lower frame, sky above
        cam.position = {0.f, 80.f, 100.f};
        aimAt(cam, {0.f, 0.f, 0.f});
        const std::string ovPath = args.prefix + "_pipeline.png";
        // overview without the water pass (the lake around the plateau is flaky under
        // headless llvmpipe and can wash out the whole frame); street shot keeps water
        if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, ovPath,
                         nullptr, &env)) {
            std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", ovPath.c_str());
            return 1;
        }
        std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", ovPath.c_str());

        // street-level view from the road node nearest the city center, looking toward
        // the center; camera height follows the terrain so it is never underground
        if (!world.roads.nodes.empty()) {
            int best = 0;
            float bestD = 1e18f;
            for (int i = 0; i < static_cast<int>(world.roads.nodes.size()); ++i) {
                const float d = world.roads.nodes[i].x * world.roads.nodes[i].x +
                                world.roads.nodes[i].y * world.roads.nodes[i].y;
                if (d < bestD) {
                    bestD = d;
                    best = i;
                }
            }
            const auto& nd = world.roads.nodes[best];
            // stand ON the street: walk back along the longest edge leaving this node (the
            // old fixed +9 m z offset put the camera inside a house wall) and look down it
            fuhgl::math::Vec2 far = {nd.x, nd.y + 9.f};
            float farD = 0.f;
            for (const auto& e : world.roads.edges) {
                const int o = e.first == best ? e.second : (e.second == best ? e.first : -1);
                if (o < 0) continue;
                const auto& on = world.roads.nodes[static_cast<std::size_t>(o)];
                const float d = std::hypot(on.x - nd.x, on.y - nd.y);
                if (d > farD) { farD = d; far = on; }
            }
            const float dl = std::max(1e-3f, std::hypot(far.x - nd.x, far.y - nd.y));
            const float back = std::min(14.f, dl * 0.6f);
            const float cx = nd.x + (far.x - nd.x) / dl * back, cz = nd.y + (far.y - nd.y) / dl * back;
            cam.position = {cx, world.heightAt(cx, cz) + 2.2f, cz};
            aimAt(cam, {nd.x - (far.x - nd.x) / dl * 20.f, world.heightAt(nd.x, nd.y) + 3.f,
                        nd.y - (far.y - nd.y) / dl * 20.f});
            const std::string stPath = args.prefix + "_pipeline_street.png";
            if (!renderToPng(scene, cam, renderer, args.frames, args.width, args.height, stPath, &wc.surface, &env)) {
                std::fprintf(stderr, "worldgen_screenshot: failed to write %s\n", stPath.c_str());
                return 1;
            }
            std::fprintf(stderr, "worldgen_screenshot: wrote %s\n", stPath.c_str());
        }
    }
    return 0;
}
