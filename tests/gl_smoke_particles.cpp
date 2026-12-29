// Headless G5 smoke test (label "gl_context"): creates a particles::ParticleSystem on the
// GL context (compute path on GL >= 4.3, CPU fallback below), updates it, and renders it
// through the G3 DeferredRenderer's "particles" post pass on a small G9 scene. Verifies:
// alive particles > 0, the gpu() flag matches the GL version, the rendered frame is
// brighter with particles than without, and no GL error occurs.
// Skips cleanly with exit code 77 when no GL >= 3.3 context is available.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include "../examples/screenshot/png_writer.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include "test_framework.hpp"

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
    if (!window.create("gl_smoke_particles", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_particles: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_particles: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;
    const bool expectGpu = fuhgl::gl::version().atLeast(4, 3);

    // --- particle system ---
    particles::EmitterConfig cfg;
    cfg.position = {0.f, 1.f, 0.f};
    cfg.direction = {0.f, 1.f, 0.f};
    cfg.speed = 1.5f;
    cfg.spread = 0.3f;
    cfg.rate = 400.f;
    cfg.lifetime = 2.f;
    cfg.size = 0.25f;
    cfg.color = {1.f, 0.6f, 0.2f};
    cfg.alpha = 0.8f;
    cfg.blend = particles::BlendMode::Additive;
    particles::ParticleSystem ps;
    if (!ps.create(4096, cfg)) {
        std::fprintf(stderr, "gl_smoke_particles: FAIL (create)\n");
        return 1;
    }
    std::fprintf(stderr, "gl_smoke_particles: gpu=%d (GL %d.%d)\n", ps.gpu() ? 1 : 0, fuhgl::gl::version().major,
                 fuhgl::gl::version().minor);
    CHECK(ps.gpu() == expectGpu);
    for (int i = 0; i < 30; ++i) ps.update(1.f / 30.f); // simulate 1 s
    const int alive = ps.aliveCount();
    std::fprintf(stderr, "gl_smoke_particles: alive=%d\n", alive);
    CHECK(alive > 50);

    // --- small G9 scene: ground + sun + camera + the emitter ---
    scene::Scene scene;
    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 10.f, {0.3f, 0.3f, 0.32f});
    scene::Node& groundNode = scene.root().createChild("ground");
    scene::MeshEntry& ge = groundNode.attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.3f, 0.3f, 0.32f};
    ge.castShadow = false;
    ge.materialId = 1;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);

    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 2.5f, 6.f};
    cam.fovY = fuhgl::math::radians(55.f);
    const fuhgl::math::Vec3 target{0.f, 1.2f, 0.f};
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(target - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.3f, -1.f, -0.4f}, {1.f, 0.9f, 0.8f}, 2.f);

    scene::Node& emitterNode = scene.root().createChild("fire");
    scene::ParticleEmitterComponent& emitter = emitterNode.attach<scene::ParticleEmitterComponent>();
    emitter.config = cfg;
    emitter.system = std::move(ps); // move the created system into the component
    if (!emitter.system.isReady()) {
        std::fprintf(stderr, "gl_smoke_particles: FAIL (emitter system not ready)\n");
        return 1;
    }
    emitter.system.setEmitter(cfg);
    for (int i = 0; i < 30; ++i) emitter.system.update(1.f / 30.f);

    scene.root().effects.enable(render::Effect::Tonemap);
    scene.root().effects.enable(render::Effect::Particles);

    render::DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) {
        std::fprintf(stderr, "gl_smoke_particles: renderer create failed\n");
        return 1;
    }
    renderer.setEffectEnabled(render::Effect::Taa, false);

    auto renderFrame = [&](bool withParticles) {
        scene::FrameData frame;
        scene.fillFrame(frame, nullptr, W, H);
        frame.effects.applyTo(renderer);
        std::vector<const particles::ParticleSystem*> systems;
        if (withParticles) systems.push_back(&emitter.system);
        for (int i = 0; i < 2; ++i)
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow,
                            withParticles ? &systems : nullptr);
        fuhgl::gl::flush();
        renderer.output().bind();
        std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        return px;
    };

    const std::vector<unsigned char> without = renderFrame(false);
    const std::vector<unsigned char> with = renderFrame(true);
    if (fuhgl::gl::lastError() != fuhgl::gl::Error::NoError) {
        std::fprintf(stderr, "gl_smoke_particles: FAIL (GL error)\n");
        return 1;
    }
    // the emitter sits at the frame center — with particles the center must be brighter
    long sumWithout = 0, sumWith = 0;
    for (int y = H / 2 - 20; y < H / 2 + 20; ++y)
        for (int x = W / 2 - 20; x < W / 2 + 20; ++x) {
            const std::size_t o = (static_cast<std::size_t>(y) * W + x) * 4;
            sumWithout += without[o] + without[o + 1] + without[o + 2];
            sumWith += with[o] + with[o + 1] + with[o + 2];
        }
    std::fprintf(stderr, "gl_smoke_particles: center sum without=%ld with=%ld\n", sumWithout, sumWith);
    CHECK(sumWith > sumWithout + 400);

    // The deferred billboard uses the same optional lifetime curve. Hide
    // every live particle (without changing its count or time), then restore
    // the default factor. A nonconstant curve must change the actual frame.
    const int liveBefore = emitter.system.aliveCount();
    const float timeBefore = emitter.system.time();
    auto visual = cfg;
    CHECK(visual.sizeOverLife.setKeys({{0.f, 0.f}, {1.f, 0.f}}));
    emitter.system.setEmitter(visual);
    const auto hidden = renderFrame(true);
    CHECK(hidden == without);
    CHECK(visual.sizeOverLife.setKeys({{0.f, 0.f}, {1.f, 1.f}}));
    emitter.system.setEmitter(visual);
    const auto scaled = renderFrame(true);
    CHECK(scaled != with && scaled != hidden);
    emitter.system.setEmitter(cfg);
    CHECK(renderFrame(true) == with);
    CHECK(emitter.system.aliveCount() == liveBefore && emitter.system.time() == timeBefore);
    CHECK(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError);

    // Alpha over age is independent of size and uses the same deferred
    // billboard, including soft depth fade. Restore empty curves after each.
    visual = cfg;
    CHECK(visual.alphaOverLife.setKeys({{0.f, 0.f}, {1.f, 0.f}}));
    emitter.system.setEmitter(visual);
    CHECK(renderFrame(true) == without);
    CHECK(visual.alphaOverLife.setKeys({{0.f, 0.f}, {1.f, 1.f}}));
    emitter.system.setEmitter(visual);
    const auto faded = renderFrame(true);
    CHECK(faded != with && faded != without);
    emitter.system.setEmitter(cfg);
    CHECK(renderFrame(true) == with);
    CHECK(emitter.system.aliveCount() == liveBefore && emitter.system.time() == timeBefore);
    CHECK(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError);

    // Deferred RGB after shading: all particles are additive here. Black
    // produces the same RGB as no particles, while a nonconstant curve
    // changes real output. Alpha of the post-processed target is immaterial.
    visual = cfg;
    CHECK(visual.colorOverLife.setKeys({{0.f, {0.f, 0.f, 0.f}}, {1.f, {0.f, 0.f, 0.f}}}));
    emitter.system.setEmitter(visual);
    const auto black = renderFrame(true);
    bool sameRgb = true;
    for (std::size_t i = 0; i < black.size(); i += 4)
        sameRgb &= black[i] == without[i] && black[i+1] == without[i+1] && black[i+2] == without[i+2];
    CHECK(sameRgb);
    CHECK(visual.colorOverLife.setKeys({{0.f, {0.f, 1.f, 1.f}}, {1.f, {1.f, 0.f, 1.f}}}));
    emitter.system.setEmitter(visual);
    const auto colored = renderFrame(true);
    CHECK(colored != with && colored != without);
    emitter.system.setEmitter(cfg);
    CHECK(renderFrame(true) == with);
    CHECK(emitter.system.aliveCount() == liveBefore && emitter.system.time() == timeBefore);
    CHECK(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError);

    // The deferred variant must sample a different unit from scene depth.
    // White is neutral, transparent hides and a split RGBA sprite changes pixels.
    fuhgl::Texture sprite;
    CHECK(sprite.create(fuhgl::Texture::Target::Tex2D));
    auto uploadSprite = [&](const unsigned char* pixels, int width) {
        using namespace fuhgl::gl;
        sprite.bind();
        sprite.setImage2D(0, GL_RGBA8, width, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        sprite.setParameteri(GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        sprite.setParameteri(GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        sprite.setParameteri(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        sprite.setParameteri(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    const unsigned char white[] = {255,255,255,255};
    const unsigned char clear[] = {255,255,255,0};
    const unsigned char split[] = {0,255,255,255,255,255,255,0};
    uploadSprite(white, 1);
    CHECK(emitter.system.setSpriteTexture(&sprite));
    CHECK(renderFrame(true) == with);
    uploadSprite(clear, 1);
    CHECK(renderFrame(true) == without);
    uploadSprite(split, 2);
    const auto textured = renderFrame(true);
    CHECK(textured != with && textured != without);
    CHECK(emitter.system.setSpriteTexture(nullptr));
    CHECK(renderFrame(true) == with);
    CHECK(emitter.system.aliveCount() == liveBefore && emitter.system.time() == timeBefore);
    CHECK(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError);

    // phase 17: the particle field is reproducible — a fresh system with the same emitter and
    // the same steps renders the identical frame (the GPU emit used to mix the invocation index
    // into the seed, and invocation -> slot assignment via atomicAdd varies run to run)
    {
        // many particles per step (dozens of workgroups -> invocations race for the slots)
        particles::EmitterConfig heavy = cfg;
        heavy.rate = 60000.f;
        heavy.lifetime = 1.5f;
        auto simulate = [&]() {
            particles::ParticleSystem sys;
            CHECK(sys.create(65536, heavy));
            for (int i = 0; i < 20; ++i) sys.update(1.f / 30.f);
            std::swap(emitter.system, sys);
            const std::vector<unsigned char> img = renderFrame(true);
            std::swap(emitter.system, sys);
            return img;
        };
        const std::vector<unsigned char> first = simulate();
        int differing = 0;
        for (int run = 0; run < 3; ++run) {
            const std::vector<unsigned char> replay = simulate();
            for (std::size_t i = 0; i < first.size(); ++i) differing += first[i] != replay[i] ? 1 : 0;
        }
        std::fprintf(stderr, "gl_smoke_particles: 60k/s emitter, 3 replays differ in %d bytes\n", differing);
        CHECK(differing == 0);
    }

    // A solid wall hides a path behind it; an otherwise identical path in
    // front must be visible. Exercise the same FrameInputs entry point an
    // application uses, with and without particles, and after a split resize.
    fuhgl::render::Mesh wall;
    fuhgl::render::shapes::box(wall, {2.f, 1.5f, 0.1f}, {0.24f, 0.27f, 0.32f});
    auto& wallEntry = scene.root().createChild("ribbon wall").attach<scene::MeshComponent>().addMesh(&wall);
    wallEntry.localOffset = fuhgl::math::translate({0.f, 1.5f, 1.5f});
    wallEntry.albedo = {0.24f, 0.27f, 0.32f};
    wallEntry.castShadow = false;

    const render::RibbonPoint front[] = {
        {{-0.8f, 1.3f, 2.2f}, 0.18f, {0.1f, 0.95f, 0.7f, 1.f}},
        {{ 0.0f, 1.8f, 2.2f}, 0.25f, {0.1f, 0.95f, 0.7f, 1.f}},
        {{ 0.8f, 1.3f, 2.2f}, 0.18f, {0.1f, 0.95f, 0.7f, 1.f}}
    };
    render::RibbonPoint behind[3] = {front[0], front[1], front[2]};
    for (auto& point : behind) point.position.z = 0.5f;
    const std::vector<render::RibbonDraw> visible{{front, 3, render::RibbonBlend::Alpha}};
    const std::vector<render::RibbonDraw> occluded{{behind, 3, render::RibbonBlend::Alpha}};
    const std::vector<render::RibbonDraw> additive{{front, 3, render::RibbonBlend::Additive}};
    fuhgl::Texture ribbonWhite, ribbonClear, ribbonSplit, ribbonInvalid;
    auto createRibbonTexture = [&](fuhgl::Texture& texture, int width, const unsigned char* pixels) {
        using namespace fuhgl::gl;
        CHECK(texture.create(fuhgl::Texture::Target::Tex2D));
        texture.bind();
        texture.setImage2D(0, GL_RGBA8, width, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        texture.setParameteri(GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        texture.setParameteri(GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        texture.setParameteri(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        texture.setParameteri(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    const unsigned char opaqueWhite[] = {255,255,255,255};
    const unsigned char transparentWhite[] = {255,255,255,0};
    const unsigned char splitPixels[] = {255,255,255,255, 255,255,255,0};
    createRibbonTexture(ribbonWhite, 1, opaqueWhite);
    createRibbonTexture(ribbonClear, 1, transparentWhite);
    createRibbonTexture(ribbonSplit, 2, splitPixels);
    const std::vector<render::RibbonDraw> whitePath{{front, 3, render::RibbonBlend::Alpha, &ribbonWhite}};
    const std::vector<render::RibbonDraw> clearPath{{front, 3, render::RibbonBlend::Alpha, &ribbonClear}};
    const std::vector<render::RibbonDraw> splitPath{{front, 3, render::RibbonBlend::Alpha, &ribbonSplit}};
    const std::vector<render::RibbonDraw> hiddenTexture{{behind, 3, render::RibbonBlend::Alpha, &ribbonSplit}};
    const std::vector<render::RibbonDraw> invalidPath{{front, 3, render::RibbonBlend::Alpha, &ribbonInvalid}};
    const std::vector<render::RibbonDraw> empty;
    std::vector<render::RibbonDraw> overBudget(render::maxFrameRibbons);
    overBudget.push_back(visible.front()); // never draw beyond the cap

    auto ribbonFrame = [&](const std::vector<render::RibbonDraw>* paths,
                           bool withParticles = false, bool enabled = true) {
        const int width = renderer.width(), height = renderer.height();
        scene::FrameData frame;
        scene.fillFrame(frame, nullptr, width, height);
        frame.effects.applyTo(renderer);
        renderer.setEffectEnabled(render::Effect::Taa, false);
        renderer.setEffectEnabled(render::Effect::Particles, enabled);
        std::vector<const particles::ParticleSystem*> systems;
        if (withParticles) systems.push_back(&emitter.system);
        render::FrameInputs input;
        input.scene = &frame.view;
        input.materialIds = &frame.materialIds;
        input.castShadow = &frame.castShadow;
        input.particleSystems = withParticles ? &systems : nullptr;
        input.ribbons = paths;
        renderer.renderFrame(input);
        fuhgl::gl::flush();
        renderer.output().bind();
        std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 4);
        fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA,
                              fuhgl::gl::GL_UNSIGNED_BYTE, pixels.data());
        CHECK(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError);
        return pixels;
    };
    auto changedRgbPixels = [](const auto& a, const auto& b) {
        std::size_t different = 0;
        for (std::size_t i = 0; i < a.size(); i += 4)
            if (a[i] != b[i] || a[i+1] != b[i+1] || a[i+2] != b[i+2]) ++different;
        return different;
    };
    auto verifyRibbons = [&](const char* screenshot, const char* textureScreenshot) {
        const auto opaque = ribbonFrame(nullptr);
        const auto inFront = ribbonFrame(&visible);
        const auto hiddenPath = ribbonFrame(&occluded);
        const auto changed = changedRgbPixels(opaque, inFront);
        std::fprintf(stderr, "deferred ribbons: %zu visible pixels, %zu hidden pixels (%d G-buffer passes)\n",
                     changed, changedRgbPixels(opaque, hiddenPath), renderer.gBufferPasses());
        CHECK(changed > 100);
        CHECK(changedRgbPixels(opaque, hiddenPath) == 0);
        CHECK(ribbonFrame(&visible) == inFront);
        CHECK(ribbonFrame(nullptr) == opaque); // no retained pointers or stale draws
        CHECK(ribbonFrame(&empty) == opaque);
        CHECK(changedRgbPixels(opaque, ribbonFrame(&overBudget)) == 0);
        CHECK(ribbonFrame(&visible, false, false) == opaque);
        CHECK(changedRgbPixels(inFront, ribbonFrame(&additive)) > 100);
        const auto onlyParticles = ribbonFrame(nullptr, true);
        CHECK(changedRgbPixels(onlyParticles, ribbonFrame(&visible, true)) > 100);
        // Same hidden path even with the legacy particle pass active.
        CHECK(changedRgbPixels(onlyParticles, ribbonFrame(&occluded, true)) == 0);
        const auto white = ribbonFrame(&whitePath);
        if (white != inFront) {
            unsigned int maxDifference = 0;
            std::size_t changedChannels = 0;
            for (std::size_t i = 0; i < inFront.size(); ++i) {
                const auto difference = static_cast<unsigned int>(std::abs(int(inFront[i]) - int(white[i])));
                if (difference) ++changedChannels;
                maxDifference = std::max(maxDifference, difference);
            }
            std::fprintf(stderr, "deferred white ribbon: %zu changed channels, max delta %u\n",
                         changedChannels, maxDifference);
        }
        CHECK(white == inFront);
        CHECK(changedRgbPixels(opaque, ribbonFrame(&clearPath)) == 0);
        CHECK(changedRgbPixels(opaque, ribbonFrame(&invalidPath)) == 0);
        CHECK(changedRgbPixels(opaque, ribbonFrame(&hiddenTexture)) == 0);
        const auto textured = ribbonFrame(&splitPath);
        CHECK(changedRgbPixels(opaque, textured) > 100);
        CHECK(changedRgbPixels(inFront, textured) > 100);
        CHECK(ribbonFrame(&splitPath) == textured);
        CHECK(ribbonFrame(&visible) == inFront);
        if (textureScreenshot)
            CHECK(fuhglgraphics::screenshot::writePng(textureScreenshot, textured.data(),
                                                      renderer.width(), renderer.height()));
        if (screenshot)
            CHECK(fuhglgraphics::screenshot::writePng(screenshot, inFront.data(),
                                                      renderer.width(), renderer.height()));
    };
    verifyRibbons(std::getenv("FUHGL_DEFERRED_RIBBON_SCREENSHOT"),
                  std::getenv("FUHGL_DEFERRED_RIBBON_TEXTURE_SCREENSHOT"));
    renderer.setMaxGBufferDrawBuffers(4);
    renderer.resize(192, 160);
    CHECK(renderer.gBufferPasses() == 2);
    verifyRibbons(std::getenv("FUHGL_DEFERRED_RIBBON_SPLIT_SCREENSHOT"),
                  std::getenv("FUHGL_DEFERRED_RIBBON_TEXTURE_SPLIT_SCREENSHOT"));

    std::fprintf(stderr, "gl_smoke_particles: %s (GL %d.%d, gpu=%d)\n", fuhglgraphicstest::failures() ? "FAIL" : "PASS",
                 fuhgl::gl::version().major,
                 fuhgl::gl::version().minor, emitter.system.gpu() ? 1 : 0);
    return fuhglgraphicstest::failures() ? 1 : 0;
}
