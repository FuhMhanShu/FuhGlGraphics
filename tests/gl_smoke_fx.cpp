// Headless G44/G45 smoke test (label "gl_context"): a dark room (floor + back wall + a
// checker-like box) rendered through the G3 DeferredRenderer with
//   1) Effect::Fire on vs off  -> the fire region gets much brighter and warm (R > B),
//   2) Effect::HeatHaze (exaggerated) on vs off -> the background behind the plume moves,
//      but pixels far away from the plume stay identical,
//   3) Effect::Glass with a crystal ball in front of the box -> the ball region changes,
//      the rest of the frame stays identical (glass leaves the G-buffer alone),
// and (4) the G43 sea-state water pass renders without GL errors.
// Skips cleanly with exit code 77 when no GL >= 3.3 context is available.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 192, H = 192;
using fuhgl::math::Vec3;
namespace fr = fuhglgraphics::render;

std::vector<unsigned char> readOutput(fr::DeferredRenderer& renderer) {
    renderer.output().bind();
    std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::gl::flush();
    return px;
}

// summed abs RGB difference inside [x0,x1) x [y0,y1)
long diffRegion(const std::vector<unsigned char>& a, const std::vector<unsigned char>& b, int x0, int y0, int x1,
                int y1) {
    long s = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4;
            for (int c = 0; c < 3; ++c) s += std::abs(static_cast<int>(a[i + c]) - static_cast<int>(b[i + c]));
        }
    return s;
}

void sumRegion(const std::vector<unsigned char>& a, int x0, int y0, int x1, int y1, long& r, long& g, long& b) {
    r = g = b = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4;
            r += a[i];
            g += a[i + 1];
            b += a[i + 2];
        }
}

} // namespace

int main() {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#endif
    fuhgl::Window window;
    if (!window.create("gl_smoke_fx", 64, 64) || !fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_fx: no GL >= 3.3 context — SKIP\n");
        return kSkip;
    }
    fr::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) {
        std::fprintf(stderr, "gl_smoke_fx: renderer create failed\n");
        return 1;
    }
    renderer.setEffectEnabled(fr::Effect::Taa, false);
    renderer.skyTop = renderer.skyBottom = {0.02f, 0.02f, 0.03f};

    fuhgl::render::Mesh floor, wall, box;
    fuhgl::render::shapes::quad(floor, 10.f, {0.4f, 0.4f, 0.4f});
    fuhgl::render::shapes::quad(wall, 10.f, {0.5f, 0.5f, 0.55f});
    fuhgl::render::shapes::box(box, {0.4f, 0.4f, 0.4f}, {0.2f, 0.6f, 0.9f});
    fuhgl::render::Material grey = fuhgl::render::materials::pbr({0.5f, 0.5f, 0.5f}, 0.f, 0.8f);
    fuhgl::render::Material blue = fuhgl::render::materials::pbr({0.2f, 0.5f, 0.9f}, 0.f, 0.5f);
    fuhgl::render::Mesh ball = fuhgl::render::makeSphere(0.45f)->buildMesh(40, {1.f, 1.f, 1.f});

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 1.f, 5.f};
    cam.fovY = fuhgl::math::radians(50.f);
    cam.yaw = 0.f;
    cam.pitch = 0.f;
    fuhgl::render::SceneView view;
    view.camera = &cam;
    view.width = W;
    view.height = H;
    view.aspect = 1.f;
    view.items.push_back({&floor, &grey, fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f)});
    view.items.push_back({&wall, &grey, fuhgl::math::translate({0.f, 0.f, -3.f})});
    view.items.push_back({&box, &blue, fuhgl::math::translate({-1.2f, 1.f, -1.5f})});
    view.lights.push_back(fuhgl::render::Light::point({0.f, 2.5f, 2.f}, {1.f, 1.f, 1.f}, 6.f, 12.f));
    view.ambient = {0.05f, 0.05f, 0.05f};

    // --- 1) fire on vs off ---
    std::vector<fr::FireSource> fires(1);
    fires[0].position = {0.6f, 0.f, -0.5f};
    fires[0].radius = 0.3f;
    fires[0].height = 1.0f;
    fires[0].time = 0.7f;
    renderer.setFires(&fires);
    renderer.render(view);
    const auto off = readOutput(renderer);
    renderer.setEffectEnabled(fr::Effect::Fire, true);
    renderer.render(view);
    const auto fire = readOutput(renderer);
    // fire region: right of center, lower half (GL rows start at the bottom)
    long r0, g0, b0, r1, g1, b1;
    sumRegion(off, W / 2, H / 4, W / 2 + W / 4, H / 2 + H / 8, r0, g0, b0);
    sumRegion(fire, W / 2, H / 4, W / 2 + W / 4, H / 2 + H / 8, r1, g1, b1);
    std::fprintf(stderr, "gl_smoke_fx: fire region R %ld -> %ld, B %ld -> %ld\n", r0, r1, b0, b1);
    if (r1 < r0 + 1000 || (r1 - r0) < 2 * (b1 - b0)) {
        std::fprintf(stderr, "gl_smoke_fx: fire not visible / not warm\n");
        return 1;
    }

    // --- 2) heat haze (exaggerated so the deflection spans pixels) ---
    fires[0].visible = false; // plume only: isolates the haze
    fires[0].hazeStrength = 120.f;
    fires[0].eddyScale = 0.12f;
    renderer.setEffectEnabled(fr::Effect::Fire, false);
    renderer.render(view);
    const auto noHaze = readOutput(renderer);
    renderer.setEffectEnabled(fr::Effect::HeatHaze, true);
    renderer.render(view);
    const auto haze = readOutput(renderer);
    const long hazeDiff = diffRegion(noHaze, haze, 0, 0, W, H);
    const long farDiff = diffRegion(noHaze, haze, 0, 0, W / 6, H); // far left strip: no plume
    std::fprintf(stderr, "gl_smoke_fx: haze diff total %ld, far strip %ld\n", hazeDiff, farDiff);
    if (hazeDiff < 300 || farDiff * 100 > hazeDiff) {
        std::fprintf(stderr, "gl_smoke_fx: heat haze missing or leaking outside the plume\n");
        return 1;
    }
    renderer.setEffectEnabled(fr::Effect::HeatHaze, false);
    renderer.setFires(nullptr);

    // --- 3) glass ball in front of the box ---
    std::vector<fr::GlassItem> glass(1);
    glass[0].mesh = &ball;
    glass[0].model = fuhgl::math::translate({-1.f, 1.f, 0.5f});
    glass[0].material = fr::crystalGlass();
    glass[0].material.thickness = 0.9f;
    renderer.render(view);
    const auto noGlass = readOutput(renderer);
    renderer.setGlass(&glass);
    renderer.setEffectEnabled(fr::Effect::Glass, true);
    renderer.render(view);
    const auto withGlass = readOutput(renderer);
    renderer.setGlass(nullptr);
    const long ballDiff = diffRegion(noGlass, withGlass, W / 8, H / 3, W / 2, H - H / 6);
    const long rightDiff = diffRegion(noGlass, withGlass, W - W / 4, 0, W, H);
    std::fprintf(stderr, "gl_smoke_fx: glass diff ball %ld, right side %ld\n", ballDiff, rightDiff);
    if (ballDiff < 500 || rightDiff * 100 > ballDiff) {
        std::fprintf(stderr, "gl_smoke_fx: glass not rendered or leaking\n");
        return 1;
    }

    // --- 4) sea state water renders ---
    fuhglgraphics::water::WaterSurface sea;
    if (!sea.create(48, 20.f)) return 1;
    fuhglgraphics::water::SeaState ss;
    ss.windSpeed = fuhglgraphics::water::beaufortToWindSpeed(7.f);
    fuhglgraphics::water::applySeaState(sea, ss, 32);
    view.items.push_back({&sea.mesh(), nullptr, fuhgl::math::translate({0.f, 0.3f, 0.f})});
    renderer.setEffectEnabled(fr::Effect::Water, true);
    renderer.render(view, nullptr, nullptr, nullptr, nullptr, nullptr, &sea);
    const auto seaPx = readOutput(renderer);
    if (diffRegion(withGlass, seaPx, 0, 0, W, H / 3) < 500) {
        std::fprintf(stderr, "gl_smoke_fx: sea-state water not visible\n");
        return 1;
    }
    const unsigned err = static_cast<unsigned>(fuhgl::gl::functions().glGetError());
    if (err != 0) {
        std::fprintf(stderr, "gl_smoke_fx: GL error 0x%x\n", err);
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_fx: OK (GL %d.%d %s)\n", fuhgl::gl::version().major, fuhgl::gl::version().minor,
                 fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
