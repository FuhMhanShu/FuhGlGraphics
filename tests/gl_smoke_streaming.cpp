// Headless G42 smoke test (label "gl_context"): streams a small generated world into a scene
// with world::WorldStreamer (2 worker threads), checks the upload budget, residency around
// the camera, unloading after a camera jump, the entry-setup hook and renders one frame with
// the G3 DeferredRenderer (lit pixels, no GL errors). Skips cleanly with exit code 77 without GL.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/gpu/gpu_resources.hpp>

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
    if (!fuhgl::gl::version().atLeast(3, 3)) {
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
        streamer.setEntrySetup([&](scene::MeshEntry& e, world::ChunkMeshKind kind, int) {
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
                const std::size_t before = streamer.residentCount();
                streamer.update(cam);
                // a chunk only appears once complete: resident count grows by at most 1 per update
                if (streamer.residentCount() > before + 1) sawPartial = true;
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
    expect(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError, "no GL errors");

    if (g_failures) {
        std::fprintf(stderr, "gl_smoke_streaming: FAIL (%d)\n", g_failures);
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_streaming: OK\n");
    return 0;
}
