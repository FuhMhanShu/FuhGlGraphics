// Headless smoke test (label "gl_context") for the shared temporal state of the deferred
// renderer: TAA accumulates history on a static camera, a camera cut (teleport) is detected
// automatically and drops the history - the first frame after the cut is then identical to
// the first frame of a fresh renderer (no ghosting), while with detection off the old image
// bleeds in. Skips (77) without a GL >= 3.3 context.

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
int failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_temporal: FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("gl_smoke_temporal", 64, 64) || !fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_temporal: no GL >= 3.3 context - SKIP\n");
        return kSkip;
    }
    const int W = 160, H = 90;

    fuhgl::render::Mesh box;
    fuhgl::render::shapes::box(box, {1.f, 1.f, 1.f}, {1.f, 1.f, 1.f});
    fuhgl::render::Material red = fuhgl::render::materials::pbr({0.9f, 0.1f, 0.1f}, 0.f, 0.6f);
    fuhgl::render::Material green = fuhgl::render::materials::pbr({0.1f, 0.9f, 0.1f}, 0.f, 0.6f);
    fuhgl::FirstPersonCamera cam;
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.width = W;
    scene.height = H;
    scene.aspect = static_cast<float>(W) / H;
    scene.lights = {fuhgl::render::Light::directional({0.3f, -1.f, -0.5f}, {1.f, 1.f, 1.f}, 2.f)};

    auto grab = [&](DeferredRenderer& r) {
        std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
        r.output().bind();
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
        return px;
    };
    auto meanDiff = [](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
        double sum = 0;
        for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
        return sum / static_cast<double>(a.size());
    };
    auto poseA = [&] { // red box in front of the camera at the origin
        cam.position = {0.f, 0.f, 4.f};
        scene.items = {{&box, &red, fuhgl::math::Mat4{}}};
    };
    auto poseB = [&] { // far away: green box seen from 400 units away on the x axis
        cam.position = {400.f, 0.f, 4.f};
        scene.items = {{&box, &green, fuhgl::math::translate({400.f, 0.f, 0.f})}};
    };

    DeferredRenderer r;
    if (!r.create(W, H, 0)) return 1;
    poseA();
    for (int i = 0; i < 8; ++i) r.render(scene);
    expect(r.temporal().valid() && r.temporal().frameIndex() == 8, "TAA accumulates history on a static camera");
    expect(r.temporal().resetCount(TemporalReset::CameraCut) == 0, "no cut while the camera is static");

    // fresh reference: first frame of a new renderer at pose B
    DeferredRenderer fresh;
    if (!fresh.create(W, H, 0)) return 1;
    poseB();
    fresh.render(scene);
    const auto freshB = grab(fresh);

    // teleport with detection on: history dropped, first frame == fresh first frame
    r.render(scene);
    const auto cutB = grab(r);
    expect(r.temporal().resetCount(TemporalReset::CameraCut) == 1 && r.temporal().lastReset() == TemporalReset::CameraCut,
           "teleport detected as camera cut");
    expect(r.temporal().frameIndex() == 1, "history restarted at the cut");
    const double d = meanDiff(cutB, freshB);
    std::fprintf(stderr, "gl_smoke_temporal: after the cut vs fresh renderer: mean diff %.4f\n", d);
    expect(d < 0.01, "first frame after the cut equals a fresh first frame (no ghosting)");

    // same teleport with detection off: the old image ghosts in
    DeferredRenderer ghost;
    if (!ghost.create(W, H, 0)) return 1;
    ghost.temporalConfig.detectCuts = false;
    poseA();
    for (int i = 0; i < 8; ++i) ghost.render(scene);
    poseB();
    ghost.render(scene);
    const auto ghostB = grab(ghost);
    const double dg = meanDiff(ghostB, freshB);
    std::fprintf(stderr, "gl_smoke_temporal: detection off vs fresh: mean diff %.4f (ghosting)\n", dg);
    expect(ghost.temporal().resetCount(TemporalReset::CameraCut) == 0, "no cut counted with detection off");
    expect(dg > d + 0.05, "without cut detection the previous image bleeds into the new frame");

    // a striped figure in front of a following camera: the ground runs through below, the figure keeps its place in
    // the picture. As a mover it looks as if everything stood still, else its own stripes and the ground mix in.
    {
        const int bars = 9;
        std::vector<const void*> keys;
        int who[bars] = {};
        for (int& w : who) keys.push_back(&w);
        keys.resize(bars + 37, nullptr);
        const auto centre = [&](bool told, float step) {
            DeferredRenderer d;
            std::vector<unsigned char> cut;
            if (!d.create(W, H, 0)) return cut;
            if (told) d.setMovers(&keys);
            for (int n = 0; n <= 24; ++n) {
                const float x = 1.f + static_cast<float>(n - 24) * step;
                cam.position = {x, 0.f, 6.f};
                scene.items.clear();
                for (int i = 0; i < bars; ++i)
                    scene.items.push_back({&box, i % 2 ? &green : &red, fuhgl::math::translate({x + static_cast<float>(i - bars / 2) * 0.24f, 0.f, 0.f}) * fuhgl::math::scale({0.24f, 2.f, 0.2f})});
                for (int i = -12; i <= 24; ++i)
                    scene.items.push_back({&box, i % 2 ? &green : &red, fuhgl::math::translate({static_cast<float>(i) * 0.5f, 0.f, -3.f}) * fuhgl::math::scale({0.5f, 4.f, 0.1f})});
                d.render(scene);
            }
            const auto px = grab(d);
            for (int y = H / 2 - 8; y < H / 2 + 8; ++y)
                for (int x = W / 2 - 8; x < W / 2 + 8; ++x)
                    for (int c = 0; c < 3; ++c) cut.push_back(px[static_cast<std::size_t>((y * W + x) * 4 + c)]);
            return cut;
        };
        const auto still = centre(false, 0.f);
        const double blind = meanDiff(centre(false, 0.07f), still), told = meanDiff(centre(true, 0.07f), still);
        std::fprintf(stderr, "gl_smoke_temporal: walking figure, off by %.3f as scenery, %.3f as a mover\n", blind, told);
        expect(told < blind * 0.6, "a mover keeps its own picture");
    }

    // manual reset + resize are counted
    r.resetTemporalHistory();
    expect(r.temporal().resetCount(TemporalReset::Manual) == 1 && !r.temporal().valid(), "manual reset");
    r.render(scene);
    r.resize(W + 8, H + 4);
    expect(r.temporal().resetCount(TemporalReset::Resize) >= 1 && !r.temporal().valid(), "resize drops the history");

    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_temporal: ok\n");
    return 0;
}
