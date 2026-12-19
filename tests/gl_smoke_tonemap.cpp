// Headless G23 smoke test (label "gl_context"): renders a small HDR scene (bright lamp +
// sun) once per tonemap operator (ACES / Reinhard / Uncharted2 / linear / AgX) and verifies the
// frames differ measurably between operators, that each is in a valid range, and that no GL
// error is left over. P1: eye adaptation evens out a bright and a dim version of the scene,
// the vignette darkens the corners, the film grain adds noise without shifting the mean.
// Skips cleanly with exit code 77 without GL.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"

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
constexpr int W = 256, H = 256;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_tonemap", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_tonemap: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_tonemap: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

std::vector<unsigned char> renderFrame(fuhglgraphics::scene::Scene& scene,
                                       fuhgl::FirstPersonCamera& cam,
                                       fuhglgraphics::render::DeferredRenderer& renderer,
                                       fuhglgraphics::render::TonemapOperator op,
                                       const std::function<void(fuhglgraphics::scene::Effects&)>& fx = {}) {
    using namespace fuhglgraphics;
    for (int i = 0; i < 4; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.enable(render::Effect::Tonemap);
        if (fx) fx(frame.effects); // P1: camera-post effects + their strengths per frame
        frame.effects.applyTo(renderer);
        renderer.tonemapOperator = op;
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
    }
    renderer.output().bind();
    std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::gl::flush();
    return px;
}

long cornerSum(const std::vector<unsigned char>& px) {
    long s = 0;
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 24; ++x)
            for (int c = 0; c < 3; ++c) {
                s += px[(static_cast<std::size_t>(y) * W + x) * 4 + c];
                s += px[(static_cast<std::size_t>(H - 1 - y) * W + (W - 1 - x)) * 4 + c];
            }
    return s;
}

long totalSum(const std::vector<unsigned char>& px) {
    long s = 0;
    for (std::size_t k = 0; k < px.size(); k += 4) s += px[k] + px[k + 1] + px[k + 2];
    return s;
}

long meanDiff(const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
    long d = 0;
    for (std::size_t i = 0; i < a.size(); i += 4)
        d += std::labs((long)a[i] - (long)b[i]) + std::labs((long)a[i + 1] - (long)b[i + 1]) +
             std::labs((long)a[i + 2] - (long)b[i + 2]);
    return d / static_cast<long>(a.size() / 4);
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    scene::Scene scene;
    fuhgl::render::Mesh ground, box, lamp;
    fuhgl::render::shapes::quad(ground, 30.f, {0.35f, 0.34f, 0.31f});
    fuhgl::render::shapes::box(box, {0.8f, 0.8f, 0.8f}, {1, 1, 1});
    fuhgl::render::shapes::box(lamp, {0.25f, 0.25f, 0.25f}, {1, 1, 1});
    scene::Node& g = scene.root().createChild("ground");
    scene::MeshEntry& ge = g.attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.35f, 0.34f, 0.31f};
    ge.roughness = 0.95f;
    ge.castShadow = false;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    scene::Node& cn = scene.root().createChild("crate");
    cn.translation = {0.f, 0.8f, -3.f};
    scene::MeshEntry& ce = cn.attach<scene::MeshComponent>().addMesh(&box);
    ce.albedo = {0.8f, 0.4f, 0.2f};
    ce.roughness = 0.6f;
    // HDR lamp: strong emissive -> different operators show different highlight rolloff
    scene::Node& ln = scene.root().createChild("lamp");
    ln.translation = {1.5f, 1.2f, -4.f};
    scene::MeshEntry& le = ln.attach<scene::MeshComponent>().addMesh(&lamp);
    le.emissive = {12.f, 8.f, 2.f};
    le.castShadow = false;
    scene::LightComponent& sun = scene.root().createChild("sun").attach<scene::LightComponent>();
    sun.light = fuhgl::render::Light::directional({-0.5f, -0.7f, -0.4f}, {1.f, 0.92f, 0.78f}, 3.f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 2.f, 6.f};
    cam.fovY = fuhgl::math::radians(55.f);
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(fuhgl::math::Vec3{0.f, 0.8f, -1.f} - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);
    renderer.skyTop = {0.16f, 0.32f, 0.64f};
    renderer.skyBottom = {0.88f, 0.84f, 0.74f};
    renderer.exposure = 1.2f;

    constexpr int kOps = 5;
    const render::TonemapOperator ops[kOps] = {render::TonemapOperator::Aces, render::TonemapOperator::Reinhard,
                                               render::TonemapOperator::Uncharted2, render::TonemapOperator::Linear,
                                               render::TonemapOperator::Agx};
    std::vector<unsigned char> frames[kOps];
    long sum[kOps] = {0, 0, 0, 0, 0};
    for (int i = 0; i < kOps; ++i) {
        frames[i] = renderFrame(scene, cam, renderer, ops[i]);
        for (std::size_t k = 0; k < frames[i].size(); k += 4)
            sum[i] += frames[i][k] + frames[i][k + 1] + frames[i][k + 2];
        std::fprintf(stderr, "gl_smoke_tonemap: op=%s sum=%ld\n", render::tonemapOperatorName(ops[i]), sum[i]);
        if (sum[i] < 1000) {
            std::fprintf(stderr, "gl_smoke_tonemap: frame for op %d too dark\n", i);
            return 1;
        }
    }
    for (int i = 0; i < kOps; ++i)
        for (int j = i + 1; j < kOps; ++j) {
            const long d = meanDiff(frames[i], frames[j]);
            std::fprintf(stderr, "gl_smoke_tonemap: |%s - %s| = %ld\n",
                         render::tonemapOperatorName(ops[i]), render::tonemapOperatorName(ops[j]), d);
            if (d < 20) {
                std::fprintf(stderr, "gl_smoke_tonemap: operators %d/%d nearly identical (%ld)\n", i, j, d);
                return 1;
            }
        }
    // --- P1 eye adaptation: a dim scene comes out much closer to the bright one ---
    {
        const render::TonemapOperator op = render::TonemapOperator::Aces;
        renderer.exposure = 1.f;
        auto frameAt = [&](float sunIntensity, float lampScale, bool ae) {
            sun.light.intensity = sunIntensity;
            le.emissive = fuhgl::math::Vec3{12.f, 8.f, 2.f} * lampScale;
            renderer.autoExposure.deltaTime = 10.f; // converge within the 4 frames of renderFrame
            const float skyScale = sunIntensity / 3.f;
            renderer.skyTop = fuhgl::math::Vec3{0.16f, 0.32f, 0.64f} * skyScale;
            renderer.skyBottom = fuhgl::math::Vec3{0.88f, 0.84f, 0.74f} * skyScale;
            return totalSum(renderFrame(scene, cam, renderer, op, [ae](scene::Effects& e) {
                if (ae) e.enable(render::Effect::AutoExposure);
            }));
        };
        const long brightOff = frameAt(3.f, 1.f, false), dimOff = frameAt(0.15f, 0.05f, false);
        const long brightOn = frameAt(3.f, 1.f, true), dimOn = frameAt(0.15f, 0.05f, true);
        const double ratioOff = static_cast<double>(dimOff) / static_cast<double>(brightOff);
        const double ratioOn = static_cast<double>(dimOn) / static_cast<double>(brightOn);
        std::fprintf(stderr, "gl_smoke_tonemap: auto exposure dim/bright off=%.3f on=%.3f\n", ratioOff, ratioOn);
        if (!(ratioOn > ratioOff + 0.25) || ratioOn < 0.5) {
            std::fprintf(stderr, "gl_smoke_tonemap: auto exposure did not adapt\n");
            return 1;
        }
        sun.light.intensity = 3.f;
        le.emissive = {12.f, 8.f, 2.f};
        renderer.skyTop = {0.16f, 0.32f, 0.64f};
        renderer.skyBottom = {0.88f, 0.84f, 0.74f};
        renderer.exposure = 1.2f;
    }
    // --- P1 vignette darkens the corners, film grain adds noise but keeps the mean ---
    {
        const auto plain = renderFrame(scene, cam, renderer, render::TonemapOperator::Agx);
        const auto vig = renderFrame(scene, cam, renderer, render::TonemapOperator::Agx, [](scene::Effects& e) {
            e.enable(render::Effect::Vignette);
            e.params.vignette = 0.8f;
        });
        const auto grain = renderFrame(scene, cam, renderer, render::TonemapOperator::Agx, [](scene::Effects& e) {
            e.enable(render::Effect::FilmGrain);
            e.params.filmGrain = 0.06f;
        });
        // strengths set but effects switched off: identical to the plain frame
        const auto off = renderFrame(scene, cam, renderer, render::TonemapOperator::Agx, [](scene::Effects& e) {
            e.params.vignette = 0.8f;
            e.params.filmGrain = 0.06f;
        });
        if (meanDiff(plain, off) != 0 || cornerSum(plain) != cornerSum(off)) {
            std::fprintf(stderr, "gl_smoke_tonemap: vignette/grain active although switched off\n");
            return 1;
        }
        // direct renderer toggle (no scene): on, then off again
        for (render::Effect e : {render::Effect::AutoExposure, render::Effect::Vignette, render::Effect::FilmGrain}) {
            renderer.setEffectEnabled(e, true);
            const bool on = renderer.effectEnabled(e);
            renderer.setEffectEnabled(e, false);
            if (!on || renderer.effectEnabled(e)) {
                std::fprintf(stderr, "gl_smoke_tonemap: toggle of '%s' failed\n", render::effectName(e));
                return 1;
            }
        }
        const long c0 = cornerSum(plain), c1 = cornerSum(vig);
        const long d = meanDiff(plain, grain);
        const double meanShift = std::fabs(static_cast<double>(totalSum(grain) - totalSum(plain))) /
                                 static_cast<double>(W * H * 3);
        std::fprintf(stderr, "gl_smoke_tonemap: corners %ld -> %ld, grain diff %ld, mean shift %.2f\n", c0, c1, d,
                     meanShift);
        if (!(c1 < c0 * 0.6)) {
            std::fprintf(stderr, "gl_smoke_tonemap: vignette did not darken the corners\n");
            return 1;
        }
        if (d < 2 || meanShift > 1.5) {
            std::fprintf(stderr, "gl_smoke_tonemap: film grain missing or biased\n");
            return 1;
        }
    }
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
        std::fprintf(stderr, "gl_smoke_tonemap: GL error left over\n");
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_tonemap: OK (GL %d.%d %s)\n", fuhgl::gl::version().major,
                 fuhgl::gl::version().minor, fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
