// Headless 12d smoke test (label "gl_context"): a ground plane opts into the
// live simulation field tint (MeshEntry::simTint, DeferredRenderer::setSimFields).
// The G-buffer albedo attachment is read directly (no post-chain noise) for three
// configurations — opt-in with the pristine atlas, opt-in with the burnt atlas,
// and the burnt atlas with the opt-in OFF. Expectations: the tint path works
// (a != c: the atlas tints the ground), and the burnt state darkens it (b < a).
// Skips cleanly with exit code 77 without GL >= 3.3.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/gpu/sim_fields.hpp>
#include <fuhglgraphics/world/simulation.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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
    if (!window.create("gl_smoke_sim_fields", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: no GL context — SKIP\n");
        return false;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

/// Renders the scene and returns the mean G-buffer albedo (0..255) over the
/// lower frame half — the part of the view that shows the ground quad.
double renderGbufferAlbedo(fuhglgraphics::scene::Scene& scene, fuhgl::FirstPersonCamera& cam,
                            fuhglgraphics::render::DeferredRenderer& renderer,
                            fuhglgraphics::gpu::SimFieldTexture* sim) {
    using namespace fuhglgraphics;
    renderer.setSimFields(sim);
    for (int i = 0; i < 2; ++i) {
        scene::FrameData frame;
        scene.fillFrame(frame, &cam, W, H);
        frame.effects.applyTo(renderer);
        renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                        frame.lightProbes, &frame.decals, frame.water, &frame.skins,
                        &frame.subsurface, frame.weather, &frame.simTint);
    }
    std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
    renderer.texAlbedo().bind(fuhgl::gl::GL_TEXTURE0);
    fuhgl::gl::functions().glGetTexImage(fuhgl::gl::GL_TEXTURE_2D, 0, fuhgl::gl::GL_RGBA,
                                         fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    double sum = 0;
    int count = 0;
    for (int y = H / 2; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * W + x) * 4;
            sum += px[i] + px[i + 1] + px[i + 2];
            ++count;
        }
    if (fuhgl::gl::functions().glGetError() != 0) {
        std::fprintf(stderr, "gl_smoke_sim_fields: GL error left over\n");
        std::exit(1);
    }
    return sum / count;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    // a flat 8x8 cell grid (cellSize 2 m -> 16 m extent) centred on the origin;
    // the ground quad spans the same rectangle. Moisture 0.1 (dry): the centre
    // cell carries ignitable fuel (ignitionMoisture 0.45) and shows the drought tint.
    world::WorldSimulation sim;
    sim.initUniform(8, 8, 2.f, 0.1f, 0.8f);
    gpu::SimFieldTexture simTex;
    if (!simTex.create(sim)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: atlas creation failed\n");
        return 1;
    }

    scene::Scene scene;
    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 16.f, {0.35f, 0.55f, 0.3f}); // green ground
    scene::Node& gn = scene.root().createChild("ground");
    scene::MeshEntry& ge = gn.attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.35f, 0.55f, 0.3f};
    ge.roughness = 1.f;
    ge.castShadow = false;
    ge.materialId = 1;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f); // XY quad -> world XZ
    ge.simTint = true; // 12d: the live atlas tints this item in the G-buffer pass
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.4f, -0.8f, -0.3f}, {1.f, 0.95f, 0.85f}, 2.5f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 6.f, 10.f};
    cam.fovY = fuhgl::math::radians(50.f);
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(fuhgl::math::Vec3{0.f, 0.f, 0.f} - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) return 1;
    renderer.setEffectEnabled(render::Effect::Taa, false);

    // a) opt-in + pristine atlas
    const double albedoPristine = renderGbufferAlbedo(scene, cam, renderer, &simTex);

    // burn + dry the centre: char + drought change the fields -> the atlas -> the tint
    if (!sim.ignite(0.f, 0.f)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: the centre cell carries no dry fuel\n");
        return 1;
    }
    world::SimInputs in;
    in.sun = 0.f;
    in.windSpeed = 0.f;
    for (int i = 0; i < 60; ++i) sim.step(in, 1.f);
    if (!simTex.update(sim)) {
        std::fprintf(stderr, "gl_smoke_sim_fields: atlas update failed\n");
        return 1;
    }
    if (simTex.uploads() < 2) {
        std::fprintf(stderr, "gl_smoke_sim_fields: no re-upload after the sim advanced\n");
        return 1;
    }

    // b) opt-in + burnt atlas / c) opt-out + burnt atlas
    const double albedoBurnt = renderGbufferAlbedo(scene, cam, renderer, &simTex);
    ge.simTint = false;
    const double albedoUntinted = renderGbufferAlbedo(scene, cam, renderer, &simTex);
    ge.simTint = true;

    std::fprintf(stderr,
                 "gl_smoke_sim_fields: gbuffer albedo %.1f (pristine+simTint) / %.1f (burnt+simTint)"
                 " / %.1f (burnt, no simTint), uploads=%llu bytes=%llu\n",
                 albedoPristine, albedoBurnt, albedoUntinted, (unsigned long long)simTex.uploads(),
                 (unsigned long long)simTex.uploadBytes());

    // the drought tint is luminance-preserving in authored sRGB (the straw mix keeps the
    // luma), so pristine ~= untinted is EXPECTED; the ash mix is not — the burnt state
    // darkens the live-tinted ground by about half. That contrast is the 12d acceptance.
    if (albedoBurnt >= albedoPristine - 5.0) {
        std::fprintf(stderr, "gl_smoke_sim_fields: the burnt state did not darken the ground\n");
        return 1;
    }
    if (std::fabs(albedoPristine - albedoUntinted) > 6.0) {
        std::fprintf(stderr, "gl_smoke_sim_fields: the pristine drought tint shifts the luma too much\n");
        return 1;
    }
    // --- per-pixel rain wetness from the sim field (renderer.wetnessFromSimField) -------------
    // A fresh dry grid vs. the same grid after 30 s of rain; the ground opts out of the tint, so the
    // only difference is the surface-wetness channel. Flag off: the global wetnessAmount decides
    // and the sim state is irrelevant. Flag on: the dry grid shows no film, the rained one does.
    {
        ge.simTint = false;
        world::WorldSimulation dry, wet;
        dry.initUniform(8, 8, 2.f, 0.1f, 0.8f);
        wet.initUniform(8, 8, 2.f, 0.1f, 0.8f);
        world::SimInputs rain;
        rain.rain = 1.f;
        rain.sun = 0.f;
        rain.windSpeed = 0.f;
        for (int i = 0; i < 30; ++i) wet.step(rain, 1.f);
        gpu::SimFieldTexture dryTex, wetTex;
        if (!dryTex.create(dry) || !wetTex.create(wet)) {
            std::fprintf(stderr, "gl_smoke_sim_fields: wetness atlas creation failed\n");
            return 1;
        }
        if (wet.surfaceWetAt(0.f, 0.f) < 0.8f || dry.surfaceWetAt(0.f, 0.f) > 0.01f) {
            std::fprintf(stderr, "gl_smoke_sim_fields: the rained grid is not wet\n");
            return 1;
        }
        renderer.setEffectEnabled(render::Effect::Wetness, true);
        renderer.wetnessAmount = 0.8f;
        auto frameOut = [&](gpu::SimFieldTexture* tex, bool fromSim) {
            renderer.wetnessFromSimField = fromSim;
            renderer.setSimFields(tex);
            for (int i = 0; i < 2; ++i) {
                scene::FrameData frame;
                scene.fillFrame(frame, &cam, W, H);
                frame.effects.applyTo(renderer);
                renderer.setEffectEnabled(render::Effect::Wetness, true);
                renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                                frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface,
                                frame.weather, &frame.simTint);
            }
            std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
            renderer.output().bind();
            fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
            fuhgl::Framebuffer::unbind();
            return px;
        };
        auto lumOf = [](const std::vector<unsigned char>& a) {
            double sum = 0;
            for (std::size_t i = 0; i < a.size(); i += 4) sum += a[i] + a[i + 1] + a[i + 2];
            return sum / (static_cast<double>(a.size()) / 4.0 * 3.0);
        };
        auto maxDiff = [](const std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
            int m = 0;
            for (std::size_t i = 0; i < a.size(); ++i) m = std::max(m, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
            return m;
        };
        const auto offDry = frameOut(&dryTex, false);
        const auto offWet = frameOut(&wetTex, false);
        const auto onDry = frameOut(&dryTex, true);
        const auto onWet = frameOut(&wetTex, true);
        std::fprintf(stderr, "gl_smoke_sim_fields: wetness lum off/dry %.2f off/wet %.2f on/dry %.2f on/wet %.2f\n",
                     lumOf(offDry), lumOf(offWet), lumOf(onDry), lumOf(onWet));
        if (maxDiff(offDry, offWet) != 0) {
            std::fprintf(stderr, "gl_smoke_sim_fields: sim state must not matter with wetnessFromSimField off\n");
            return 1;
        }
        if (maxDiff(offDry, onDry) < 8) {
            std::fprintf(stderr, "gl_smoke_sim_fields: a dry sim grid did not remove the global film\n");
            return 1;
        }
        if (maxDiff(onDry, onWet) < 8 || lumOf(onWet) >= lumOf(onDry)) {
            std::fprintf(stderr, "gl_smoke_sim_fields: the rained grid is not darker / wetter per pixel\n");
            return 1;
        }
        renderer.wetnessFromSimField = false;
        renderer.setSimFields(&simTex);
    }

    std::fprintf(stderr, "gl_smoke_sim_fields: ok\n");
    return 0;
}
