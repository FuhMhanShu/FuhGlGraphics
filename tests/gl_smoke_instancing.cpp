// Headless smoke test (label "gl_context") for the Milestone C1 culled instance batches: a
// 100x100 grid of boxes rendered (a) as 10 000 individual draw items, (b) as one InstanceBatch
// on the GPU path (compute culling + indirect draw, GL >= 4.3) and (c) on the CPU fallback —
// identical frames incl. shadows, visible counts match the CPU reference, far fewer draw calls.
// Prints the G-buffer timings. Skips (77) without GL >= 3.3.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/render/instance_batch.hpp>
#include <fuhgl/render/lod.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/render/render_graph_info.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kSkip = 77;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_instancing", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_instancing: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_instancing: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_instancing: FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;
    const int W = 192, H = 108, N = 100;
    fuhgl::render::Mesh box, ground, batchBox;
    fuhgl::render::shapes::box(box, {0.3f, 0.6f, 0.3f}, {1.f, 1.f, 1.f});
    fuhgl::render::shapes::box(batchBox, {0.3f, 0.6f, 0.3f}, {1.f, 1.f, 1.f});
    fuhgl::render::shapes::quad(ground, 200.f, {0.4f, 0.45f, 0.4f});
    fuhgl::render::Material boxMat = fuhgl::render::materials::pbr({0.8f, 0.5f, 0.2f}, 0.f, 0.6f);
    fuhgl::render::Material groundMat = fuhgl::render::materials::pbr({0.4f, 0.45f, 0.4f}, 0.f, 0.9f);
    std::vector<fuhgl::math::Mat4> world;
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x)
            world.push_back(fuhgl::math::translate({(x - N / 2) * 1.5f, 0.3f, -z * 1.5f}));
    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 4.f, 8.f};
    cam.pitch = -0.25f;
    fuhgl::render::SceneView base;
    base.camera = &cam;
    base.width = W;
    base.height = H;
    base.aspect = static_cast<float>(W) / H;
    base.items.push_back({&ground, &groundMat, fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f)});
    base.lights.push_back(fuhgl::render::Light::directional({-0.4f, -1.f, -0.3f}, {1.f, 0.95f, 0.9f}, 3.f));

    DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(Effect::Taa, false);
    renderer.enableShadows(1024);
    renderer.setShadowSceneBounds({0.f, 0.f, -20.f}, 40.f);
    auto frame = [&](const fuhgl::render::SceneView& s) {
        for (int i = 0; i < 3; ++i) renderer.render(s);
        renderer.profiler().flush();
        std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4);
        renderer.output().bind();
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
        return px;
    };
    auto gbufferMs = [&]() {
        const ProfileScope* g = renderer.profiler().latest().find("gbuffer");
        return g ? (g->gpuMs >= 0.0 ? g->gpuMs : g->cpuMs) : -1.0;
    };
    auto diffPixels = [](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
        int n = 0;
        for (std::size_t i = 0; i < a.size(); i += 4)
            if (std::abs(a[i] - b[i]) > 2 || std::abs(a[i + 1] - b[i + 1]) > 2 || std::abs(a[i + 2] - b[i + 2]) > 2) ++n;
        return n;
    };

    // (a) reference: one draw item per box
    fuhgl::render::SceneView items = base;
    for (const auto& m : world) items.items.push_back({&box, &boxMat, m});
    const auto ref = frame(items);
    const double refMs = gbufferMs();
    const unsigned refDraws = renderer.profiler().latest().counters.drawCalls;

    // reference visible count (CPU sphere test, same jitter-free view-projection)
    std::vector<int> vis;
    InstanceBatch::cullSpheres(cam.viewProj(base.aspect), world.data(), static_cast<int>(world.size()),
                               batchBox.boundingSphere(), vis);

    for (bool gpu : {true, false}) {
        InstanceBatch batch;
        expect(batch.create(batchBox, static_cast<int>(world.size()), gpu), "batch created");
        batch.setTransforms(world.data(), static_cast<int>(world.size()));
        batch.material = &boxMat;
        std::vector<InstanceBatch*> batches = {&batch};
        renderer.setInstanceBatches(&batches);
        const auto img = frame(base);
        const double ms = gbufferMs();
        const int visible = batch.visibleCount();
        const int diff = diffPixels(ref, img);
        const char* path = batch.path() == InstanceBatch::Path::Gpu ? "gpu" : "cpu";
        std::fprintf(stderr,
                     "gl_smoke_instancing: %s path: visible %d of %zu (reference %zu), draws %u (items: %u), "
                     "gbuffer %.2f ms (items: %.2f ms), differing pixels %d\n",
                     path, visible, world.size(), vis.size(), renderer.profiler().latest().counters.drawCalls,
                     refDraws, ms, refMs, diff);
        expect(visible == static_cast<int>(vis.size()) && visible > 0 &&
                   visible < static_cast<int>(world.size()),
               "visible count = CPU reference, culled some");
        expect(diff <= static_cast<int>(W * H / 500), "frame matches the per-item reference (incl. shadows)");
        expect(renderer.profiler().latest().counters.drawCalls == 2, "ground + one batch draw");
        expect(renderer.profiler().latest().counters.instanceBatches == 1, "batch counter");
        if (!gpu) expect(batch.path() == InstanceBatch::Path::Cpu, "CPU fallback forced");
        renderer.setInstanceBatches(nullptr);
    }
    // shadows really come from the batch: without castShadow the frame changes
    {
        InstanceBatch batch;
        batch.create(batchBox, static_cast<int>(world.size()));
        batch.setTransforms(world.data(), static_cast<int>(world.size()));
        batch.material = &boxMat;
        batch.castShadow = false;
        std::vector<InstanceBatch*> batches = {&batch};
        renderer.setInstanceBatches(&batches);
        expect(diffPixels(ref, frame(base)) > W * H / 100, "no-shadow batch differs (shadows came from the batch)");
        renderer.setInstanceBatches(nullptr);
    }
    // C2b: LOD batch — level 0 = full box, level 1 = flat box beyond 18 m; GPU (F49 bands)
    // and CPU paths give the CPU reference's per-level counts and the same frame
    {
        std::vector<fuhgl::render::Mesh> levels(2);
        fuhgl::render::shapes::box(levels[0], {0.3f, 0.6f, 0.3f}, {1.f, 1.f, 1.f});
        fuhgl::render::shapes::box(levels[1], {0.3f, 0.15f, 0.3f}, {1.f, 1.f, 1.f});
        fuhgl::render::LodMesh lod;
        expect(lod.create(std::move(levels), {18.f}), "LodMesh");
        std::vector<int> ref0, ref1;
        for (int i : vis)
            (InstanceBatch::lodLevel(world[static_cast<std::size_t>(i)], lod.boundingSphere(), cam.eye(), lod.distances()) == 0
                 ? ref0 : ref1).push_back(i);
        std::vector<unsigned char> imgs[2];
        for (int k = 0; k < 2; ++k) {
            InstanceBatch batch;
            expect(batch.create(lod, static_cast<int>(world.size()), k == 0), "LOD batch created");
            batch.setTransforms(world.data(), static_cast<int>(world.size()));
            batch.material = &boxMat;
            std::vector<InstanceBatch*> batches = {&batch};
            renderer.setInstanceBatches(&batches);
            imgs[k] = frame(base);
            renderer.setInstanceBatches(nullptr);
            const int l0 = batch.visibleCount(0), l1 = batch.visibleCount(1);
            std::fprintf(stderr, "gl_smoke_instancing: LOD %s path: level0 %d level1 %d (reference %zu / %zu)\n",
                         batch.path() == InstanceBatch::Path::Gpu ? "gpu" : "cpu", l0, l1, ref0.size(), ref1.size());
            expect(batch.levelCount() == 2 && l0 == static_cast<int>(ref0.size()) && l1 == static_cast<int>(ref1.size()) &&
                       l0 > 0 && l1 > 0,
                   "per-level visible counts = CPU reference");
        }
        expect(diffPixels(imgs[0], imgs[1]) <= W * H / 500, "LOD GPU frame = LOD CPU frame");
        expect(diffPixels(imgs[0], ref) > 0, "far level visibly differs from full detail");
    }

    // C2: scene instancing through culled batches — same frame as the instanced draw item,
    // transforms uploaded only when the node or its instances change
    {
        fuhglgraphics::scene::Scene sc;
        fuhglgraphics::scene::Node& gn = sc.root().createChild("grid");
        gn.instancing.enabled = true;
        gn.instancing.layout = fuhglgraphics::scene::InstanceLayout::Explicit;
        gn.instancing.transforms = world;
        fuhglgraphics::scene::MeshEntry& me = gn.attach<fuhglgraphics::scene::MeshComponent>().addMesh(&batchBox);
        me.material = &boxMat;
        auto sceneFrame = [&](bool culled) {
            gn.instancing.culled = culled;
            fuhglgraphics::scene::FrameData f;
            sc.fillFrame(f, &cam, W, H, false);
            fuhgl::render::SceneView v = base;
            for (const auto& it : f.view.items) v.items.push_back(it);
            renderer.setInstanceBatches(&f.instanceBatches);
            const auto img = frame(v);
            renderer.setInstanceBatches(nullptr);
            return std::make_pair(img, f.instanceBatches);
        };
        const auto plain = sceneFrame(false);
        const auto culled = sceneFrame(true);
        expect(plain.second.empty() && culled.second.size() == 1, "culled node -> one batch, no draw item");
        expect(diffPixels(plain.first, culled.first) <= W * H / 500, "scene batch frame = instanced draw item frame");
        InstanceBatch* sb = culled.second.empty() ? nullptr : culled.second[0];
        fuhglgraphics::scene::FrameData f;
        sc.fillFrame(f, &cam, W, H, false);
        sc.fillFrame(f, &cam, W, H, false);
        expect(sb && sb->uploads() == 1, "unchanged placement: uploaded once");
        gn.translation = {0.f, 0.f, -1.f};
        sc.fillFrame(f, &cam, W, H, false);
        expect(sb && sb->uploads() == 2, "node moved: re-uploaded");
        gn.instancing.transforms[5] = fuhgl::math::translate({100.f, 0.f, 0.f});
        sc.fillFrame(f, &cam, W, H, false);
        expect(sb && sb->uploads() == 3, "instance edited: re-uploaded");
        sc.fillFrame(f, &cam, W, H, false);
        expect(sb && sb->uploads() == 3 && f.instanceBatches.size() == 1, "and stable again");
    }
    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");
    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_instancing: PASS\n");
    return 0;
}
