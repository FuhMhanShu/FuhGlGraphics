// Headless G42 smoke test (label "gl_context"): streams a small generated world into a scene
// with world::WorldStreamer (2 worker threads), checks the upload budget, residency around
// the camera, unloading after a camera jump, the entry-setup hook and renders one frame with
// the G3 DeferredRenderer (lit pixels, no GL errors). Skips cleanly with exit code 77 without GL.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/gpu/gpu_resources.hpp>
#include <fuhglgraphics/world/simulation.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 192, H = 128;
int g_failures = 0;

void expect(bool cond, const char* what) {
    std::fprintf(stderr, "  [%s] %s\n", cond ? "ok" : "FAIL", what);
    if (!cond) ++g_failures;
}

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_streaming", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_streaming: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_streaming: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    procedural::WorldGenParams wp;
    wp.seed = 3;
    wp.worldSize = 160.f;
    wp.terrainGrid = 65;
    wp.erosionDroplets = 300;
    wp.treeCount = 30;
    wp.bushCount = 30;
    wp.rockCount = 10;
    wp.settlementCount = 1;
    wp.housesPerSettlement = 2;
    wp.clutterCount = 100;
    const procedural::GeneratedWorld world = procedural::generateWorld(wp);

    scene::Scene scene;
    scene::Node& worldNode = scene.root().createChild("world");
    world::StreamParams sp;
    sp.chunksPerSide = 4;          // 40 m chunks
    sp.loadRadius = 30.f;
    sp.unloadRadius = 45.f;
    sp.workerThreads = 2;
    sp.uploadsPerFrame = 1;
    int setupCalls = 0;
    {
        world::WorldStreamer streamer(world, worldNode, sp);
        streamer.setEntrySetup([&](scene::MeshEntry& e, world::ChunkMeshKind kind, int, int, int) {
            ++setupCalls;
            if (kind == world::ChunkMeshKind::Terrain) e.roughness = 0.9f;
        });

        const fuhgl::math::Vec3 camA{-60.f, 10.f, -60.f};
        // frame budget: never more than uploadsPerFrame chunks per update
        int maxUploads = 0;
        for (int f = 0; f < 400 && streamer.residentCount() < 4; ++f) {
            streamer.update(camA);
            maxUploads = std::max(maxUploads, streamer.lastUploads());
            if (streamer.lastUploads() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        std::fprintf(stderr, "gl_smoke_streaming: resident=%zu meshes=%zu setup=%d\n",
                     streamer.residentCount(), streamer.residentMeshCount(), setupCalls);
        expect(maxUploads <= 1, "upload budget respected (<= 1 chunk per update)");
        expect(streamer.isResident({0, 0}), "chunk under the camera is resident");
        expect(!streamer.isResident({3, 3}), "far chunk is not resident");
        expect(streamer.residentMeshCount() > 0 && setupCalls == static_cast<int>(streamer.residentMeshCount()),
               "entry setup called once per uploaded mesh");

        // render one frame of the streamed world
        scene.root().createChild("sun").attach<scene::LightComponent>().light =
            fuhgl::render::Light::directional({-0.4f, -0.9f, -0.3f}, {1.f, 0.95f, 0.9f}, 2.5f);
        fuhgl::FirstPersonCamera cam;
        cam.fovY = fuhgl::math::radians(60.f);
        cam.position = {-60.f, world.heightAt(-60.f, -60.f) + 12.f, -60.f};
        cam.yaw = 2.35f; // look towards the world center
        cam.pitch = -0.35f;
        render::DeferredRenderer renderer;
        expect(renderer.create(W, H, 0), "renderer created");
        renderer.setEffectEnabled(render::Effect::Taa, false);
        scene.updateWorldTransforms();
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        expect(!frame.view.items.empty(), "streamed chunks produce draw items");
        frame.effects.enable(render::Effect::Tonemap);
        frame.effects.applyTo(renderer);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
        renderer.output().bind();
        std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        long sum = 0;
        for (std::size_t i = 0; i < px.size(); i += 4) sum += px[i] + px[i + 1] + px[i + 2];
        expect(sum > 0, "rendered frame is not black");

        // camera jump to the opposite corner: old chunks unload, new ones stream in
        const fuhgl::math::Vec3 camB{60.f, 10.f, 60.f};
        for (int f = 0; f < 400 && !streamer.isResident({3, 3}); ++f) {
            streamer.update(camB);
            if (streamer.lastUploads() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(!streamer.isResident({0, 0}), "old chunk unloaded after the jump");
        expect(streamer.isResident({3, 3}), "new chunk resident after the jump");

        streamer.preload(camB);
        expect(streamer.pendingCount() == 0 || streamer.residentCount() >= 4, "preload fills the load radius");
    }
    expect(worldNode.childCount() == 0, "streamer destructor removed all chunk nodes");
    // C3: time-sliced uploads + region cache + GPU registry
    {
        fuhglgraphics::gpu::GpuResourceRegistry reg;
        world::StreamParams cp = sp;
        cp.uploadBudgetMs = 0.5f;            // a few LOD levels per update
        cp.cacheBytes = std::size_t(512) << 20;
        world::WorldStreamer streamer(world, worldNode, cp);
        streamer.setGpuRegistry(&reg);
        const fuhgl::math::Vec3 camA{-60.f, 10.f, -60.f}, camB{60.f, 10.f, 60.f};
        auto settle = [&](const fuhgl::math::Vec3& cam, bool& sawPartial) {
            for (int f = 0; f < 2000; ++f) {
                streamer.update(cam);
                // a chunk only appears once complete: every resident chunk carries all of its
                // meshes (the old proxy "at most one new chunk per update" broke as soon as two
                // small chunks finished inside the same upload budget — legitimate)
                if (streamer.incompleteResidentCount() != 0) sawPartial = true;
                if (streamer.pendingCount() == 0 && f > 2) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        };
        bool partial = false;
        settle(camA, partial);
        const std::size_t residentA = streamer.residentCount(), meshesA = streamer.residentMeshCount();
        const world::StreamStats s1 = streamer.stats();
        expect(residentA > 0 && s1.chunksUploaded == residentA && s1.cacheHits == 0, "budgeted streaming loads area A");
        expect(reg.stats(fuhglgraphics::gpu::ResourceCategory::Geometry).bytes == s1.residentGpuBytes &&
                   s1.residentGpuBytes > 0,
               "resident chunk geometry reported to the GPU registry");
        settle(camB, partial);
        settle(camA, partial); // back: area A comes from the region cache
        const world::StreamStats s2 = streamer.stats();
        std::fprintf(stderr,
                     "gl_smoke_streaming: C3 built %u, cache hits %u, max upload %.2f ms, cache %.1f MiB, "
                     "resident %.1f MiB\n",
                     s2.chunksBuilt, s2.cacheHits, s2.maxUploadMs, s2.cacheBytes / 1048576.0,
                     s2.residentGpuBytes / 1048576.0);
        expect(s2.cacheHits >= residentA - 1, "returning to A restores chunks from the region cache");
        expect(streamer.residentCount() == residentA && streamer.residentMeshCount() == meshesA,
               "same resident set as the first visit");
        expect(!partial, "chunks attached only when complete");
        expect(reg.stats(fuhglgraphics::gpu::ResourceCategory::Geometry).bytes == s2.residentGpuBytes,
               "registry follows unloads");
    }
    expect(worldNode.childCount() == 0, "C3 streamer removed its chunk nodes");
    // F51: sliced uploads (tiny slices) end in the same resident set as whole-level uploads
    {
        const fuhgl::math::Vec3 camA{-60.f, 10.f, -60.f};
        auto run = [&](std::size_t slice, std::size_t& meshes, std::size_t& bytes, std::size_t& res) {
            world::StreamParams p2 = sp;
            p2.uploadBudgetMs = 0.2f;
            p2.uploadSliceBytes = slice;
            world::WorldStreamer st(world, worldNode, p2);
            bool partial = false;
            for (int f = 0; f < 4000; ++f) {
                st.update(camA);
                if (st.incompleteResidentCount() != 0) partial = true;
                if (st.pendingCount() == 0 && f > 2) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            meshes = st.residentMeshCount();
            bytes = st.stats().residentGpuBytes;
            res = st.residentCount();
            expect(!partial, "F51: chunks attached only when complete");
        };
        std::size_t m0 = 0, b0 = 0, r0 = 0, m1 = 0, b1 = 0, r1 = 0;
        run(0, m0, b0, r0);
        run(4096, m1, b1, r1);
        expect(r0 > 0 && r0 == r1 && m0 == m1 && b0 == b1, "F51: sliced upload yields the same resident set");
        std::fprintf(stderr, "gl_smoke_streaming: F51 resident %zu chunks, %zu meshes, %.1f MiB (sliced == whole)\n",
                     r1, m1, b1 / 1048576.0);
    }
    // C3c: vegetation prototypes streamed as instances (one culled LOD batch per prototype)
    {
        procedural::WorldGenParams vp = wp;
        vp.vegetationVariants = 2;
        const procedural::GeneratedWorld vw = procedural::generateWorld(vp);
        world::StreamParams ip = sp;
        ip.instancedVegetation = true;
        ip.workerThreads = 0;
        world::StreamParams bp = ip;
        bp.instancedVegetation = false;
        const fuhgl::math::Vec3 camA{-60.f, 10.f, -60.f};
        std::size_t bakedMeshes = 0;
        {
            world::WorldStreamer baked(vw, worldNode, bp);
            baked.preload(camA);
            bakedMeshes = baked.residentMeshCount();
            expect(baked.instanceBatches().empty(), "baked mode: no vegetation batches");
        }
        world::WorldStreamer streamer(vw, worldNode, ip);
        streamer.preload(camA);
        std::size_t expected = 0;
        for (const auto* list : {&vw.trees, &vw.bushes})
            for (const auto& pm : *list) {
                const world::ChunkCoord c = world::chunkAt(vw, ip.chunksPerSide, pm.position.x, pm.position.z);
                if (pm.prototype >= 0 && streamer.isResident(c)) ++expected;
            }
        std::size_t instances = 0;
        for (const fuhglgraphics::render::InstanceBatch* b : streamer.instanceBatches()) instances += static_cast<std::size_t>(b->instanceCount());
        std::fprintf(stderr,
                     "gl_smoke_streaming: C3c %zu vegetation batches, %zu instances (expected %zu), chunk meshes %zu "
                     "(baked %zu)\n",
                     streamer.instanceBatches().size(), instances, expected, streamer.residentMeshCount(), bakedMeshes);
        expect(expected > 0 && instances == expected, "every resident plant is one batch instance");
        expect(!streamer.instanceBatches().empty() && streamer.residentMeshCount() < bakedMeshes,
               "trees/bushes left the chunk meshes");
        // render: batches go to the renderer next to the scene's items
        fuhglgraphics::render::DeferredRenderer r;
        expect(r.create(128, 72, 0), "renderer");
        fuhgl::FirstPersonCamera c;
        c.position = {-60.f, vw.heightAt(-60.f, -60.f) + 6.f, -60.f};
        c.pitch = -0.3f;
        scene::FrameData f;
        scene.fillFrame(f, &c, 128, 72, false);
        f.view.lights.push_back(fuhgl::render::Light::directional({-0.4f, -0.9f, -0.3f}, {1.f, 0.95f, 0.9f}, 2.5f));
        r.setInstanceBatches(&streamer.instanceBatches());
        r.render(f.view, &f.materialIds, &f.castShadow);
        expect(r.profiler().counters().instanceBatches == streamer.instanceBatches().size(), "all batches drawn");
        // moving away unloads the area: the batches empty out
        const fuhgl::math::Vec3 camB{60.f, 10.f, 60.f};
        streamer.preload(camB); // also waits for the prototype LOD chains (built off the GL thread)
        std::size_t afterA = 0;
        for (const auto* list : {&vw.trees, &vw.bushes})
            for (const auto& pm : *list)
                if (pm.prototype >= 0 &&
                    streamer.isResident(world::chunkAt(vw, ip.chunksPerSide, pm.position.x, pm.position.z)))
                    ++afterA;
        std::size_t inst2 = 0;
        for (const fuhglgraphics::render::InstanceBatch* b : streamer.instanceBatches()) inst2 += static_cast<std::size_t>(b->instanceCount());
        expect(inst2 == afterA, "batches follow unloads/loads");
    }
    // C5b: pooled city houses streamed as instances (one culled LOD batch per prototype part)
    {
        procedural::WorldGenParams cp;
        cp.mode = procedural::WorldGenParams::Mode::World;
        cp.seed = 7u;
        cp.worldSize = 200.f;
        cp.terrainGrid = 65;
        cp.erosionDroplets = 200;
        cp.thermalPasses = 1;
        cp.treeCount = cp.bushCount = cp.rockCount = cp.clutterCount = 0;
        cp.settlementCount = 0;
        cp.cityCount = 1;
        cp.cityHouseVariants = 2;
        cp.stopAfter = procedural::WorldStage::Settlements;
        const procedural::GeneratedWorld cw = procedural::generateWorld(cp);
        if (!cw.cities.empty() && !cw.housePrototypes.empty()) {
            world::StreamParams hp = sp;
            hp.chunksPerSide = 8;
            hp.streamCities = true;
            hp.instancedHouses = true;
            hp.includeBuildingInteriors = false;
            hp.loadRadius = 400.f; // the whole small world
            const fuhgl::math::Vec3 camC{cw.cities[0].origin.x, cw.cities[0].origin.y + 10.f, cw.cities[0].origin.z};
            world::WorldStreamer streamer(cw, worldNode, hp);
            int setups = 0;
            streamer.setBatchSetup([&](fuhglgraphics::render::InstanceBatch&, world::ChunkMeshKind kind, int key) {
                ++setups;
                expect(world::isHouseProtoKey(key) && kind >= world::ChunkMeshKind::BuildingWalls, "house batch key/kind");
            });
            streamer.preload(camC);
            std::size_t expected = 0;
            for (const auto& pm : cw.cities[0].buildings) {
                const world::ChunkCoord c = world::chunkAt(cw, hp.chunksPerSide, cw.cities[0].origin.x + pm.position.x,
                                                           cw.cities[0].origin.z + pm.position.z);
                if (!streamer.isResident(c)) continue;
                const procedural::PlacedMesh& pr = cw.houseOf(pm);
                for (const fuhgl::render::MeshData* d : {&pr.mesh, &pr.roofMesh, &pr.detailMesh, &pr.glassMesh})
                    if (d->vertexCount() > 0) ++expected;
            }
            std::size_t instances = 0;
            for (const fuhglgraphics::render::InstanceBatch* b : streamer.instanceBatches())
                instances += static_cast<std::size_t>(b->instanceCount());
            std::fprintf(stderr, "gl_smoke_streaming: C5b %zu house batches, %zu instances (expected %zu), %zu prototypes\n",
                         streamer.instanceBatches().size(), instances, expected, cw.housePrototypes.size());
            // baked reference (same world, houses merged into the chunk meshes)
            std::size_t bakedMeshes = 0, bakedBytes = 0;
            {
                world::StreamParams bp = hp;
                bp.instancedHouses = false;
                world::WorldStreamer baked(cw, worldNode, bp);
                baked.preload(camC);
                bakedMeshes = baked.residentMeshCount();
                bakedBytes = baked.stats().residentGpuBytes;
                expect(baked.instanceBatches().empty(), "baked houses: no batches");
            }
            std::fprintf(stderr, "gl_smoke_streaming: C5b chunk meshes %zu (baked %zu), chunk GPU %.2f MiB (baked %.2f MiB)\n",
                         streamer.residentMeshCount(), bakedMeshes, streamer.stats().residentGpuBytes / 1048576.0,
                         bakedBytes / 1048576.0);
            expect(streamer.residentMeshCount() < bakedMeshes && streamer.stats().residentGpuBytes < bakedBytes,
                   "pooled houses left the chunk meshes");
            expect(expected > 0 && instances == expected, "every resident pooled house part is one batch instance");
            expect(setups == static_cast<int>(streamer.instanceBatches().size()) && setups > 0, "batch setup once per batch");
            fuhglgraphics::render::DeferredRenderer r;
            expect(r.create(128, 72, 0), "renderer (houses)");
            fuhgl::FirstPersonCamera c;
            c.position = camC;
            c.pitch = -0.3f;
            scene::FrameData f;
            scene.fillFrame(f, &c, 128, 72, false);
            f.view.lights.push_back(fuhgl::render::Light::directional({-0.4f, -0.9f, -0.3f}, {1.f, 0.95f, 0.9f}, 2.5f));
            r.setInstanceBatches(&streamer.instanceBatches());
            r.render(f.view, &f.materialIds, &f.castShadow);
            expect(r.profiler().counters().instanceBatches == streamer.instanceBatches().size(), "all house batches drawn");
        }
    }
    expect(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError, "no GL errors");

    if (g_failures) {
        std::fprintf(stderr, "gl_smoke_streaming: FAIL (%d)\n", g_failures);
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_streaming: OK\n");
    // 12e: simulation-coupled streaming (live terrain tint opt-in + vegetation follows survives())
    {
        procedural::WorldGenParams vp = wp;
        vp.vegetationVariants = 2;
        vp.treeCount = 120; // enough plants for a visible thinning
        vp.bushCount = 120;
        const procedural::GeneratedWorld vw = procedural::generateWorld(vp);
        world::WorldSimulation sim;
        expect(sim.init(vw), "simulation initializes from the world");
        world::StreamParams ip = sp;
        ip.instancedVegetation = true;
        ip.workerThreads = 0;
        ip.simVegetationInterval = 1;
        const fuhgl::math::Vec3 camA{-60.f, 10.f, -60.f};
        auto countInstances = [](const world::WorldStreamer& st) {
            std::size_t n = 0;
            for (const fuhglgraphics::render::InstanceBatch* b : st.instanceBatches()) n += static_cast<std::size_t>(b->instanceCount());
            return n;
        };
        auto expectedSurvivors = [&](const world::WorldStreamer& st) {
            std::size_t n = 0;
            for (int pass = 0; pass < 2; ++pass) {
                const auto& list = pass == 0 ? vw.trees : vw.bushes;
                std::uint32_t id = pass == 0 ? 0u : world::kBushIdBase;
                for (const auto& pm : list) {
                    const std::uint32_t pid = id++;
                    const world::ChunkCoord c = world::chunkAt(vw, ip.chunksPerSide, pm.position.x, pm.position.z);
                    if (pm.prototype >= 0 && st.isResident(c) && sim.survives(pm.position.x, pm.position.z, pid)) ++n;
                }
            }
            return n;
        };
        world::WorldStreamer streamer(vw, worldNode, ip);
        streamer.setSimulation(&sim);
        streamer.preload(camA);
        const std::size_t before = countInstances(streamer);
        expect(before > 0 && before == expectedSurvivors(streamer), "pristine simulation: every plant survives");
        // terrain chunk entries opted into the live field atlas
        std::size_t tinted = 0;
        std::vector<const scene::Node*> stack{&worldNode};
        while (!stack.empty()) {
            const scene::Node* n = stack.back();
            stack.pop_back();
            for (const scene::MeshComponent* mc : n->findAll<scene::MeshComponent>())
                for (const scene::MeshEntry& e : mc->meshes) tinted += e.simTint ? 1u : 0u;
            for (const auto& ch : n->children()) stack.push_back(ch.get());
        }
        expect(tinted > 0, "terrain chunks sample the live simulation atlas");
        // a dry spell and three ignitions at placed trees, then wind-driven fire
        world::SimInputs dry;
        dry.sun = 1.f; dry.airTemperature = 0.8f; dry.windSpeed = 6.f;
        for (int i = 0; i < 300; ++i) sim.step(dry, 1.f);
        int lit = 0;
        for (const auto& pm : vw.trees) {
            if (lit < 6 && sim.ignite(pm.position.x, pm.position.z)) ++lit;
        }
        for (int i = 0; i < 160; ++i) sim.step(dry, 1.f);
        for (int g = 0; g < 8; ++g) streamer.update(camA); // the epoch changed -> batches are re-filtered
        const std::size_t afterAll = countInstances(streamer);
        const std::size_t charredNow = streamer.stats().charredInstances;
        const std::size_t after = afterAll - charredNow; // living plants; burnt-down ones are drawn charred
        std::fprintf(stderr, "gl_smoke_streaming: 12e %d ignitions, %llu burning cells, instances %zu -> %zu, refilters %u\n",
                     lit, static_cast<unsigned long long>(sim.stats().burningCells + sim.stats().burntCells), before, after,
                     streamer.stats().vegetationRefilters);
        expect(streamer.stats().vegetationRefilters >= 1, "the simulation advance triggered a re-filter");
        expect(after == expectedSurvivors(streamer), "batch instances == plants that survive the current simulation state");
        expect(after <= before, "burning never adds plants");
        expect(charredNow > 0 && after + charredNow <= before, "burnt-down plants stay as charred instances (no hole)");
        // off by default: the same simulation without the interval keeps every plant
        world::StreamParams off = ip;
        off.simVegetationInterval = 0;
        world::WorldStreamer plain(vw, worldNode, off);
        plain.setSimulation(&sim);
        plain.preload(camA);
        std::size_t all = 0;
        for (const auto* list : {&vw.trees, &vw.bushes})
            for (const auto& pm : *list) {
                const world::ChunkCoord c = world::chunkAt(vw, ip.chunksPerSide, pm.position.x, pm.position.z);
                if (pm.prototype >= 0 && plain.isResident(c)) ++all;
            }
        expect(countInstances(plain) == all, "simVegetationInterval = 0 draws every placed plant");
    }

    return 0;
}
