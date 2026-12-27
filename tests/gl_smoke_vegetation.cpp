// Headless P4 smoke test (label "gl_context"):
//   1) Effect::VegetationWind: a culled batch of grass tufts (InstanceBatch::wind 1.5) sways —
//      the frame differs from the still one; with the effect off, or a batch without wind, the
//      frame equals the plain one.
//   2) Impostors: a tree mesh is baked into an 8-view atlas; a row of trees with an impostor
//      distance draws the far ones as quads (fewer mesh instances, impostors visible, similar
//      coverage and colour as the meshes, near trees unchanged); with Effect::Impostors off the
//      frame equals the frame without impostor. CPU and GPU culling agree on the split.
// Skips cleanly with exit code 77 without GL.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>
#include <fuhglgraphics/render/impostor.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 320, H = 200;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_vegetation", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_vegetation: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_vegetation: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

using Frame = std::vector<unsigned char>;

Frame renderFrame(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                  fuhglgraphics::render::DeferredRenderer& renderer,
                  const std::function<void(fuhglgraphics::scene::Effects&)>& fx,
                  std::vector<fuhglgraphics::render::InstanceBatch*>* batchesOut = nullptr) {
    using namespace fuhglgraphics;
    for (int i = 0; i < 3; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.enable(render::Effect::Tonemap);
        if (fx) fx(frame.effects);
        frame.effects.applyTo(renderer);
        renderer.windTime = 2.f; // fixed wind clock (render() adds the frame time)
        renderer.setInstanceBatches(&frame.instanceBatches);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems, frame.lightProbes,
                        &frame.decals, frame.water, &frame.skins, &frame.subsurface);
        if (batchesOut) *batchesOut = frame.instanceBatches;
    }
    renderer.setInstanceBatches(nullptr);
    renderer.output().bind();
    Frame px(static_cast<std::size_t>(W) * H * 4, 0);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::gl::flush();
    return px;
}

long diffSum(const Frame& a, const Frame& b, int x0 = 0, int y0 = 0, int x1 = W, int y1 = H) {
    long d = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            for (int c = 0; c < 3; ++c) {
                const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4 + c;
                d += std::labs((long)a[i] - b[i]);
            }
    return d;
}

// pixels in a region that differ clearly from the (gray) background frame
int coverage(const Frame& f, const Frame& bg, int x0, int y0, int x1, int y1, float* meanG = nullptr) {
    int n = 0;
    double g = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4;
            const int d = std::abs(f[i] - bg[i]) + std::abs(f[i + 1] - bg[i + 1]) + std::abs(f[i + 2] - bg[i + 2]);
            if (d > 24) {
                ++n;
                g += f[i + 1];
            }
        }
    if (meanG) *meanG = n ? static_cast<float>(g / n) : 0.f;
    return n;
}

fuhgl::render::MeshData mergeMesh(const fuhgl::render::MeshData& a, const fuhgl::render::MeshData& b) {
    fuhgl::render::MeshData m = a;
    auto idx = [](const fuhgl::render::MeshData& d, std::vector<unsigned>& out, unsigned base) {
        if (d.indices.empty())
            for (unsigned i = 0; i < d.vertexCount(); ++i) out.push_back(base + i);
        else
            for (unsigned i : d.indices) out.push_back(base + i);
    };
    m.indices.clear();
    idx(a, m.indices, 0);
    idx(b, m.indices, static_cast<unsigned>(a.vertexCount()));
    m.vertices.insert(m.vertices.end(), b.vertices.begin(), b.vertices.end());
    return m;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    namespace pg = fuhglgraphics::procedural;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);
    renderer.skyTop = {0.5f, 0.5f, 0.5f};
    renderer.skyBottom = {0.5f, 0.5f, 0.5f};

    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 400.f, {1, 1, 1});

    // ---------------------------------------------------------------- 1) wind
    {
        scene::Scene scene;
        scene::MeshEntry& ge = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
        ge.albedo = {0.3f, 0.25f, 0.2f};
        ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
        scene.root().createChild("sun").attach<scene::LightComponent>().light =
            fuhgl::render::Light::directional({-0.3f, -0.9f, -0.3f}, {1.f, 0.97f, 0.92f}, 3.f);
        fuhgl::render::Mesh tuft;
        if (!tuft.create()) return 1;
        tuft.setMeshData(pg::makeGrassTuft(pg::GrassKind::Lush, 3u));
        scene::Node& gn = scene.root().createChild("grass");
        gn.instancing.enabled = true;
        gn.instancing.culled = true;
        gn.instancing.layout = scene::InstanceLayout::Explicit;
        for (int z = 0; z < 6; ++z)
            for (int x = -4; x <= 4; ++x)
                gn.instancing.transforms.push_back(fuhgl::math::translate({x * 0.45f, 0.f, -1.5f - z * 0.5f}) *
                                                   fuhgl::math::scale({2.f, 2.f, 2.f}));
        scene::MeshEntry& te = gn.attach<scene::MeshComponent>().addMesh(&tuft);
        te.wind = 1.5f;
        fuhgl::FirstPersonCamera cam;
        cam.position = {0.f, 1.0f, 1.5f};
        cam.pitch = -0.35f;
        cam.fovY = fuhgl::math::radians(60.f);

        auto windFx = [](scene::Effects& e) {
            e.enable(render::Effect::VegetationWind);
            e.params.vegetationWindSpeed = 12.f;
        };
        const Frame still = renderFrame(scene, cam, renderer, {});
        const Frame windy = renderFrame(scene, cam, renderer, windFx);
        const long dWind = diffSum(still, windy);
        std::fprintf(stderr, "gl_smoke_vegetation: wind frame diff %ld\n", dWind);
        if (dWind < 20000) {
            std::fprintf(stderr, "gl_smoke_vegetation: the grass does not sway\n");
            return 1;
        }
        const Frame off = renderFrame(scene, cam, renderer, [](scene::Effects& e) { e.params.vegetationWindSpeed = 12.f; });
        if (diffSum(still, off) != 0) {
            std::fprintf(stderr, "gl_smoke_vegetation: wind active although off\n");
            return 1;
        }
        const auto trodden = [](scene::Effects& e) { e.enable(render::Effect::VegetationWind); e.params.vegetationWindSpeed = 0.f; };
        renderer.vegetationWind.pushes = {{0.f, 0.f, -2.5f, 1.5f}};
        const Frame pushed = renderFrame(scene, cam, renderer, trodden);
        renderer.vegetationWind.pushes.clear();
        if (diffSum(still, pushed) < 2000) {
            std::fprintf(stderr, "gl_smoke_vegetation: a figure does not bend the grass\n");
            return 1;
        }
        te.wind = 0.f;
        const Frame rigid = renderFrame(scene, cam, renderer, windFx);
        if (diffSum(still, rigid) != 0) {
            std::fprintf(stderr, "gl_smoke_vegetation: a batch without wind moved\n");
            return 1;
        }
    }

    // ---------------------------------------------------------------- 2) impostors
    {
        pg::VegetationGenerator gen;
        pg::EcoEnvironment eco;
        const pg::VegetationMesh plant = gen.generate(pg::VegetationGenerator::randomParams(eco, 7u));
        fuhgl::render::Mesh tree;
        if (!tree.create()) return 1;
        tree.setMeshData(mergeMesh(plant.branches, plant.leaves));
        std::fprintf(stderr, "gl_smoke_vegetation: tree height %.1f, %zu vertices\n", plant.height,
                     plant.branches.vertexCount() + plant.leaves.vertexCount());
        render::Impostor imp;
        render::ImpostorBakeParams bp;
        bp.views = 8;
        bp.resolution = 128;
        if (!imp.bake(tree, bp, &renderer.shaderLibrary()) || !imp.ready()) {
            std::fprintf(stderr, "gl_smoke_vegetation: impostor bake failed\n");
            return 1;
        }
        if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
            std::fprintf(stderr, "gl_smoke_vegetation: GL error after the bake\n");
            return 1;
        }

        // row of trees on both sides of a lane, 8 m .. 92 m away
        std::vector<fuhgl::math::Mat4> row;
        for (int i = 0; i < 12; ++i) {
            const float z = -8.f - 7.f * static_cast<float>(i);
            const float x = (i % 2 ? 4.f : -4.f) + 0.3f * static_cast<float>(i % 3);
            row.push_back(fuhgl::math::translate({x, 0.f, z}) * fuhgl::math::rotateY(0.7f * static_cast<float>(i)));
        }
        const float impDist = 30.f;

        // CPU and GPU culling split the instances the same way
        {
            fuhgl::FirstPersonCamera c;
            c.position = {0.f, 2.f, 0.f};
            const fuhgl::math::Mat4 vp = c.viewProj(static_cast<float>(W) / H);
            int split[2][2] = {{-1, -1}, {-1, -1}};
            for (int gpu = 0; gpu < 2; ++gpu) {
                render::InstanceBatch b;
                if (!b.create(tree, 64, gpu == 1)) return 1;
                b.setTransforms(row.data(), static_cast<int>(row.size()));
                b.setImpostor(&imp, impDist);
                b.setImpostorsActive(true);
                b.cull(vp, c.position);
                split[gpu][0] = b.visibleCount(0);
                split[gpu][1] = b.visibleImpostors();
                std::fprintf(stderr, "gl_smoke_vegetation: %s path: %d meshes, %d impostors\n",
                             b.path() == render::InstanceBatch::Path::Gpu ? "GPU" : "CPU", split[gpu][0], split[gpu][1]);
                b.setImpostorsActive(false);
                b.cull(vp, c.position);
                if (b.visibleImpostors() != 0 || b.visibleCount(0) != split[gpu][0] + split[gpu][1]) {
                    std::fprintf(stderr, "gl_smoke_vegetation: inactive impostors still split the batch\n");
                    return 1;
                }
            }
            if (split[0][0] != split[1][0] || split[0][1] != split[1][1] || split[0][1] <= 0 || split[0][0] <= 0) {
                std::fprintf(stderr, "gl_smoke_vegetation: CPU and GPU split differ or are empty\n");
                return 1;
            }
        }

        scene::Scene scene;
        scene::MeshEntry& ge = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
        ge.albedo = {0.5f, 0.5f, 0.5f};
        ge.roughness = 1.f;
        ge.castShadow = false;
        ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
        scene.root().createChild("sun").attach<scene::LightComponent>().light =
            fuhgl::render::Light::directional({-0.3f, -0.9f, -0.3f}, {1.f, 0.97f, 0.92f}, 3.f);
        scene::Node& tn = scene.root().createChild("trees");
        tn.instancing.enabled = true;
        tn.instancing.culled = true;
        tn.instancing.layout = scene::InstanceLayout::Explicit;
        tn.instancing.transforms = row;
        scene::MeshEntry& te = tn.attach<scene::MeshComponent>().addMesh(&tree);
        te.castShadow = false; // compare the impostor itself, not the (full-mesh) shadows
        fuhgl::FirstPersonCamera cam;
        cam.position = {0.f, 2.f, 0.f};
        cam.fovY = fuhgl::math::radians(60.f);
        cam.farPlane = 500.f;

        // background (no trees) for the coverage measure
        tn.instancing.transforms.clear();
        const Frame bg = renderFrame(scene, cam, renderer, {});
        tn.instancing.transforms = row;
        const Frame meshes = renderFrame(scene, cam, renderer, {});
        te.impostor = &imp;
        te.impostorDistance = impDist;
        const Frame offImp = renderFrame(scene, cam, renderer, [](scene::Effects& e) { e.params.impostorDistanceScale = 1.f; });
        if (diffSum(meshes, offImp) != 0) {
            std::fprintf(stderr, "gl_smoke_vegetation: impostors active although off\n");
            return 1;
        }
        std::vector<render::InstanceBatch*> batches;
        const Frame imps = renderFrame(scene, cam, renderer, [](scene::Effects& e) { e.enable(render::Effect::Impostors); },
                                       &batches);
        int nImp = 0;
        for (render::InstanceBatch* b : batches)
            if (b && b->impostor()) nImp += b->visibleImpostors();
        // far region: the horizon band around the screen centre (trees > 30 m)
        float gMesh = 0.f, gImp = 0.f;
        const int y0 = H / 2 - 8, y1 = H / 2 + 30;
        const int covMesh = coverage(meshes, bg, W / 2 - 40, y0, W / 2 + 40, y1, &gMesh);
        const int covImp = coverage(imps, bg, W / 2 - 40, y0, W / 2 + 40, y1, &gImp);
        // near trees (8 m, 15 m: screen sides) stay meshes
        const long nearDiff = diffSum(meshes, imps, 0, 0, W / 6, H) + diffSum(meshes, imps, W - W / 6, 0, W, H);
        std::fprintf(stderr,
                     "gl_smoke_vegetation: impostors drawn %d, far coverage mesh %d / impostor %d, green %.0f / %.0f, "
                     "near diff %ld, total diff %ld\n",
                     nImp, covMesh, covImp, gMesh, gImp, nearDiff, diffSum(meshes, imps));
        if (nImp <= 0 || diffSum(meshes, imps) == 0) {
            std::fprintf(stderr, "gl_smoke_vegetation: no impostors drawn\n");
            return 1;
        }
        if (covMesh <= 50 || covImp < covMesh * 0.6f || covImp > covMesh * 1.6f || std::fabs(gMesh - gImp) > 30.f) {
            std::fprintf(stderr, "gl_smoke_vegetation: impostors do not resemble the far trees\n");
            return 1;
        }
        if (nearDiff > static_cast<long>(W / 3) * H * 3) { // allow a few lighting-pass pixels
            std::fprintf(stderr, "gl_smoke_vegetation: near trees changed\n");
            return 1;
        }
        te.impostor = nullptr;
    }

    for (render::Effect e : {render::Effect::VegetationWind, render::Effect::Impostors}) {
        renderer.setEffectEnabled(e, true);
        const bool on = renderer.effectEnabled(e);
        renderer.setEffectEnabled(e, false);
        if (!on || renderer.effectEnabled(e)) {
            std::fprintf(stderr, "gl_smoke_vegetation: toggle of '%s' failed\n", render::effectName(e));
            return 1;
        }
    }
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
        std::fprintf(stderr, "gl_smoke_vegetation: GL error left over\n");
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_vegetation: OK (GL %d.%d %s)\n", fuhgl::gl::version().major,
                 fuhgl::gl::version().minor, fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
