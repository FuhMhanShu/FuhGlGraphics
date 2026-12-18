// G3 screenshot tool: renders the demo scene (heightmap terrain + PBR props + CSM
// shadows + IBL + sky) through fuhglgraphics::render::DeferredRenderer into an FBO
// via a headless surfaceless EGL context and writes a PNG. Used to produce the
// reference screenshots in docs/images/ (locally and by the CI docs job).
//
// Usage: fuhglgraphics_screenshot --out file.png [--width 1280] [--height 720]
//          [--frames 16] [--scale 1.0] [--msaa 0] [--no-taa] [--no-tonemap]
//          [--no-upscale] [--no-shadows] [--no-ibl]
//
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include <fuhgl/skybox.hpp>

#include "demo_scene.hpp"
#include "png_writer.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Args {
    std::string out = "screenshot.png";
    int width = 1280, height = 720, frames = 16, msaa = 0;
    float scale = 1.f;
    bool taa = true, tonemap = true, upscale = true, shadows = true, ibl = true;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) a.out = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--msaa") == 0 && i + 1 < argc) a.msaa = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) a.scale = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--no-taa") == 0) a.taa = false;
        else if (std::strcmp(argv[i], "--no-tonemap") == 0) a.tonemap = false;
        else if (std::strcmp(argv[i], "--no-upscale") == 0) a.upscale = false;
        else if (std::strcmp(argv[i], "--no-shadows") == 0) a.shadows = false;
        else if (std::strcmp(argv[i], "--no-ibl") == 0) a.ibl = false;
    }
    return a;
}

} // namespace

int main(int argc, char** argv) {
    const Args args = parseArgs(argc, argv);
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif

    fuhgl::Window window;
    if (!window.create("fuhglgraphics_screenshot", 64, 64)) {
        std::fprintf(stderr, "screenshot: no GL context (headless without EGL?)\n");
        return 2;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "screenshot: context below GL 3.3\n");
        return 2;
    }

    fuhglgraphics::examples::DemoScene demo;
    if (!demo.build()) {
        std::fprintf(stderr, "screenshot: demo scene build failed\n");
        return 1;
    }

    fuhglgraphics::render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, args.msaa)) {
        std::fprintf(stderr, "screenshot: renderer create failed\n");
        return 1;
    }
    renderer.setRenderScale(args.scale);
    renderer.exposure = 1.15f;
    renderer.setEffectEnabled(fuhglgraphics::render::Effect::Taa, args.taa);
    renderer.setEffectEnabled(fuhglgraphics::render::Effect::Tonemap, args.tonemap);
    renderer.setEffectEnabled(fuhglgraphics::render::Effect::Upscale, args.upscale);
    renderer.setEffectEnabled(fuhglgraphics::render::Effect::Ibl, args.ibl);
    if (args.shadows) {
        renderer.enableCsmShadows(1024, 4);
        renderer.setShadowSceneBounds({0.f, 4.f, 0.f}, 55.f);
        renderer.setShadowZRange(0.5f, 160.f);
    }
    renderer.skyTop = {0.10f, 0.22f, 0.50f};
    renderer.skyBottom = {0.98f, 0.80f, 0.58f};

    // camera: sunset view onto the gold sphere and the pillar ring
    fuhgl::FirstPersonCamera cam;
    cam.position = {-16.f, 9.f, 20.f};
    cam.fovY = fuhgl::math::radians(55.f);
    const fuhgl::math::Vec3 target{0.f, 3.5f, 0.f};
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(target - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);

    fuhgl::render::SceneView scene;
    demo.fillScene(scene, cam, args.width, args.height);

    for (int frame = 0; frame < args.frames; ++frame) renderer.render(scene, &demo.materialIds);
    fuhgl::gl::flush();

    renderer.output().bind();
    std::vector<unsigned char> pixels(static_cast<std::size_t>(args.width) * args.height * 4, 0);
    fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                          pixels.data());
    if (!fuhglgraphics::screenshot::writePng(args.out.c_str(), pixels.data(), args.width, args.height)) {
        std::fprintf(stderr, "screenshot: failed to write %s\n", args.out.c_str());
        return 1;
    }
    std::fprintf(stderr, "screenshot: wrote %s (%dx%d, %d frames, scale %.2f, GL %d.%d %s)\n", args.out.c_str(),
                 args.width, args.height, args.frames, renderer.renderScale(), fuhgl::gl::version().major,
                 fuhgl::gl::version().minor, fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
