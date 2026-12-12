// P7 screenshot tool: an open room (white walls, roof, no front wall) next to a red and a green
// wall in low sunlight, with a glowing ember box inside, rendered with Effect::VoxelGi off and
// on as a side-by-side compare. Off: flat ambient everywhere. On: the room interior and the
// space under the roof get darker (voxel occlusion), sunlight bounces off the floor and the
// coloured walls, the ember lights the room.
//   fuhglgraphics_voxel_gi_screenshot [--prefix p7_voxel_gi] [--width 1280] [--height 540]
//       [--frames 8] [--res 64] [--extent 32] [--hbao]
// --hbao also enables Effect::Hbao in both panels (regression view for corners / rooms).

#include <fuhglgraphics/graphics.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Args {
    std::string prefix = "p7_voxel_gi";
    int width = 1280, height = 540, frames = 8, res = 64;
    float extent = 32.f;
    bool hbao = false;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--res") == 0 && i + 1 < argc) a.res = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--extent") == 0 && i + 1 < argc) a.extent = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--hbao") == 0) a.hbao = true;
    }
    return a;
}

} // namespace

int main(int argc, char** argv) {
    using namespace fuhglgraphics;
    const Args args = parseArgs(argc, argv);
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("fuhglgraphics_voxel_gi_screenshot", 64, 64) || !fuhgl::gl::version().atLeast(4, 3)) {
        std::fprintf(stderr, "voxel_gi_screenshot: no GL 4.3 context\n");
        return 2;
    }
    const int halfW = args.width / 2;
    render::DeferredRenderer renderer;
    if (!renderer.create(halfW, args.height, 0)) return 1;
    renderer.skyTop = {0.28f, 0.45f, 0.75f};
    renderer.skyBottom = {0.78f, 0.80f, 0.82f};
    renderer.enableCsmShadows(2048, 4);
    renderer.voxelGi.resolution = args.res;
    renderer.voxelGi.extent = args.extent;

    scene::Scene scene;
    fuhgl::render::Mesh ground, slab, wall, sideWall, pillar, crate, ember;
    fuhgl::render::shapes::quad(ground, 80.f, {1, 1, 1});
    fuhgl::render::shapes::box(slab, {3.3f, 0.1f, 2.8f}, {1, 1, 1});    // roof
    fuhgl::render::shapes::box(wall, {3.2f, 1.5f, 0.1f}, {1, 1, 1});     // back wall (half extents)
    fuhgl::render::shapes::box(sideWall, {0.1f, 1.5f, 2.7f}, {1, 1, 1}); // side walls
    fuhgl::render::shapes::box(pillar, {0.12f, 1.3f, 2.f}, {1, 1, 1});  // coloured walls outside
    fuhgl::render::shapes::box(crate, {0.45f, 0.45f, 0.45f}, {1, 1, 1});
    fuhgl::render::shapes::box(ember, {0.25f, 0.15f, 0.25f}, {1, 1, 1});
    auto add = [&](fuhgl::render::Mesh* m, const fuhgl::math::Vec3& at, const fuhgl::math::Vec3& albedo, float rough,
                   std::uint32_t mat) -> scene::MeshEntry& {
        scene::Node& n = scene.root().createChild("part");
        n.translation = at;
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(m);
        e.albedo = albedo;
        e.roughness = rough;
        e.materialId = mat;
        return e;
    };
    scene::MeshEntry& ge = add(&ground, {0.f, 0.f, 0.f}, {0.55f, 0.52f, 0.46f}, 0.95f, 1);
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    const fuhgl::math::Vec3 white{0.78f, 0.76f, 0.72f};
    add(&slab, {0.f, 3.1f, -2.7f}, white, 0.9f, 2);   // roof
    add(&wall, {0.f, 1.5f, -5.3f}, white, 0.9f, 2);   // back
    add(&sideWall, {-3.1f, 1.5f, -2.7f}, white, 0.9f, 2);
    add(&sideWall, {3.1f, 1.5f, -2.7f}, white, 0.9f, 2);
    add(&pillar, {-5.2f, 1.3f, 1.5f}, {0.80f, 0.12f, 0.08f}, 0.8f, 3); // red wall
    add(&pillar, {5.2f, 1.3f, 1.5f}, {0.12f, 0.65f, 0.15f}, 0.8f, 3);  // green wall
    add(&crate, {-1.4f, 0.45f, -3.5f}, {0.7f, 0.68f, 0.64f}, 0.8f, 4);
    add(&crate, {-4.0f, 0.45f, 2.2f}, {0.85f, 0.85f, 0.85f}, 0.8f, 4);
    add(&crate, {4.0f, 0.45f, 2.2f}, {0.85f, 0.85f, 0.85f}, 0.8f, 4);
    scene::MeshEntry& em = add(&ember, {1.3f, 0.15f, -3.6f}, {0.2f, 0.1f, 0.05f}, 0.9f, 5);
    em.emissive = {6.f, 2.2f, 0.5f};
    // low sun from behind the room: the interior lies in shadow, the yard in front is sunlit
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({0.45f, -0.5f, 0.75f}, {1.f, 0.9f, 0.75f}, 3.2f);

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(55.f);
    cam.farPlane = 200.f;
    cam.position = {0.f, 2.2f, 8.5f};
    cam.pitch = -0.12f;

    auto shot = [&](bool gi, std::vector<unsigned char>& px) {
        for (int i = 0; i < args.frames; ++i) {
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, halfW, args.height);
            frame.view.ambient = {0.30f, 0.34f, 0.42f}; // sky light
            frame.effects.enable(render::Effect::Tonemap);
            frame.effects.enable(render::Effect::Taa);
            frame.effects.enable(render::Effect::CsmShadows);
            if (gi) frame.effects.enable(render::Effect::VoxelGi);
            if (args.hbao) frame.effects.enable(render::Effect::Hbao);
            frame.effects.params.tonemapOperator = static_cast<int>(render::TonemapOperator::Agx);
            frame.effects.applyTo(renderer);
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                            frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
        }
        renderer.output().bind();
        px.assign(static_cast<std::size_t>(halfW) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, halfW, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
    };
    std::vector<unsigned char> off, on;
    shot(false, off);
    shot(true, on);
    std::vector<unsigned char> cmp(static_cast<std::size_t>(halfW) * 2 * args.height * 4);
    for (int y = 0; y < args.height; ++y) {
        std::memcpy(&cmp[(static_cast<std::size_t>(y) * halfW * 2) * 4], &off[static_cast<std::size_t>(y) * halfW * 4],
                    static_cast<std::size_t>(halfW) * 4);
        std::memcpy(&cmp[(static_cast<std::size_t>(y) * halfW * 2 + halfW) * 4], &on[static_cast<std::size_t>(y) * halfW * 4],
                    static_cast<std::size_t>(halfW) * 4);
    }
    const std::string path = args.prefix + "_compare.png";
    const bool ok = screenshot::writePng(path.c_str(), cmp.data(), halfW * 2, args.height);
    std::fprintf(stderr, "voxel_gi_screenshot: %s %s\n", ok ? "wrote" : "FAILED", path.c_str());
    return ok ? 0 : 1;
}
