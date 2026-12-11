// P2 terrain layers + surface wear screenshot tool: a procedural hill terrain (material ID 1)
// with a few medieval props (barrel, chest, crate, anvil; material ID 2) rendered three times —
// plain, Effect::TerrainLayers, and TerrainLayers + Effect::SurfaceWear — to PNG for docs/images/.
//
// Usage: fuhglgraphics_surface_layers_screenshot [--prefix p2_surface] [--width 1280] [--height 720]
//          [--frames 12]
//
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/medieval_props.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Args {
    std::string prefix = "p2_surface";
    int width = 1280, height = 720, frames = 12;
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

void aimAt(fuhgl::FirstPersonCamera& cam, const fuhgl::math::Vec3& target) {
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(target - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);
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
    if (!window.create("fuhglgraphics_surface_layers_screenshot", 64, 64) || !fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "surface_layers_screenshot: no GL 3.3 context\n");
        return 2;
    }

    scene::Scene scene;
    scene::TerrainComponent& tc = scene.root().createChild("terrain").attach<scene::TerrainComponent>();
    tc.levels = 3;
    tc.seed = 5u;
    tc.albedo = {0.6f, 0.6f, 0.6f};
    tc.materialId = 1;
    if (!tc.create(192, 192, 140.f, 140.f, 14.f)) {
        std::fprintf(stderr, "surface_layers_screenshot: terrain create failed\n");
        return 1;
    }
    float hMin = 1e9f, hMax = -1e9f;
    for (float h : tc.heights) {
        hMin = std::fmin(hMin, h * tc.heightScale);
        hMax = std::fmax(hMax, h * tc.heightScale);
    }

    // props near the camera, on the terrain
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> meshes;
    const struct { pg::MedievalPropKind kind; float x, z, yaw; } props[] = {
        {pg::MedievalPropKind::Barrel, -1.2f, 6.f, 0.3f}, {pg::MedievalPropKind::Chest, 1.0f, 5.2f, -0.4f},
        {pg::MedievalPropKind::Crate, 2.6f, 6.6f, 0.9f},  {pg::MedievalPropKind::Anvil, -0.2f, 7.8f, 0.2f},
        {pg::MedievalPropKind::Barrel, -2.4f, 7.4f, 1.1f}};
    for (const auto& pr : props) {
        pg::MedievalPropParams pp;
        pp.kind = pr.kind;
        pp.seed = 3;
        pp.scale = 1.4f;
        pg::MedievalPropData data;
        fuhgl::render::MeshData md;
        if (!pg::generateMedievalProp(pp, data) || !pg::bakeMedievalProp(data, 0, md)) continue;
        auto mesh = std::make_unique<fuhgl::render::Mesh>();
        if (!mesh->create()) continue;
        mesh->setMeshData(md);
        scene::Node& n = scene.root().createChild("prop");
        n.translation = {pr.x, tc.heightAt(pr.x, pr.z), pr.z};
        n.rotation = fuhgl::math::fromAxisAngle(pr.yaw, {0.f, 1.f, 0.f});
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(mesh.get());
        e.roughness = 0.75f;
        e.materialId = 2;
        meshes.push_back(std::move(mesh));
    }
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.55f, -0.6f, -0.45f}, {1.f, 0.9f, 0.76f}, 3.2f);

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(55.f);
    cam.position = {0.6f, tc.heightAt(0.6f, 11.5f) + 1.7f, 11.5f};
    aimAt(cam, {0.f, tc.heightAt(0.f, 3.f) + 0.6f, 3.f});

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) return 1;
    renderer.skyTop = {0.2f, 0.36f, 0.66f};
    renderer.skyBottom = {0.86f, 0.84f, 0.78f};
    std::fprintf(stderr, "surface_layers_screenshot: terrain height %.1f..%.1f\n", hMin, hMax);

    auto shot = [&](const char* suffix, bool layers, bool wear) {
        for (int i = 0; i < args.frames; ++i) {
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, args.width, args.height);
            frame.effects.enable(render::Effect::Tonemap);
            frame.effects.enable(render::Effect::Taa);
            frame.effects.enable(render::Effect::Hbao);
            frame.effects.enable(render::Effect::CsmShadows);
            if (layers) frame.effects.enable(render::Effect::TerrainLayers);
            if (wear) frame.effects.enable(render::Effect::SurfaceWear);
            frame.effects.params.tonemapOperator = static_cast<int>(render::TonemapOperator::Agx);
            frame.effects.params.exposure = 1.3f;
            frame.effects.params.terrainLayerMudLevel = hMin + 0.12f * (hMax - hMin);
            frame.effects.params.wearMaterialMask = 1 << 2;
            frame.effects.applyTo(renderer);
            frame.view.fogColor = {0.84f, 0.83f, 0.78f};
            frame.view.fogDensity = 0.004f;
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                            frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
        }
        fuhgl::gl::flush();
        renderer.output().bind();
        std::vector<unsigned char> px(static_cast<std::size_t>(args.width) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        const std::string path = args.prefix + suffix;
        const bool ok = screenshot::writePng(path.c_str(), px.data(), args.width, args.height);
        std::fprintf(stderr, "surface_layers_screenshot: %s %s\n", ok ? "wrote" : "FAILED", path.c_str());
        return ok;
    };
    if (!shot("_off.png", false, false) || !shot("_layers.png", true, false) || !shot("_layers_wear.png", true, true))
        return 1;
    return 0;
}
