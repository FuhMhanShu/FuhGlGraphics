// P4 vegetation screenshot tool: a meadow with a forest behind it — grass tufts (culled batch,
// wind 1.5) and generated trees (culled batch, wind 0.05, impostor beyond 40 m). Rendered with
// all trees as meshes, with Effect::Impostors (far trees as baked quads), and with every tree as
// an impostor (distance 0, to inspect the atlas up close) — to PNG for docs/images/.
//
// Usage: fuhglgraphics_vegetation_screenshot [--prefix p4_vegetation] [--width 1280] [--height 720]
//          [--frames 8]
//
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>
#include <fuhglgraphics/render/impostor.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace {

struct Args {
    std::string prefix = "p4_vegetation";
    int width = 1280, height = 720, frames = 8;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
    }
    return a;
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

int main(int argc, char** argv) {
    using namespace fuhglgraphics;
    namespace pg = fuhglgraphics::procedural;
    const Args args = parseArgs(argc, argv);
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("fuhglgraphics_vegetation_screenshot", 64, 64) || !fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "vegetation_screenshot: no GL 3.3 context\n");
        return 2;
    }
    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) return 1;
    renderer.skyTop = {0.24f, 0.42f, 0.72f};
    renderer.skyBottom = {0.82f, 0.85f, 0.86f};

    scene::Scene scene;
    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 600.f, {1, 1, 1});
    scene::MeshEntry& ge = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.33f, 0.36f, 0.2f};
    ge.roughness = 0.95f;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.5f, -0.6f, -0.62f}, {1.f, 0.93f, 0.82f}, 3.2f);

    // trees: one generated plant, baked once
    pg::VegetationGenerator gen;
    pg::EcoEnvironment eco;
    const pg::VegetationMesh plant = gen.generate(pg::VegetationGenerator::randomParams(eco, 7u));
    fuhgl::render::Mesh tree;
    if (!tree.create()) return 1;
    tree.setMeshData(mergeMesh(plant.branches, plant.leaves));
    render::Impostor imp;
    render::ImpostorBakeParams bp;
    bp.views = 12;
    bp.resolution = 256;
    if (!imp.bake(tree, bp, &renderer.shaderLibrary())) {
        std::fprintf(stderr, "vegetation_screenshot: impostor bake failed\n");
        return 1;
    }
    std::mt19937 rng(11u);
    std::uniform_real_distribution<float> u(0.f, 1.f);
    scene::Node& tn = scene.root().createChild("forest");
    tn.instancing.enabled = tn.instancing.culled = true;
    tn.instancing.layout = scene::InstanceLayout::Explicit;
    for (int i = 0; i < 900; ++i) {
        const float x = (u(rng) - 0.5f) * 260.f, z = -18.f - u(rng) * 240.f;
        const float s = 0.8f + 0.5f * u(rng);
        tn.instancing.transforms.push_back(fuhgl::math::translate({x, 0.f, z}) *
                                           fuhgl::math::rotateY(u(rng) * 6.2831853f) * fuhgl::math::scale({s, s, s}));
    }
    scene::MeshEntry& te = tn.attach<scene::MeshComponent>().addMesh(&tree);
    te.wind = 0.05f;
    te.subsurface = 0.3f;
    te.impostor = &imp;
    te.impostorDistance = 40.f;

    // grass in front of the camera
    fuhgl::render::Mesh tuft;
    if (!tuft.create()) return 1;
    tuft.setMeshData(pg::makeGrassTuft(pg::GrassKind::Meadow, 5u));
    scene::Node& gn = scene.root().createChild("grass");
    gn.instancing.enabled = gn.instancing.culled = true;
    gn.instancing.layout = scene::InstanceLayout::Explicit;
    for (int i = 0; i < 6000; ++i) {
        const float x = (u(rng) - 0.5f) * 30.f, z = 4.f - u(rng) * 26.f;
        const float s = 0.8f + 0.6f * u(rng);
        gn.instancing.transforms.push_back(fuhgl::math::translate({x, 0.f, z}) *
                                           fuhgl::math::rotateY(u(rng) * 6.2831853f) * fuhgl::math::scale({s, s, s}));
    }
    scene::MeshEntry& gre = gn.attach<scene::MeshComponent>().addMesh(&tuft);
    gre.wind = 1.5f;
    gre.subsurface = 0.4f;
    gre.castShadow = false;

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(55.f);
    cam.farPlane = 800.f;
    cam.position = {0.f, 1.7f, 6.f};
    cam.pitch = 0.02f;

    auto shot = [&](const char* suffix, bool impostors, float scale) {
        double ms = 0.0;
        for (int i = 0; i < args.frames; ++i) {
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, args.width, args.height);
            frame.effects.enable(render::Effect::Tonemap);
            frame.effects.enable(render::Effect::Taa);
            frame.effects.enable(render::Effect::CsmShadows);
            frame.effects.enable(render::Effect::Hbao);
            frame.effects.enable(render::Effect::Subsurface);
            frame.effects.enable(render::Effect::VegetationWind);
            if (impostors) frame.effects.enable(render::Effect::Impostors);
            frame.effects.params.tonemapOperator = static_cast<int>(render::TonemapOperator::Agx);
            frame.effects.params.impostorDistanceScale = scale;
            frame.effects.applyTo(renderer);
            frame.view.fogColor = {0.8f, 0.84f, 0.88f};
            frame.view.fogDensity = 0.004f;
            renderer.setInstanceBatches(&frame.instanceBatches);
            const auto t0 = std::chrono::steady_clock::now();
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                            frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
            fuhgl::gl::finish();
            if (i == args.frames - 1)
                ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        renderer.setInstanceBatches(nullptr);
        renderer.output().bind();
        std::vector<unsigned char> px(static_cast<std::size_t>(args.width) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        const std::string path = args.prefix + suffix;
        const bool ok = screenshot::writePng(path.c_str(), px.data(), args.width, args.height);
        std::fprintf(stderr, "vegetation_screenshot: %s %s (last frame %.0f ms)\n", ok ? "wrote" : "FAILED", path.c_str(), ms);
        return ok;
    };
    if (!shot("_meshes.png", false, 1.f) || !shot("_impostors.png", true, 1.f) || !shot("_all_impostors.png", true, 0.f))
        return 1;
    return 0;
}
