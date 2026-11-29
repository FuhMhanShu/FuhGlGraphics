// G42 sea-state screenshot tool: open sea under a cloudy sky, the wave field computed from
// wind speed (Beaufort) + fetch by water::applySeaState() (JONSWAP spectrum, dispersion,
// directional spreading, whitecaps from the folding Gerstner Jacobian, crest transmission),
// with a navigation buoy that floats on the computed surface (WaterSurface::sampleHeight:
// heave + tilt from the local normal). Headless (surfaceless EGL) -> PNG for docs/images/.
//
// Usage: fuhglgraphics_sea_state_screenshot --out sea.png [--beaufort 6] [--fetch 300]
//          [--depth 0] [--swell 0] [--waves 32] [--width 1280] [--height 720]
//          [--frames 16] [--time 6.0] [--seed 3]
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/math/noise.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

using fuhgl::math::Vec3;

struct Args {
    std::string out = "sea.png";
    float beaufort = 6.f, fetch = 300.f, depth = 0.f, swell = 0.f, time = 6.f;
    int waves = 32, width = 1280, height = 720, frames = 16;
    unsigned seed = 3u;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) a.out = argv[++i];
        else if (std::strcmp(argv[i], "--beaufort") == 0 && i + 1 < argc) a.beaufort = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--fetch") == 0 && i + 1 < argc) a.fetch = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--depth") == 0 && i + 1 < argc) a.depth = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--swell") == 0 && i + 1 < argc) a.swell = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--waves") == 0 && i + 1 < argc) a.waves = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--time") == 0 && i + 1 < argc) a.time = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc) a.seed = static_cast<unsigned>(std::atoi(argv[++i]));
    }
    return a;
}

Vec3 cubeDir(int face, int i, int j, int size) {
    const float u = 2.f * (i + 0.5f) / size - 1.f;
    const float v = 2.f * (j + 0.5f) / size - 1.f;
    Vec3 d;
    switch (face) {
        case 0: d = {1.f, -v, -u}; break;
        case 1: d = {-1.f, -v, u}; break;
        case 2: d = {u, 1.f, v}; break;
        case 3: d = {u, -1.f, -v}; break;
        case 4: d = {u, -v, 1.f}; break;
        default: d = {-u, -v, -1.f}; break;
    }
    return fuhgl::math::normalize(d);
}

// sky: gradient + fbm clouds whose coverage/darkness grows with the wind (storm sky)
fuhgl::Texture makeSky(int size, const Vec3& sunDir, float storm) {
    fuhgl::Texture cube;
    if (!cube.create(fuhgl::Texture::Target::Cube)) return cube;
    cube.bind();
    const fuhgl::Texture::CubeFace order[6] = {
        fuhgl::Texture::CubeFace::PosX, fuhgl::Texture::CubeFace::NegX, fuhgl::Texture::CubeFace::PosY,
        fuhgl::Texture::CubeFace::NegY, fuhgl::Texture::CubeFace::PosZ, fuhgl::Texture::CubeFace::NegZ,
    };
    const Vec3 zenith = fuhgl::math::lerp(Vec3{0.06f, 0.22f, 0.55f}, Vec3{0.16f, 0.18f, 0.22f}, storm);
    const Vec3 horizon = fuhgl::math::lerp(Vec3{0.50f, 0.64f, 0.84f}, Vec3{0.36f, 0.38f, 0.42f}, storm);
    const Vec3 cloud = fuhgl::math::lerp(Vec3{1.f, 1.f, 1.f}, Vec3{0.30f, 0.32f, 0.35f}, storm);
    std::vector<unsigned char> px(static_cast<std::size_t>(size) * size * 4);
    for (int face = 0; face < 6; ++face) {
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i) {
                const Vec3 dir = cubeDir(face, i, j, size);
                Vec3 col = fuhgl::math::lerp(horizon, zenith, std::clamp(dir.y * 1.6f, 0.f, 1.f));
                if (dir.y > -0.02f) {
                    const float n = fuhgl::math::fbm3(dir.x * 3.f / (dir.y + 0.2f), 0.f, dir.z * 3.f / (dir.y + 0.2f), 5, 9u);
                    const float c = std::clamp((n - 0.55f + 0.35f * storm) * 3.f, 0.f, 1.f);
                    col = fuhgl::math::lerp(col, cloud, c * std::clamp(dir.y * 6.f + 0.2f, 0.f, 1.f));
                } else {
                    col = horizon * 0.6f;
                }
                col += Vec3{1.f, 0.85f, 0.6f} * (std::pow(std::max(fuhgl::math::dot(dir, sunDir), 0.f), 200.f) * 3.f * (1.f - storm));
                unsigned char* p = px.data() + (static_cast<std::size_t>(j) * size + i) * 4;
                p[0] = static_cast<unsigned char>(std::min(255.f, col.x * 255.f));
                p[1] = static_cast<unsigned char>(std::min(255.f, col.y * 255.f));
                p[2] = static_cast<unsigned char>(std::min(255.f, col.z * 255.f));
                p[3] = 255;
            }
        cube.setImageCubeFace(order[face], 0, fuhgl::gl::GL_RGBA8, size, fuhgl::gl::GL_RGBA,
                              fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    }
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_R, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return cube;
}

// quaternion rotating +y onto the unit vector n
fuhgl::math::Quat tiltTo(const Vec3& n) {
    const Vec3 up{0.f, 1.f, 0.f};
    const Vec3 axis = fuhgl::math::cross(up, n);
    const float s = fuhgl::math::length(axis);
    if (s < 1e-5f) return {};
    return fuhgl::math::fromAxisAngle(std::atan2(s, fuhgl::math::dot(up, n)), axis * (1.f / s));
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
    if (!window.create("fuhglgraphics_sea_state_screenshot", 64, 64)) {
        std::fprintf(stderr, "sea_state: no GL context (headless without EGL?)\n");
        return 2;
    }

    // --- the sea state ---
    water::SeaState ss;
    ss.windSpeed = water::beaufortToWindSpeed(args.beaufort);
    ss.windDirection = {0.25f, -1.f}; // wind (and waves) run toward the camera's view direction
    ss.fetchKm = args.fetch;
    ss.depth = args.depth;
    ss.swellHeight = args.swell;
    ss.seed = args.seed;
    const float storm = std::clamp((args.beaufort - 4.f) / 6.f, 0.f, 1.f);

    scene::Scene scene;
    for (render::Effect e : {render::Effect::Taa, render::Effect::Upscale, render::Effect::Tonemap,
                             render::Effect::Ibl, render::Effect::Water, render::Effect::Bloom,
                             render::Effect::CsmShadows})
        scene.root().effects.enable(e);
    scene.root().effects.params.exposure = 1.f - 0.25f * storm;
    scene.root().effects.params.bloomThreshold = 1.6f;
    scene.root().effects.params.shadowRadius = 40.f;

    scene::Node& sea = scene.root().createChild("sea");
    scene::WaterComponent& wc = sea.attach<scene::WaterComponent>();
    if (!wc.surface.create(320, 360.f)) {
        std::fprintf(stderr, "sea_state: water create failed\n");
        return 1;
    }
    wc.surface.deepColor = {0.004f, 0.035f, 0.07f};
    wc.surface.shallowColor = {0.02f, 0.16f, 0.2f};
    wc.surface.reflectionStrength = 0.9f;
    const water::SeaStateStats st = water::applySeaState(wc.surface, ss, args.waves);
    std::fprintf(stderr,
                 "sea_state: Beaufort %.1f (U10 %.1f m/s), fetch %.0f km -> Hs %.2f m, Tp %.1f s, "
                 "peak wavelength %.0f m, whitecaps %.1f %%, Douglas %d (%s)%s, %zu waves\n",
                 args.beaufort, ss.windSpeed, ss.fetchKm, st.significantHeight, st.peakPeriod, st.peakWavelength,
                 st.whitecapCoverage * 100.f, st.douglas, water::douglasName(st.douglas),
                 st.fullyDeveloped ? " (fully developed)" : "", wc.surface.waves.size());

    // navigation buoy: red cylinder + cone top, floats on the computed surface
    fuhgl::render::Mesh buoyBody = fuhgl::render::makeCylinder(0.6f, 1.6f)->buildMesh(28, {0.75f, 0.08f, 0.05f},
                                                                                     fuhgl::render::SolidUv::Cylindrical);
    fuhgl::render::Mesh buoyTop = fuhgl::render::makeCone(0.45f, 1.2f)->buildMesh(28, {0.85f, 0.75f, 0.2f},
                                                                                  fuhgl::render::SolidUv::Cylindrical);
    scene::Node& buoy = scene.root().createChild("buoy");
    {
        auto& mc = buoy.attach<scene::MeshComponent>();
        scene::MeshEntry& b = mc.addMesh(&buoyBody);
        b.roughness = 0.45f;
        scene::MeshEntry& t = mc.addMesh(&buoyTop);
        t.localOffset = fuhgl::math::translate(Vec3{0.f, 1.35f, 0.f});
        t.roughness = 0.4f;
    }
    const fuhgl::math::Vec2 buoyXZ{-4.f, -18.f};

    const Vec3 sunDir = fuhgl::math::normalize(Vec3{-1.f, 0.42f - 0.12f * storm, -0.55f}); // low side light: relief
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional(-sunDir, Vec3{1.f, 0.86f, 0.7f}, 3.2f * (1.f - 0.6f * storm));

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(50.f);
    cam.position = {0.f, 2.5f + 0.55f * st.significantHeight, 12.f}; // low over the water: swells cut the horizon
    {
        const Vec3 target{-3.f, 0.f, -40.f};
        const Vec3 d = fuhgl::math::normalize(target - cam.position);
        cam.yaw = std::atan2(d.x, -d.z);
        cam.pitch = std::asin(d.y);
    }
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;

    fuhgl::Texture sky = makeSky(128, sunDir, storm);
    fuhgl::render::Environment env;
    if (sky.id() != 0) env.createFromCubemap(sky, 16, 32, 64);
    env.intensity = 0.8f;

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) return 1;
    renderer.setWaterReflectionScale(0.5f);
    renderer.enableCsmShadows(1024, 3);
    if (sky.id() != 0) renderer.setSkyCubemap(&sky);

    wc.surface.time = 30.f;
    const float dt = args.time / static_cast<float>(std::max(args.frames, 1)) * 0.1f;
    for (int i = 0; i < args.frames; ++i) {
        wc.surface.update(dt);
        // buoyancy: heave from the surface height, tilt half-way toward the wave normal
        Vec3 n;
        const float h = wc.surface.sampleHeight(buoyXZ, &n);
        buoy.translation = {buoyXZ.x, h - 0.55f, buoyXZ.y};
        buoy.rotation = tiltTo(fuhgl::math::normalize(n + Vec3{0.f, 1.f, 0.f}));
        scene::FrameData frame;
        scene.fillFrame(frame, nullptr, args.width, args.height);
        frame.effects.applyTo(renderer);
        frame.view.env = &env;
        frame.view.fogColor = fuhgl::math::lerp(Vec3{0.62f, 0.72f, 0.84f}, Vec3{0.34f, 0.36f, 0.40f}, storm);
        frame.view.fogDensity = 0.0012f + 0.0025f * storm;
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water);
    }
    fuhgl::gl::flush();
    renderer.output().bind();
    std::vector<unsigned char> pixels(static_cast<std::size_t>(args.width) * args.height * 4, 0);
    fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                          pixels.data());
    if (!fuhglgraphics::screenshot::writePng(args.out.c_str(), pixels.data(), args.width, args.height)) return 1;
    std::fprintf(stderr, "sea_state: wrote %s\n", args.out.c_str());
    return 0;
}
