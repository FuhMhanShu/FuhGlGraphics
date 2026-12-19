// Headless P3 smoke test (label "gl_context"): a ground plane with a near and a far block.
//   1) Effect::Atmosphere at noon: the sky at the top of the frame is blue, the far block is
//      hazier (closer to the sky colour) than the near one; with the effect off the frame equals
//      the plain frame although the settings are set.
//   2) Low sun: the directional light turns warm (red/blue ratio of the lit ground rises).
//   3) Effect::CloudShadows under a cloudy weather sky (Effect::Sky, volumetric clouds): the
//      lit ground gets darker and patchy; off it equals the frame without.
// Skips cleanly with exit code 77 without GL.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/weather/weather.hpp>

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
    if (!window.create("gl_smoke_atmosphere", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_atmosphere: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_atmosphere: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

using Frame = std::vector<unsigned char>;
struct Rgb {
    float r = 0, g = 0, b = 0;
};

Frame renderFrame(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                  fuhglgraphics::render::DeferredRenderer& renderer, const fuhglgraphics::weather::WeatherSystem* weather,
                  const std::function<void(fuhglgraphics::scene::Effects&)>& fx) {
    using namespace fuhglgraphics;
    for (int i = 0; i < 3; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.enable(render::Effect::Tonemap);
        if (fx) fx(frame.effects);
        frame.effects.applyTo(renderer);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems, frame.lightProbes,
                        &frame.decals, frame.water, &frame.skins, &frame.subsurface, weather);
    }
    renderer.output().bind();
    Frame px(static_cast<std::size_t>(W) * H * 4, 0);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::gl::flush();
    return px;
}

Rgb region(const Frame& px, int x0, int y0, int x1, int y1) {
    Rgb s;
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4;
            s.r += px[i];
            s.g += px[i + 1];
            s.b += px[i + 2];
            ++n;
        }
    return n ? Rgb{s.r / n, s.g / n, s.b / n} : s;
}

Rgb at(const Frame& px, const fuhgl::FirstPersonCamera& cam, fuhgl::math::Vec3 p) {
    const fuhgl::math::Vec4 c = cam.viewProj(static_cast<float>(W) / H) * fuhgl::math::Vec4{p.x, p.y, p.z, 1.f};
    const int x = static_cast<int>((c.x / c.w * 0.5f + 0.5f) * W), y = static_cast<int>((c.y / c.w * 0.5f + 0.5f) * H);
    return region(px, std::max(x - 2, 0), std::max(y - 2, 0), std::min(x + 3, W), std::min(y + 3, H));
}

long diffSum(const Frame& a, const Frame& b) {
    long d = 0;
    for (std::size_t i = 0; i < a.size(); ++i) d += std::labs((long)a[i] - b[i]);
    return d;
}

float dist(Rgb a, Rgb b) { return std::fabs(a.r - b.r) + std::fabs(a.g - b.g) + std::fabs(a.b - b.b); }

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    scene::Scene scene;
    fuhgl::render::Mesh ground, block;
    fuhgl::render::shapes::quad(ground, 4000.f, {1, 1, 1});
    fuhgl::render::shapes::box(block, {1.f, 1.f, 1.f}, {1, 1, 1});
    scene::MeshEntry& ge = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.35f, 0.4f, 0.25f};
    ge.roughness = 0.95f;
    ge.castShadow = false;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    // near block 25 m away, far block 900 m away (scaled to a similar screen size)
    const fuhgl::math::Vec3 nearP{-3.f, 3.f, -25.f}, farP{120.f, 110.f, -900.f};
    scene::Node& nn = scene.root().createChild("near");
    nn.translation = nearP;
    nn.scale = {3.f, 3.f, 3.f};
    scene::MeshEntry& ne = nn.attach<scene::MeshComponent>().addMesh(&block);
    ne.albedo = {0.3f, 0.3f, 0.3f};
    scene::Node& fn = scene.root().createChild("far");
    fn.translation = farP;
    fn.scale = {110.f, 110.f, 110.f};
    scene::MeshEntry& fe = fn.attach<scene::MeshComponent>().addMesh(&block);
    fe.albedo = {0.3f, 0.3f, 0.3f};
    scene::LightComponent& sun = scene.root().createChild("sun").attach<scene::LightComponent>();
    sun.light = fuhgl::render::Light::directional({-0.3f, -0.9f, -0.3f}, {1.f, 0.97f, 0.92f}, 3.f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 3.f, 10.f};
    cam.fovY = fuhgl::math::radians(60.f);
    cam.yaw = 0.06f;
    cam.pitch = 0.12f;
    cam.farPlane = 5000.f;

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);
    renderer.skyTop = {0.5f, 0.5f, 0.5f}; // neutral gray: the plain sky is not blue
    renderer.skyBottom = {0.5f, 0.5f, 0.5f};

    // --- 1) noon: blue sky, hazy far block, off = plain ---
    const Frame plain = renderFrame(scene, cam, renderer, nullptr, {});
    const Frame atm = renderFrame(scene, cam, renderer, nullptr, [](scene::Effects& e) {
        e.enable(render::Effect::Atmosphere);
        e.params.atmosphereHaze = 2.f;
    });
    const Rgb skyTop = region(atm, 0, H - 12, W, H);
    const Rgb nearB = at(atm, cam, nearP), farB = at(atm, cam, farP);
    const Rgb nearPlain = at(plain, cam, nearP), farPlain = at(plain, cam, farP);
    std::fprintf(stderr, "gl_smoke_atmosphere: sky (%.0f %.0f %.0f) near (%.0f %.0f %.0f) far (%.0f %.0f %.0f)\n",
                 skyTop.r, skyTop.g, skyTop.b, nearB.r, nearB.g, nearB.b, farB.r, farB.g, farB.b);
    if (!(skyTop.b > skyTop.r + 10.f && skyTop.b > skyTop.g)) {
        std::fprintf(stderr, "gl_smoke_atmosphere: sky is not blue\n");
        return 1;
    }
    // aerial perspective: the far block moves toward the sky colour much more than the near one
    const float farShift = dist(farB, farPlain), nearShift = dist(nearB, nearPlain);
    if (!(farB.b > farB.r && dist(farB, skyTop) < dist(nearB, skyTop) && farShift > nearShift)) {
        std::fprintf(stderr, "gl_smoke_atmosphere: no aerial perspective (shift near %.1f far %.1f)\n", nearShift, farShift);
        return 1;
    }
    const Frame atmOff = renderFrame(scene, cam, renderer, nullptr, [](scene::Effects& e) {
        e.params.atmosphereHaze = 3.f; // settings alone change nothing
    });
    if (diffSum(plain, atmOff) != 0) {
        std::fprintf(stderr, "gl_smoke_atmosphere: atmosphere active although off\n");
        return 1;
    }

    // --- 2) low sun: warm light on the ground ---
    {
        // the sun's own contribution on the near block's front face (which faces the low sun):
        // frame with the sun minus frame with a black sun, so the (sky) ambient drops out
        auto groundRatio = [&](bool on) {
            Rgb lit[2];
            for (int k = 0; k < 2; ++k) {
                sun.light = fuhgl::render::Light::directional(fuhgl::math::Vec3{-0.2f, -0.06f, -0.98f},
                                                              {1.f, 0.97f, 0.92f}, k == 0 ? 3.f : 0.f);
                const Frame f = renderFrame(scene, cam, renderer, nullptr, [on](scene::Effects& e) {
                    if (on) e.enable(render::Effect::Atmosphere);
                    e.params.atmosphereAerialStrength = 0.f; // compare the light only
                });
                lit[k] = at(f, cam, nearP + fuhgl::math::Vec3{0.f, 0.f, 3.f});
            }
            const Rgb d{lit[0].r - lit[1].r, lit[0].g - lit[1].g, lit[0].b - lit[1].b};
            std::fprintf(stderr, "  sun share %s (%.1f %.1f %.1f)\n", on ? "on" : "off", d.r, d.g, d.b);
            return (d.r + 1.f) / (d.b + 1.f);
        };
        const float off = groundRatio(false), on = groundRatio(true);
        std::fprintf(stderr, "gl_smoke_atmosphere: low sun r/b off %.2f on %.2f\n", off, on);
        if (!(on > off * 1.25f)) {
            std::fprintf(stderr, "gl_smoke_atmosphere: low sun light is not warmer\n");
            return 1;
        }
        sun.light = fuhgl::render::Light::directional({-0.3f, -0.9f, -0.3f}, {1.f, 0.97f, 0.92f}, 3.f);
    }

    // --- 3) cloud shadows ---
    {
        weather::WeatherSystem wsys;
        weather::WeatherParams wp;
        wp.cloudCoverage = 0.75f;
        wp.cloudDensity = 0.9f;
        wp.windSpeed = 0.f;
        wsys.setParams(wp);
        wsys.setTimeOfDay(12.f);
        auto cloudy = [&](bool shadows) {
            return renderFrame(scene, cam, renderer, &wsys, [shadows](scene::Effects& e) {
                e.enable(render::Effect::Sky);
                if (shadows) e.enable(render::Effect::CloudShadows);
            });
        };
        const Frame noShadow = cloudy(false), shadowed = cloudy(true);
        const Rgb g0 = region(noShadow, 0, 0, W, H / 3), g1 = region(shadowed, 0, 0, W, H / 3);
        std::fprintf(stderr, "gl_smoke_atmosphere: ground without cloud shadows %.1f, with %.1f\n", g0.r + g0.g + g0.b,
                     g1.r + g1.g + g1.b);
        if (!(g1.r + g1.g + g1.b < (g0.r + g0.g + g0.b) * 0.95f)) {
            std::fprintf(stderr, "gl_smoke_atmosphere: cloud shadows did not darken the ground\n");
            return 1;
        }
        const Frame again = renderFrame(scene, cam, renderer, &wsys, [](scene::Effects& e) {
            e.enable(render::Effect::Sky);
            e.params.cloudShadowStrength = 1.f;
        });
        if (diffSum(noShadow, again) != 0) {
            std::fprintf(stderr, "gl_smoke_atmosphere: cloud shadows active although off\n");
            return 1;
        }
    }
    for (render::Effect e : {render::Effect::Atmosphere, render::Effect::CloudShadows}) {
        renderer.setEffectEnabled(e, true);
        const bool on = renderer.effectEnabled(e);
        renderer.setEffectEnabled(e, false);
        if (!on || renderer.effectEnabled(e)) {
            std::fprintf(stderr, "gl_smoke_atmosphere: toggle of '%s' failed\n", render::effectName(e));
            return 1;
        }
    }
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
        std::fprintf(stderr, "gl_smoke_atmosphere: GL error left over\n");
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_atmosphere: OK (GL %d.%d %s)\n", fuhgl::gl::version().major,
                 fuhgl::gl::version().minor, fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
