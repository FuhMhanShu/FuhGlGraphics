// Headless smoke test (label "gl_context") for P5 GPU culling: (1) the HiZPyramid compute build
// equals its CPU twin, (2) GpuInstanceCuller with Hi-Z gives the CPU reference counts, (3) a
// grid of boxes partly behind a wall: Effect::OcclusionCulling culls the hidden instances and
// renders the same frame, (4) Effect::ShadowCulling submits fewer shadow casters and renders
// the same frame. Skips (77) without GL >= 4.3.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/render/gpu_culling.hpp>
#include <fuhglgraphics/render/instance_batch.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/math/frustum.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_culling: FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#endif
    fuhgl::Window window;
    if (!window.create("gl_smoke_culling", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_culling: no GL context — SKIP\n");
        return kSkip;
    }
    if (!fuhgl::gl::version().atLeast(4, 3)) {
        std::fprintf(stderr, "gl_smoke_culling: GL < 4.3 — SKIP\n");
        return kSkip;
    }

    // --- (1) Hi-Z build = CPU twin (odd size, R32F source) ---
    const int DW = 37, DH = 21;
    std::vector<float> depth(static_cast<std::size_t>(DW * DH));
    for (int i = 0; i < DW * DH; ++i) depth[static_cast<std::size_t>(i)] = 0.5f + 0.5f * std::fmod(i * 0.6180339f, 1.f);
    fuhgl::Texture src;
    src.create(fuhgl::Texture::Target::Tex2D);
    src.bind();
    src.setImage2D(0, fuhgl::gl::GL_R32F, DW, DH, fuhgl::gl::GL_RED, fuhgl::gl::GL_FLOAT, depth.data());
    src.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
    src.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    HiZPyramid hiz;
    expect(hiz.create(DW, DH), "HiZPyramid created");
    hiz.build(src);
    const HiZCpu cpu = hizBuildCpu(depth.data(), DW, DH);
    expect(hiz.levels() == static_cast<int>(cpu.levels.size()), "level count");
    bool same = true;
    for (int L = 0; L < hiz.levels(); ++L) same = same && hiz.readLevel(L) == cpu.levels[static_cast<std::size_t>(L)];
    expect(same, "GPU pyramid = CPU pyramid (all levels)");

    // --- (2) culler with Hi-Z = CPU reference (frustum + occlusion) ---
    {
        fuhgl::render::Mesh box;
        fuhgl::render::shapes::box(box, {0.3f, 0.3f, 0.3f}, {1.f, 1.f, 1.f});
        const fuhgl::math::Mat4 vp = fuhgl::math::perspective(fuhgl::math::radians(60.f), 37.f / 21.f, 0.1f, 50.f) *
                                     fuhgl::math::lookAt({0.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f});
        std::vector<fuhgl::math::Mat4> world;
        for (int i = 0; i < 2000; ++i) {
            const float a = static_cast<float>(i);
            world.push_back(fuhgl::math::translate(
                {std::sin(a * 1.7f) * 25.f, std::cos(a * 2.3f) * 14.f, -1.f - std::fmod(a * 0.37f, 45.f)}));
        }
        GpuInstanceCuller c;
        expect(c.create(static_cast<int>(world.size())), "culler created");
        c.setMesh(box);
        c.setInstances(world.data(), static_cast<int>(world.size()));
        c.cull(vp, {0.f, 0.f, 0.f}, &hiz);
        const int gpuVis = c.lastVisibleCount(), gpuOcc = c.lastOccludedCount();
        const fuhgl::math::Frustum f = fuhgl::math::Frustum::fromViewProj(vp);
        int refVis = 0, refOcc = 0;
        for (const auto& m : world) {
            const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(m, box.boundingSphere());
            if (!f.containsSphere({s.x, s.y, s.z}, s.w)) continue;
            (hizSphereVisible(s, vp, cpu) ? refVis : refOcc)++;
        }
        std::fprintf(stderr, "gl_smoke_culling: culler visible %d occluded %d (reference %d / %d)\n", gpuVis, gpuOcc,
                     refVis, refOcc);
        expect(std::abs(gpuVis - refVis) <= 2 && std::abs(gpuOcc - refOcc) <= 2 && refOcc > 0 && refVis > 0,
               "GPU counts = CPU reference");
        c.cull(vp, {0.f, 0.f, 0.f});
        expect(c.lastVisibleCount() == refVis + refOcc && c.lastOccludedCount() == 0, "without Hi-Z: frustum only");
    }

    // --- (3)/(4) renderer: grid of boxes, a wall in front of the camera ---
    const int W = 192, H = 108, N = 40;
    fuhgl::render::Mesh ground, wall, batchBox;
    fuhgl::render::shapes::quad(ground, 200.f, {0.4f, 0.45f, 0.4f});
    fuhgl::render::shapes::box(wall, {4.f, 1.5f, 0.2f}, {1.f, 1.f, 1.f});
    fuhgl::render::shapes::box(batchBox, {0.3f, 0.6f, 0.3f}, {1.f, 1.f, 1.f});
    fuhgl::render::Material groundMat = fuhgl::render::materials::pbr({0.4f, 0.45f, 0.4f}, 0.f, 0.9f);
    fuhgl::render::Material wallMat = fuhgl::render::materials::pbr({0.6f, 0.6f, 0.62f}, 0.f, 0.8f);
    fuhgl::render::Material boxMat = fuhgl::render::materials::pbr({0.8f, 0.5f, 0.2f}, 0.f, 0.6f);
    std::vector<fuhgl::math::Mat4> world;
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) world.push_back(fuhgl::math::translate({(x - N / 2) * 1.5f, 0.6f, -4.f - z * 1.5f}));
    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 2.f, 6.f};
    cam.pitch = -0.08f;
    fuhgl::render::SceneView base;
    base.camera = &cam;
    base.width = W;
    base.height = H;
    base.aspect = static_cast<float>(W) / H;
    base.items.push_back({&ground, &groundMat, fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f)});
    base.items.push_back({&wall, &wallMat, fuhgl::math::translate({0.f, 1.5f, 0.f})});
    base.lights.push_back(fuhgl::render::Light::directional({-0.4f, -1.f, -0.3f}, {1.f, 0.95f, 0.9f}, 3.f));

    DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(Effect::Taa, false);
    renderer.enableShadows(1024);
    renderer.setShadowSceneBounds({0.f, 0.f, -30.f}, 60.f);
    InstanceBatch batch;
    expect(batch.create(batchBox, static_cast<int>(world.size())), "batch");
    expect(batch.path() == InstanceBatch::Path::Gpu, "GPU path");
    batch.setTransforms(world.data(), static_cast<int>(world.size()));
    batch.material = &boxMat;
    std::vector<InstanceBatch*> batches = {&batch};
    renderer.setInstanceBatches(&batches);
    auto frame = [&]() {
        for (int i = 0; i < 3; ++i) renderer.render(base);
        renderer.profiler().flush();
        std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4);
        renderer.output().bind();
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
        return px;
    };
    auto diffPixels = [](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
        int n = 0;
        for (std::size_t i = 0; i < a.size(); i += 4)
            if (std::abs(a[i] - b[i]) > 2 || std::abs(a[i + 1] - b[i + 1]) > 2 || std::abs(a[i + 2] - b[i + 2]) > 2) ++n;
        return n;
    };
    const auto off = frame();
    const int visOff = batch.visibleCount();
    const unsigned castersAll = renderer.profiler().latest().counters.shadowBatchInstances;

    renderer.setEffectEnabled(Effect::OcclusionCulling, true);
    expect(renderer.effectEnabled(Effect::OcclusionCulling), "occlusion culling enabled");
    const auto occl = frame();
    const int visOn = batch.visibleCount(), occluded = batch.occludedCount();
    const int dOcc = diffPixels(off, occl);
    std::fprintf(stderr, "gl_smoke_culling: occlusion: visible %d -> %d (occluded %d), differing pixels %d\n", visOff,
                 visOn, occluded, dOcc);
    expect(occluded > visOff / 10 && visOn + occluded == visOff, "the wall hides instances");
    expect(dOcc <= W * H / 1000, "same frame with occlusion culling");
    renderer.setEffectEnabled(Effect::OcclusionCulling, false);

    renderer.setEffectEnabled(Effect::ShadowCulling, true);
    const auto sh = frame();
    const unsigned castersCulled = renderer.profiler().latest().counters.shadowBatchInstances;
    const int dSh = diffPixels(off, sh);
    std::fprintf(stderr, "gl_smoke_culling: shadow casters %u -> %u, differing pixels %d\n", castersAll, castersCulled, dSh);
    expect(castersAll == world.size() && castersCulled < castersAll && castersCulled > 0, "fewer shadow casters");
    expect(dSh <= W * H / 1000, "same frame with shadow culling");
    renderer.setEffectEnabled(Effect::ShadowCulling, false);
    frame();
    expect(renderer.profiler().latest().counters.shadowBatchInstances == world.size(), "all casters again when off");

    // --- (5) cascades: each draws only what lies in its light view; items beside the picture are left out ---
    renderer.enableCsmShadows(1024, 4);
    renderer.setShadowZRange(0.5f, 90.f);
    fuhgl::render::Mesh crowd;
    fuhgl::render::shapes::box(crowd, {0.3f, 0.6f, 0.3f}, {1.f, 1.f, 1.f});
    std::vector<fuhgl::math::Mat4> places;
    for (int i = 0; i < 60; ++i) places.push_back(fuhgl::math::translate({-6.f + 0.2f * i, 0.6f, 2.f - 3.f * i}));
    crowd.setInstanceData(places.data(), static_cast<int>(places.size()));
    base.items.push_back({&crowd, &boxMat, fuhgl::math::Mat4{}});
    const DeferredRenderer::ItemPlaces known{{&crowd, places}};
    renderer.setItemPlaces(&known);
    for (int i = 0; i < 200; ++i) // a row far behind the camera
        base.items.push_back({&wall, &wallMat, fuhgl::math::translate({static_cast<float>(i - 100) * 9.f, 1.5f, 160.f})});
    renderer.cullItems = false;
    const auto everything = frame();
    const unsigned drawsAll = renderer.profiler().latest().counters.drawCalls;
    renderer.cullItems = true;
    renderer.setEffectEnabled(Effect::ShadowCulling, true);
    const auto chosen = frame();
    const auto counters = renderer.profiler().latest().counters;
    const int dCascades = diffPixels(everything, chosen);
    std::fprintf(stderr, "gl_smoke_culling: cascades: %u shadow draws of %u, draw calls %u -> %u, differing pixels %d\n",
                 counters.shadowItems, 4u * static_cast<unsigned>(base.items.size() + 1), drawsAll, counters.drawCalls, dCascades);
    expect(counters.shadowItems > 0 && counters.shadowItems < 40, "few shadow draws per cascade");
    expect(counters.drawCalls + 200 <= drawsAll, "items behind the camera are not drawn");
    expect(dCascades <= W * H / 1000, "same frame with casters per cascade");
    expect(crowd.instanceCount() == static_cast<int>(places.size()), "the crowd has all its places again");
    renderer.setItemPlaces(nullptr);
    renderer.setInstanceBatches(nullptr);

    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");
    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_culling: PASS\n");
    return 0;
}
