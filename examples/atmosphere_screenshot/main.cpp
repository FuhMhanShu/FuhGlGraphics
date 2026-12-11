// P3 atmosphere screenshot tool: a wide hill terrain under a cloudy weather sky, rendered with the
// old gradient sky, with Effect::Atmosphere + Effect::CloudShadows at noon, and with the
// atmosphere in the evening — to PNG for docs/images/.
//
// Usage: fuhglgraphics_atmosphere_screenshot [--prefix p3_atmosphere] [--width 1280] [--height 720]
//          [--frames 8]
//
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/weather/weather.hpp>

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
    std::string prefix = "p3_atmosphere";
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

void aimAt(fuhgl::FirstPersonCamera& cam, const fuhgl::math::Vec3& target) {
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(target - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);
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
    if (!window.create("fuhglgraphics_atmosphere_screenshot", 64, 64) || !fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "atmosphere_screenshot: no GL 3.3 context\n");
        return 2;
    }

    scene::Scene scene;
    scene::TerrainComponent& tc = scene.root().createChild("terrain").attach<scene::TerrainComponent>();
    tc.levels = 4;
    tc.seed = 11u;
    tc.albedo = {0.6f, 0.6f, 0.6f};
    tc.materialId = 1;
    if (!tc.create(256, 256, 3000.f, 3000.f, 160.f)) {
        std::fprintf(stderr, "atmosphere_screenshot: terrain create failed\n");
        return 1;
    }

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(60.f);
    cam.farPlane = 6000.f;
    cam.position = {300.f, tc.heightAt(300.f, 1300.f) + 140.f, 1300.f};
    aimAt(cam, {0.f, cam.position.y - 220.f, -1500.f});

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) return 1;

    weather::WeatherSystem wsys;
    weather::WeatherParams wp;
    wp.cloudCoverage = 0.55f;
    wp.cloudDensity = 0.7f;
    wp.windSpeed = 0.f;
    wp.fogDensity = 0.0004f; // light classic fog: the haze comes from the aerial perspective
    wsys.setParams(wp);
    // evening: the hour (after noon) where the sun stands ~4 degrees above the horizon
    float evening = 12.f;
    for (float h = 12.f; h < 24.f; h += 0.02f) {
        wsys.setTimeOfDay(h);
        if (wsys.sunDirection().y < 0.07f) {
            evening = h;
            break;
        }
    }

    auto shot = [&](const char* suffix, float hours, bool atm) {
        wsys.setTimeOfDay(hours);
        for (int i = 0; i < args.frames; ++i) {
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, args.width, args.height);
            frame.effects.enable(render::Effect::Tonemap);
            frame.effects.enable(render::Effect::Taa);
            frame.effects.enable(render::Effect::CsmShadows);
            frame.effects.enable(render::Effect::Sky);
            frame.effects.enable(render::Effect::TerrainLayers);
            if (atm) {
                frame.effects.enable(render::Effect::Atmosphere);
                frame.effects.enable(render::Effect::CloudShadows);
            }
            frame.effects.params.tonemapOperator = static_cast<int>(render::TonemapOperator::Agx);
            frame.effects.params.terrainLayerScale = 0.25f;
            frame.effects.applyTo(renderer);
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                            frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface, &wsys);
        }
        fuhgl::gl::flush();
        renderer.output().bind();
        std::vector<unsigned char> px(static_cast<std::size_t>(args.width) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        const std::string path = args.prefix + suffix;
        const bool ok = screenshot::writePng(path.c_str(), px.data(), args.width, args.height);
        std::fprintf(stderr, "atmosphere_screenshot: %s %s\n", ok ? "wrote" : "FAILED", path.c_str());
        return ok;
    };
    if (!shot("_off.png", 12.f, false) || !shot("_noon.png", 12.f, true) || !shot("_evening.png", evening, true))
        return 1;
    return 0;
}
