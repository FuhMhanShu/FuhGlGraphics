// Forward particles: real color/depth target, additive fire and alpha smoke,
// occlusion by opaque geometry, no texture feedback and GL state restoration.
#include <fuhglgraphics/particles/particle_system.hpp>
#include <fuhglgraphics/render/ribbon.hpp>
#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/gl/glsl_variants.hpp>
#include <fuhgl/render.hpp>
#include "gl_smoke_support.hpp"
#include "test_framework.hpp"
#include "../examples/screenshot/png_writer.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>
#include <vector>

namespace {
constexpr int W = 480, H = 320;
constexpr float aspect = float(W) / H;
constexpr fuhgl::gl::GLenum depthWriteMask = 0x0B72;
constexpr fuhgl::gl::GLenum depthCompareFunc = 0x0B74;

fuhgl::gl::GLint integer(fuhgl::gl::GLenum property) {
    fuhgl::gl::GLint value = 0;
    fuhgl::gl::functions().glGetIntegerv(property, &value);
    return value;
}

std::vector<unsigned char> readColor() {
    std::vector<unsigned char> pixels(std::size_t(W) * H * 4);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, pixels.data());
    return pixels;
}

std::size_t changedPixels(const std::vector<unsigned char>& before, const std::vector<unsigned char>& after) {
    std::size_t changed = 0;
    for (std::size_t i = 0; i < before.size(); i += 4)
        if (before[i] != after[i] || before[i + 1] != after[i + 1] || before[i + 2] != after[i + 2])
            ++changed;
    return changed;
}
} // namespace

int main() {
    using namespace fuhgl;
    using namespace fuhgl::gl;
    using namespace fuhgl::math;
    namespace particles = fuhglgraphics::particles;
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    Window window;
    WindowHints hints;
#if defined(FUHGL_WINDOW_GLES_F56)
    // Optional native ES regression run (the web runner supplies WebGL 2).
    if (std::getenv("FUHGL_FORWARD_PARTICLE_GLES")) hints.api = GlApi::Gles;
#endif
    if (!window.create("gl_smoke_forward_particles", 64, 64, hints) || !fuhglgraphics::test::glAtLeast33()) return 77;

    render::ForwardRenderer forward; // no owned target: exactly like the game player
    if (!forward.create()) return 1;
    forward.setClearColor({0.025f, 0.035f, 0.055f});
    forward.setAmbient({0.3f, 0.3f, 0.33f});
    forward.addLight(render::Light::point({-0.8f, 0.9f, 0.f}, {1.f, 0.35f, 0.08f}, 8.f, 5.f));

    Texture color(Texture::Target::Tex2D), depth(Texture::Target::Tex2D);
    Framebuffer target;
    if (!color.create(Texture::Target::Tex2D) || !depth.create(Texture::Target::Tex2D) || !target.create()) return 1;
    color.bind();
    color.texStorage2D(1, GL_RGBA8, W, H);
    depth.bind();
    depth.texStorage2D(1, GL_DEPTH_COMPONENT24, W, H);
    depth.setParameteri(GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    depth.setParameteri(GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    target.bind();
    target.attachTexture2D(Framebuffer::Attachment::Color0, color);
    target.attachTexture2D(Framebuffer::Attachment::Depth, depth);
    if (!target.isComplete()) return 1;

    FirstPersonCamera camera;
    camera.position = {0.f, 2.3f, 6.f};
    camera.fovY = radians(55.f);
    const Vec3 direction = normalize(Vec3{0.f, 1.2f, 0.f} - camera.position);
    camera.yaw = std::atan2(direction.x, -direction.z);
    camera.pitch = std::asin(direction.y);

    render::Mesh ground, base, wall;
    render::shapes::quad(ground, 8.f, {0.24f, 0.25f, 0.29f});
    render::shapes::box(base, {0.6f, 0.16f, 0.6f}, {0.29f, 0.18f, 0.1f});
    render::shapes::box(wall, {20.f, 20.f, 0.15f}, {0.2f, 0.24f, 0.3f});
    std::vector<render::DrawItem> opaque = {
        {&ground, nullptr, rotateX(-kPi * 0.5f)}, {&base, nullptr, translate({-0.8f, 0.16f, 0.f})}
    };

    particles::EmitterConfig fire;
    fire.position = {-0.8f, 0.4f, 0.f};
    fire.speed = 1.4f;
    fire.spread = 0.45f;
    fire.rate = 105.f;
    fire.lifetime = 1.2f;
    fire.size = 0.18f;
    fire.grow = 0.10f;
    fire.alpha = 0.22f;
    fire.color = {1.f, 0.4f, 0.1f};
    fire.flame = true;

    particles::EmitterConfig smoke = fire;
    smoke.position = {1.0f, 0.4f, 0.f};
    smoke.rate = 110.f;
    smoke.color = {0.5f, 0.6f, 0.72f};
    smoke.alpha = 0.19f;
    smoke.size = 0.22f;
    smoke.grow = 0.22f;
    smoke.flame = false;
    smoke.blend = particles::BlendMode::Alpha;
    smoke.seed = 89;
    particles::ParticleSystem fireSystem, smokeSystem, unready;
    if (!fireSystem.create(2048, fire) || !smokeSystem.create(2048, smoke)) return 1;
    for (int step = 0; step < 36; ++step) {
        fireSystem.update(1.f / 30.f);
        smokeSystem.update(1.f / 30.f);
    }
    CHECK(fireSystem.aliveCount() > 0 && smokeSystem.aliveCount() > 0);
    CHECK(fireSystem.gpu() == version().atLeast(4, 3));
    std::fprintf(stderr, "forward particles: gpu=%d, API %d.%d, GLSL %s\n",
                 fireSystem.gpu() ? 1 : 0, api().version.major, api().version.minor,
                 glslTargetName(activeGlslTarget()));

    auto drawOpaque = [&] {
        // Only the forward particle program is deliberately tested with its
        // attachment bound as a texture. The opaque pipeline has other active
        // samplers: WebGL rejects feedback even for a sampler whose branch is
        // not taken. Detach the texture-unit binding (not the FBO attachment)
        // before drawing the opaque scene.
        functions().glActiveTexture(GL_TEXTURE0);
        Texture::unbind(Texture::Target::Tex2D);
        target.bind();
        depthMask(true);
        disable(Cap::Blend);
        blendEquation(BlendEquation::FuncAdd);
        depthFunc(CompareFunc::Less);
        forward.render(camera, opaque, W, H);
        target.bind(); // explicit caller-owned draw/read framebuffer
        viewport(0, 0, W, H);
    };
    drawOpaque();
    const auto background = readColor();
    CHECK(lastError() == Error::NoError);
    auto readDepth = [] {
        std::vector<float> values(std::size_t(W) * H);
        readPixels(0, 0, W, H, GL_DEPTH_COMPONENT, GL_FLOAT, values.data());
        return values;
    };
    // Depth readback is not part of the WebGL 2 API; occlusion is checked
    // universally below, and desktop additionally compares the depth buffer.
    std::vector<float> initialDepth;
    if (!fuhglgraphics::test::isGles()) initialDepth = readDepth();

    // Bind the depth attachment as a texture too. The forward shader must not
    // have an active depth sampler, even on WebGL's stricter feedback checks.
    depth.bind(GL_TEXTURE0);
    disable(Cap::DepthTest);
    enable(Cap::CullFace);
    disable(Cap::Blend);
    depthMask(true);
    depthFunc(CompareFunc::Greater);
    blendFuncSeparate(BlendFactor::DstAlpha, BlendFactor::Zero, BlendFactor::One, BlendFactor::Zero);
    blendEquationSeparate(BlendEquation::FuncSubtract, BlendEquation::FuncReverseSubtract);
    VertexArray callerVao;
    if (!callerVao.create()) return 1;
    callerVao.bind();
    const auto savedProgram = integer(GL_CURRENT_PROGRAM);
    const auto savedFramebuffer = integer(GL_DRAW_FRAMEBUFFER_BINDING);
    CHECK(particles::drawForwardParticles(camera, aspect, {nullptr, &unready, &fireSystem}) == 1);
    const auto flameFrame = readColor();
    CHECK(changedPixels(background, flameFrame) > 100);
    CHECK(!isEnabled(Cap::DepthTest) && !isEnabled(Cap::Blend) && isEnabled(Cap::CullFace));
    CHECK(integer(depthWriteMask) == 1 && integer(depthCompareFunc) == GL_GREATER);
    CHECK(integer(GL_BLEND_SRC_RGB) == GL_DST_ALPHA && integer(GL_BLEND_DST_RGB) == GL_ZERO);
    CHECK(integer(GL_BLEND_SRC_ALPHA) == GL_ONE && integer(GL_BLEND_DST_ALPHA) == GL_ZERO);
    CHECK(integer(GL_BLEND_EQUATION_RGB) == GL_FUNC_SUBTRACT && integer(GL_BLEND_EQUATION_ALPHA) == GL_FUNC_REVERSE_SUBTRACT);
    CHECK(integer(GL_CURRENT_PROGRAM) == savedProgram &&
          integer(GL_VERTEX_ARRAY_BINDING) == static_cast<GLint>(callerVao.id()) &&
          integer(GL_DRAW_FRAMEBUFFER_BINDING) == savedFramebuffer);
    enable(Cap::DepthTest);
    enable(Cap::Blend);
    disable(Cap::CullFace);
    depthMask(false);
    CHECK(particles::drawForwardParticles(camera, aspect, {&smokeSystem}) == 1);
    CHECK(isEnabled(Cap::DepthTest) && isEnabled(Cap::Blend) && !isEnabled(Cap::CullFace) &&
          integer(depthWriteMask) == 0);
    if (!initialDepth.empty()) CHECK(initialDepth == readDepth());
    auto combined = readColor();
    CHECK(changedPixels(flameFrame, combined) > 100);
    CHECK(lastError() == Error::NoError);

    if (const char* screenshot = std::getenv("FUHGL_FORWARD_PARTICLE_SCREENSHOT")) {
        // The scene is opaque; discard the incidental framebuffer alpha from
        // blending before saving the review image.
        for (std::size_t i = 3; i < combined.size(); i += 4) combined[i] = 255;
        CHECK(fuhglgraphics::screenshot::writePng(screenshot, combined.data(), W, H));
    }

    // Recycle a used system from a different emitter without recompiling
    // either billboard program or replacing storage. Verify the reset frame
    // and deterministic replay against a *freshly created* fire system.
    particles::ParticleSystem reused;
    CHECK(reused.create(2048, smoke));
    for (int step = 0; step < 17; ++step) reused.update(1.f / 30.f);
    CHECK(reused.aliveCount() > 0 && reused.time() > 0.f);
    reused.beginForwardPass(camera, aspect);
    const auto reuseProgram = integer(GL_CURRENT_PROGRAM);
    const GLenum particleBinding = reused.gpu() ? GL_SHADER_STORAGE_BUFFER_BINDING : 0x8894;
    const auto previousBuffer = integer(particleBinding);
    CHECK(previousBuffer != 0 && reuseProgram != 0);
    CHECK(reused.reset(fire));
    CHECK(integer(GL_CURRENT_PROGRAM) == reuseProgram && integer(particleBinding) == previousBuffer);
    CHECK(reused.isReady() && reused.maxParticles() == 2048 && reused.gpu() == fireSystem.gpu());
    CHECK(reused.aliveCount() == 0 && reused.time() == 0.f && reused.emitter().seed == fire.seed);
    reused.beginForwardPass(camera, aspect);
    CHECK(integer(GL_CURRENT_PROGRAM) == reuseProgram);
    drawOpaque();
    CHECK(particles::drawForwardParticles(camera, aspect, {&reused}) == 1);
    CHECK(changedPixels(background, readColor()) == 0);
    for (int step = 0; step < 36; ++step) reused.update(1.f / 30.f);
    CHECK(reused.aliveCount() == fireSystem.aliveCount() && reused.time() == fireSystem.time());
    drawOpaque();
    CHECK(particles::drawForwardParticles(camera, aspect, {&reused}) == 1);
    auto replay = readColor();
    CHECK(changedPixels(flameFrame, replay) == 0);
    CHECK(lastError() == Error::NoError);
    if (const char* screenshot = std::getenv("FUHGL_PARTICLE_REUSE_SCREENSHOT")) {
        for (std::size_t i = 3; i < replay.size(); i += 4) replay[i] = 255;
        CHECK(fuhglgraphics::screenshot::writePng(screenshot, replay.data(), W, H));
    }

    // A single, stationary particle has a randomized 2..6 s lifetime.
    // At 0.3 s it must be below the 0.16 age key; at 1.6 s it is above
    // 0.25 but still alive. Compare actual draw pixels with the very same
    // simulation state both with and without the curve.
    particles::EmitterConfig aged;
    aged.position = {0.f, 1.4f, 0.f};
    aged.rate = 10.f;
    aged.lifetime = 4.f;
    aged.size = 0.6f;
    aged.grow = 0.f;
    aged.speed = aged.gravity = 0.f;
    aged.alpha = 1.f;
    aged.color = {1.f, 0.6f, 0.15f};
    particles::ParticleSystem ageSystem;
    CHECK(ageSystem.create(16, aged));
    ageSystem.update(0.1f);
    aged.rate = 0.f;
    ageSystem.setEmitter(aged);
    ageSystem.update(0.2f);
    CHECK(ageSystem.aliveCount() == 1);
    auto drawAge = [&] {
        drawOpaque();
        CHECK(particles::drawForwardParticles(camera, aspect, {&ageSystem}) == 1);
        CHECK(lastError() == Error::NoError);
        return readColor();
    };
    const auto earlyFull = drawAge();
    CHECK(changedPixels(background, earlyFull) > 0);
    // A real age-dependent RGB curve suppresses only red in the early
    // window, then returns to white; it neither changes alpha nor live slots.
    const auto rgbAgeKeys = {particles::ParticleColorCurveKey{0.f, {0.f, 1.f, 1.f}},
        particles::ParticleColorCurveKey{0.16f, {0.f, 1.f, 1.f}},
        particles::ParticleColorCurveKey{0.25f, {1.f, 1.f, 1.f}},
        particles::ParticleColorCurveKey{1.f, {1.f, 1.f, 1.f}}};
    CHECK(aged.colorOverLife.setKeys(rgbAgeKeys));
    ageSystem.setEmitter(aged);
    const auto earlyTint = drawAge();
    CHECK(changedPixels(earlyFull, earlyTint) > 0);
    bool earlyChannelsUnchanged = true;
    for (std::size_t i = 0; i < earlyTint.size(); i += 4)
        earlyChannelsUnchanged &= earlyTint[i] <= earlyFull[i] &&
            earlyTint[i+1] == earlyFull[i+1] && earlyTint[i+2] == earlyFull[i+2] &&
            earlyTint[i+3] == earlyFull[i+3];
    CHECK(earlyChannelsUnchanged && ageSystem.aliveCount() == 1);
    // Same early age window: a curve can suppress alpha without changing any slot.
    CHECK(aged.alphaOverLife.setKeys({{0.f, 0.f}, {0.16f, 0.f}, {0.25f, 1.f}, {1.f, 1.f}}));
    ageSystem.setEmitter(aged);
    CHECK(changedPixels(background, drawAge()) == 0 && ageSystem.aliveCount() == 1);
    CHECK(aged.alphaOverLife.setKeys({}));
    ageSystem.setEmitter(aged);
    CHECK(aged.sizeOverLife.setKeys({{0.f, 0.f}, {0.16f, 0.f}, {0.25f, 1.f}, {1.f, 1.f}}));
    ageSystem.setEmitter(aged);
    CHECK(changedPixels(background, drawAge()) == 0);
    ageSystem.update(1.3f);
    CHECK(ageSystem.aliveCount() == 1);
    const auto lateCurve = drawAge();
    CHECK(aged.alphaOverLife.setKeys({{0.f, 0.f}, {0.16f, 0.f}, {0.25f, 1.f}, {1.f, 1.f}}));
    ageSystem.setEmitter(aged);
    CHECK(changedPixels(lateCurve, drawAge()) == 0); // now in the fully visible age window
    CHECK(aged.sizeOverLife.setKeys({}));
    CHECK(aged.alphaOverLife.setKeys({}));
    ageSystem.setEmitter(aged);
    auto lateFull = drawAge();
    CHECK(changedPixels(background, lateFull) > 100);
    CHECK(changedPixels(lateCurve, lateFull) == 0);
    CHECK(aged.colorOverLife.setKeys({}));
    ageSystem.setEmitter(aged);
    CHECK(drawAge() == lateFull); // the RGB curve has already reached white
    CHECK(aged.sizeOverLife.setKeys({{0.f, 0.f}, {1.f, 1.f}}));
    const auto ageTime = ageSystem.time();
    ageSystem.setEmitter(aged);
    auto intermediate = drawAge();
    const auto smallerPixels = changedPixels(background, intermediate);
    CHECK(smallerPixels > 0 && smallerPixels < changedPixels(background, lateFull));
    CHECK(ageSystem.time() == ageTime && ageSystem.aliveCount() == 1);
    if (const char* screenshot = std::getenv("FUHGL_PARTICLE_SIZE_SCREENSHOT")) {
        for (std::size_t i = 3; i < intermediate.size(); i += 4) intermediate[i] = 255;
        CHECK(fuhglgraphics::screenshot::writePng(screenshot, intermediate.data(), W, H));
    }
    if (const char* screenshot = std::getenv("FUHGL_PARTICLE_SIZE_FULL_SCREENSHOT")) {
        for (std::size_t i = 3; i < lateFull.size(); i += 4) lateFull[i] = 255;
        CHECK(fuhglgraphics::screenshot::writePng(screenshot, lateFull.data(), W, H));
    }
    CHECK(aged.sizeOverLife.setKeys({{0.f, 0.f}, {1.f, 0.f}}));
    aged.streak = 0.25f;
    ageSystem.setEmitter(aged);
    CHECK(changedPixels(background, drawAge()) == 0); // zero also clips streaks
    CHECK(aged.sizeOverLife.setKeys({}));
    aged.streak = 0.f;
    ageSystem.setEmitter(aged);
    CHECK(changedPixels(lateCurve, drawAge()) == 0); // no stale uniforms
    // Compare RGB distance from the opaque background, not the incidental
    // attachment alpha. A constant half-alpha must dim (not resize) the
    // same live particle in both blend modes and each billboard shading path.
    auto rgbDistance = [&](const std::vector<unsigned char>& picture) {
        std::uint64_t distance = 0;
        for (std::size_t i = 0; i < picture.size(); i += 4)
            for (std::size_t channel = 0; channel < 3; ++channel)
                distance += std::abs(int(picture[i + channel]) - int(background[i + channel]));
        return distance;
    };
    auto capture = [&](const char* variable, std::vector<unsigned char> picture) {
        if (const char* screenshot = std::getenv(variable)) {
            for (std::size_t i = 3; i < picture.size(); i += 4) picture[i] = 255;
            CHECK(fuhglgraphics::screenshot::writePng(screenshot, picture.data(), W, H));
        }
    };
    // Self-generated two-texel RGBA sprites; no fixture or additional asset.
    Texture whiteSprite, clearSprite, splitSprite, invalidSprite;
    const unsigned char whiteRgba[] = {255,255,255,255};
    const unsigned char clearRgba[] = {255,255,255,0};
    const unsigned char splitRgba[] = {0,255,255,255, 255,255,255,0};
    auto createSprite = [&](Texture& texture, int width, const unsigned char* pixels) {
        CHECK(texture.create(Texture::Target::Tex2D));
        texture.bind();
        texture.setImage2D(0, GL_RGBA8, width, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        texture.setParameteri(GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        texture.setParameteri(GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        texture.setParameteri(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        texture.setParameteri(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    createSprite(whiteSprite, 1, whiteRgba);
    createSprite(clearSprite, 1, clearRgba);
    createSprite(splitSprite, 2, splitRgba);
    CHECK(!unready.setSpriteTexture(&whiteSprite));
    CHECK(!ageSystem.setSpriteTexture(&invalidSprite));
    for (int mode = 0; mode < 7; ++mode) {
        // 0 additive, 1 alpha smoke, 2 streak, 3 flame, 4 heated cloud,
        // 5 blackbody-coloured ember, 6 thermal flame. All share the same live particle.
        aged.blend = (mode == 1 || mode == 4) ? particles::BlendMode::Alpha : particles::BlendMode::Additive;
        aged.streak = mode == 2 ? 0.25f : 0.f;
        aged.flame = mode == 3 || mode == 6;
        aged.volume = mode == 4 ? 5.f : 0.f;
        aged.heat = mode == 4 ? 1.f : 0.f;
        aged.temperature = (mode == 5 || mode == 6) ? 2600.f : 0.f;
        CHECK(aged.alphaOverLife.setKeys({}));
        ageSystem.setEmitter(aged);
        auto fullAlpha = drawAge();
        CHECK(rgbDistance(fullAlpha) > 100);
        CHECK(ageSystem.setSpriteTexture(&whiteSprite));
        CHECK(ageSystem.spriteTexture() == &whiteSprite);
        CHECK(!ageSystem.setSpriteTexture(&invalidSprite));
        CHECK(ageSystem.spriteTexture() == &whiteSprite);
        CHECK(drawAge() == fullAlpha);
        CHECK(ageSystem.setSpriteTexture(&clearSprite));
        CHECK(drawAge() == background);
        CHECK(ageSystem.setSpriteTexture(&splitSprite));
        const auto textured = drawAge();
        CHECK(rgbDistance(textured) > 0 && rgbDistance(textured) < rgbDistance(fullAlpha));
        if (mode == 0) {
            capture("FUHGL_PARTICLE_TEXTURE_SCREENSHOT", textured);
            capture("FUHGL_PARTICLE_TEXTURE_FULL_SCREENSHOT", fullAlpha);
            // The color texture temporarily replaces a bound depth attachment on
            // unit 0; the caller's active unit and binding must be restored.
            drawOpaque();
            depth.bind(GL_TEXTURE0);
            functions().glActiveTexture(GL_TEXTURE0 + 1);
            CHECK(particles::drawForwardParticles(camera, aspect, {&ageSystem}) == 1);
            CHECK(integer(0x84E0) == static_cast<GLint>(GL_TEXTURE0 + 1));
            functions().glActiveTexture(GL_TEXTURE0);
            CHECK(integer(GL_TEXTURE_BINDING_2D) == static_cast<GLint>(depth.id()));
            CHECK(lastError() == Error::NoError);
            CHECK(readColor() == textured);
        }
        CHECK(ageSystem.setSpriteTexture(nullptr));
        CHECK(!ageSystem.spriteTexture() && drawAge() == fullAlpha);
        CHECK(aged.alphaOverLife.setKeys({{0.f, 0.5f}, {1.f, 0.5f}}));
        ageSystem.setEmitter(aged);
        auto halfAlpha = drawAge();
        CHECK(rgbDistance(halfAlpha) > 0 && rgbDistance(halfAlpha) < rgbDistance(fullAlpha));
        CHECK(changedPixels(background, halfAlpha) > changedPixels(background, fullAlpha) / 2);
        // Zero hides all modes, including a cloud's independent heat glow.
        CHECK(aged.alphaOverLife.setKeys({{0.f, 0.f}, {1.f, 0.f}}));
        ageSystem.setEmitter(aged);
        CHECK(changedPixels(background, drawAge()) == 0);
        CHECK(aged.alphaOverLife.setKeys({}));
        ageSystem.setEmitter(aged);
        CHECK(changedPixels(fullAlpha, drawAge()) == 0);
        CHECK(ageSystem.time() == ageTime && ageSystem.aliveCount() == 1);
        // Suppress red after legacy shading (including independently heated
        // clouds and blackbody) and preserve green, blue and attachment alpha.
        CHECK(aged.colorOverLife.setKeys({{0.f, {0.f, 1.f, 1.f}}, {1.f, {0.f, 1.f, 1.f}}}));
        ageSystem.setEmitter(aged);
        const auto tinted = drawAge();
        bool otherChannelsUnchanged = true;
        std::size_t reducedRed = 0;
        for (std::size_t i = 0; i < tinted.size(); i += 4) {
            otherChannelsUnchanged &= tinted[i] <= fullAlpha[i] &&
                tinted[i+1] == fullAlpha[i+1] && tinted[i+2] == fullAlpha[i+2] &&
                tinted[i+3] == fullAlpha[i+3];
            if (tinted[i] < fullAlpha[i]) ++reducedRed;
        }
        CHECK(otherChannelsUnchanged && reducedRed > 0);
        if (mode == 0) {
            capture("FUHGL_PARTICLE_COLOR_FULL_SCREENSHOT", fullAlpha);
            capture("FUHGL_PARTICLE_COLOR_SCREENSHOT", tinted);
        }
        // Black is not transparent for alpha blending. Additive black adds no RGB.
        CHECK(aged.colorOverLife.setKeys({{0.f, {0.f, 0.f, 0.f}}, {1.f, {0.f, 0.f, 0.f}}}));
        ageSystem.setEmitter(aged);
        const auto black = drawAge();
        CHECK(aged.blend == particles::BlendMode::Alpha ?
              changedPixels(background, black) > 0 : changedPixels(background, black) == 0);
        CHECK(aged.alphaOverLife.setKeys({{0.f, 0.f}, {1.f, 0.f}}));
        ageSystem.setEmitter(aged);
        CHECK(changedPixels(background, drawAge()) == 0);
        CHECK(aged.alphaOverLife.setKeys({}));
        CHECK(aged.colorOverLife.setKeys({}));
        ageSystem.setEmitter(aged);
        CHECK(drawAge() == fullAlpha);
        CHECK(ageSystem.time() == ageTime && ageSystem.aliveCount() == 1);
        if (mode == 0) {
            capture("FUHGL_PARTICLE_ALPHA_FULL_SCREENSHOT", fullAlpha);
            capture("FUHGL_PARTICLE_ALPHA_SCREENSHOT", halfAlpha);
        }
    }
    // Leave a non-default alpha curve installed before returning this system
    // to the pool. Reset must discard that curve without changing resources.
    CHECK(aged.alphaOverLife.setKeys({{0.f, 0.f}, {1.f, 0.f}}));
    CHECK(aged.colorOverLife.setKeys(rgbAgeKeys));
    ageSystem.setEmitter(aged);
    CHECK(ageSystem.setSpriteTexture(&splitSprite));
    CHECK(ageSystem.reset(fire)); // pooled systems do not retain the old curves or texture
    CHECK(!ageSystem.spriteTexture());
    CHECK(ageSystem.emitter().sizeOverLife.size() == 0 && ageSystem.emitter().alphaOverLife.size() == 0 &&
          ageSystem.emitter().colorOverLife.size() == 0 && ageSystem.aliveCount() == 0);
    CHECK(changedPixels(background, drawAge()) == 0);
    std::fprintf(stderr, "forward size over life: %zu / %zu pixels (curve / full)\n",
                 smallerPixels, changedPixels(background, lateCurve));

    // Replaying the same authored alpha curve on reset retains simulation
    // determinism, including the first partially faded frame.
    auto replayAlpha = aged;
    replayAlpha.rate = 10.f;
    replayAlpha.temperature = 0.f;
    replayAlpha.flame = false;
    CHECK(replayAlpha.alphaOverLife.setKeys({{0.f, 0.f}, {0.5f, 1.f}, {1.f, 0.f}}));
    CHECK(replayAlpha.colorOverLife.setKeys({{0.f, {1.f, 0.f, 1.f}}, {1.f, {0.f, 1.f, 1.f}}}));
    const auto replaySingle = [&] {
        CHECK(ageSystem.reset(replayAlpha));
        ageSystem.update(0.1f);
        auto noBirths = replayAlpha;
        noBirths.rate = 0.f;
        ageSystem.setEmitter(noBirths);
        ageSystem.update(1.f);
        CHECK(ageSystem.aliveCount() == 1);
        return drawAge();
    };
    const auto alphaReplay = replaySingle();
    CHECK(changedPixels(background, alphaReplay) > 0);
    CHECK(changedPixels(alphaReplay, replaySingle()) == 0);

    // Fill, partially wrap, then overwhelm a tiny capacity. The compute
    // backend reuses slots; the CPU backend drops births at its capacity.
    // Both must retain a correct alive count and draw only valid data.
    particles::ParticleSystem capped;
    auto busy = fire;
    busy.lifetime = 5.f;
    busy.rate = 100.f;
    CHECK(capped.create(16, busy));
    capped.update(0.1f);
    CHECK(capped.aliveCount() == 10);
    busy.rate = 80.f;
    capped.setEmitter(busy);
    capped.update(0.1f);
    CHECK(capped.aliveCount() == (capped.gpu() ? 10 : 16));
    busy.rate = std::numeric_limits<float>::max();
    capped.setEmitter(busy);
    for (int step = 0; step < 4; ++step) capped.update(0.1f);
    CHECK(capped.aliveCount() == 16);
    drawOpaque();
    CHECK(particles::drawForwardParticles(camera, aspect, {&capped}) == 1);
    CHECK(changedPixels(background, readColor()) > 0);
    busy.rate = 0.f;
    capped.setEmitter(busy);
    capped.update(8.f);
    CHECK(capped.aliveCount() == 0);
    drawOpaque();
    CHECK(particles::drawForwardParticles(camera, aspect, {&capped}) == 1);
    CHECK(changedPixels(background, readColor()) == 0);
    CHECK(lastError() == Error::NoError);
    CHECK(!capped.create(particles::maxParticleCapacity + 1, fire) && capped.isReady());
    particles::ParticleSystem moved(std::move(capped));
    CHECK(!capped.isReady() && !capped.reset(fire));
    CHECK(moved.reset(fire) && moved.maxParticles() == 16);
    CHECK(capped.create(16, fire)); // moved-from object may be recreated
    CHECK(lastError() == Error::NoError);

    // One-shot births at zero continuous rate, on both simulation paths.
    // Reuse an existing system to check no hidden queue or stale slots.
    auto pulseConfig = fire;
    pulseConfig.position = {0.f, 1.3f, 0.f};
    pulseConfig.spawnBox = {0.4f, 0.3f, 0.3f};
    pulseConfig.rate = 0.f;
    pulseConfig.lifetime = 4.f;
    pulseConfig.flame = false;
    pulseConfig.alpha = 0.6f;
    pulseConfig.size = 0.22f;
    CHECK(reused.reset(pulseConfig));
    auto drawPulse = [&] {
        drawOpaque();
        CHECK(particles::drawForwardParticles(camera, aspect, {&reused}) == 1);
        CHECK(lastError() == Error::NoError);
        return readColor();
    };
    reused.update(0.f, 32);
    reused.update(-0.1f, 32);
    reused.update(std::numeric_limits<float>::quiet_NaN(), 32);
    reused.update(0.1f, -32);
    CHECK(reused.aliveCount() == 0 && reused.time() == 0.1f);
    auto quietPulse = drawPulse();
    CHECK(quietPulse == background);
    reused.update(0.1f, 32);
    reused.update(0.1f);
    CHECK(reused.aliveCount() == 32 && reused.emitter().rate == 0.f);
    auto visiblePulse = drawPulse();
    CHECK(changedPixels(quietPulse, visiblePulse) > 100);
    CHECK(reused.reset(pulseConfig));
    reused.update(0.1f);
    reused.update(0.1f, 32);
    reused.update(0.1f);
    CHECK(reused.aliveCount() == 32 && drawPulse() == visiblePulse);
    auto invalidLifetime = pulseConfig;
    invalidLifetime.lifetime = 0.f;
    reused.setEmitter(invalidLifetime);
    reused.update(0.1f, 50);
    CHECK(reused.aliveCount() == 32); // invalid birth lifetime, existing slots survive
    reused.setEmitter(pulseConfig);
    reused.update(0.1f);
    CHECK(reused.aliveCount() == 32); // invalid request did not create a queue
    reused.update(0.1f, std::numeric_limits<int>::max());
    CHECK(reused.aliveCount() == reused.maxParticles()); // bounded CPU/GPU
    reused.update(8.f);
    CHECK(reused.aliveCount() == 0 && drawPulse() == background);
    reused.update(0.1f);
    CHECK(reused.aliveCount() == 0); // no backlog after expiration
    CHECK(reused.reset(pulseConfig));
    auto combinedRate = pulseConfig;
    combinedRate.rate = 2.f;
    reused.setEmitter(combinedRate);
    reused.update(0.25f);
    CHECK(reused.aliveCount() == 0);
    reused.update(0.25f, 5);
    CHECK(reused.aliveCount() == 6);
    reused.update(0.25f);
    CHECK(reused.aliveCount() == 6);
    reused.update(0.25f);
    CHECK(reused.aliveCount() == 7);
    CHECK(lastError() == Error::NoError);
    auto capturePulse = [&](const char* variable, std::vector<unsigned char>& picture) {
        if (const char* path = std::getenv(variable)) {
            for (std::size_t i = 3; i < picture.size(); i += 4) picture[i] = 255;
            CHECK(fuhglgraphics::screenshot::writePng(path, picture.data(), W, H));
        }
    };
    capturePulse("FUHGL_PARTICLE_BURST_QUIET_SCREENSHOT", quietPulse);
    capturePulse("FUHGL_PARTICLE_BURST_SCREENSHOT", visiblePulse);

    // Small clouds: an explosion glows at first and turns to smoke, the side toward the light is brighter.
    particles::EmitterConfig cloud;
    cloud.position = {0.1f, 1.1f, 0.f};
    cloud.spawnBox = {0.3f, 0.2f, 0.3f};
    cloud.speed = 1.6f;
    cloud.spread = 1.3f;
    cloud.rate = 0.f;
    cloud.lifetime = 2.f;
    cloud.size = 0.75f;
    cloud.grow = 0.3f;
    cloud.color = {0.42f, 0.38f, 0.36f};
    cloud.alpha = 0.95f;
    cloud.gravity = 0.4f;
    cloud.drag = 2.f;
    cloud.blend = particles::BlendMode::Alpha;
    cloud.volume = 7.f;
    cloud.heat = 1.15f;
    particles::ParticleSystem burst;
    CHECK(burst.create(256, cloud));
    burst.update(0.1f, 24); // same births as the former rate pulse
    CHECK(burst.aliveCount() == 24);
    const auto look = [&](float seconds) {
        for (; seconds > 0.f; seconds -= 1.f / 30.f) burst.update(1.f / 30.f);
        drawOpaque();
        CHECK(particles::drawForwardParticles(camera, aspect, {&burst}) == 1);
        return readColor();
    };
    const auto fiery = [&](const std::vector<unsigned char>& picture) { // pixels that glow orange
        std::size_t count = 0;
        for (std::size_t i = 0; i < picture.size(); i += 4) count += picture[i] > 190 && picture[i] > picture[i + 2] + 90;
        return count;
    };
    const auto ball = look(0.1f), smoke2 = look(1.0f);
    CHECK(changedPixels(background, ball) > 2000 && changedPixels(background, smoke2) > 2000);
    CHECK(fiery(ball) > fiery(background) + 1500 && fiery(smoke2) < fiery(background) + 100);
    const auto brightness = [&](const Vec3& toLight, bool left) {
        burst.setCloudLight(toLight, {1.f, 1.f, 1.f}, {0.05f, 0.05f, 0.05f});
        const auto picture = look(0.f);
        double sum = 0.;
        for (std::size_t i = 0; i < picture.size(); i += 4)
            if (((i / 4) % W < std::size_t(W / 2)) == left && picture[i] != background[i]) sum += picture[i + 1];
        return sum;
    };
    CHECK(brightness({-1.f, 0.2f, 0.f}, true) > brightness({1.f, 0.2f, 0.f}, true) * 1.05);
    CHECK(brightness({1.f, 0.2f, 0.f}, false) > brightness({-1.f, 0.2f, 0.f}, false) * 1.05);
    CHECK(lastError() == Error::NoError);
    if (const char* screenshot = std::getenv("FUHGL_PARTICLE_CLOUD_SCREENSHOT")) { // the ball, then the smoke, above each other
        auto both = smoke2; // rows from below
        both.insert(both.end(), ball.begin(), ball.end());
        for (std::size_t i = 3; i < both.size(); i += 4) both[i] = 255;
        CHECK(fuhglgraphics::screenshot::writePng(screenshot, both.data(), W, 2 * H));
    }

    // A single context-owned ribbon pass draws both a bent trail and straight
    // beam into the same opaque target, without a second renderer.
    namespace fx = fuhglgraphics::render;
    const fx::RibbonPoint trail[] = {
        {{-2.0f, 0.7f, 0.f}, 0.03f, {0.1f, 0.6f, 1.f, 0.1f}},
        {{-1.0f, 1.5f, 0.f}, 0.24f, {0.1f, 0.8f, 1.f, 0.6f}},
        {{0.0f, 1.1f, 0.f}, 0.36f, {0.1f, 1.f, 0.8f, 1.f}},
        {{1.7f, 2.0f, 0.f}, 0.18f, {0.1f, 1.f, 0.6f, 1.f}}
    };
    const fx::RibbonPoint beam[] = {
        {{-1.8f, 2.2f, 0.f}, 0.16f, {1.f, 0.3f, 0.05f, 1.f}},
        {{1.8f, 2.5f, 0.f}, 0.30f, {1.f, 0.8f, 0.1f, 1.f}}
    };
    drawOpaque();
    const auto ribbonBackground = readColor();
    const auto ribbonDepth = initialDepth.empty() ? std::vector<float>{} : readDepth();
    const auto ribbonFramebuffer = integer(GL_DRAW_FRAMEBUFFER_BINDING);
    const auto ribbonProgram = integer(GL_CURRENT_PROGRAM);
    callerVao.bind();
    Buffer callerBuffer;
    if (!callerBuffer.create(Buffer::Target::Array)) return 1;
    callerBuffer.bind();
    const auto ribbonBuffer = integer(0x8894u); // GL_ARRAY_BUFFER_BINDING
    disable(Cap::DepthTest);
    enable(Cap::CullFace);
    disable(Cap::Blend);
    depthMask(true);
    depthFunc(CompareFunc::Greater);
    blendFuncSeparate(BlendFactor::DstAlpha, BlendFactor::Zero, BlendFactor::One, BlendFactor::Zero);
    blendEquationSeparate(BlendEquation::FuncSubtract, BlendEquation::FuncReverseSubtract);
    fx::RibbonRenderer ribbon;
    if (!ribbon.create() || !ribbon.create()) return 1;
    CHECK(integer(GL_VERTEX_ARRAY_BINDING) == static_cast<GLint>(callerVao.id()));
    CHECK(integer(0x8894u) == ribbonBuffer);
    depth.bind(GL_TEXTURE0); // strict browser texture-feedback regression
    CHECK(ribbon.draw(camera, aspect, trail, 4, fx::RibbonBlend::Alpha));
    const auto trailFrame = readColor();
    CHECK(changedPixels(ribbonBackground, trailFrame) > 100);
    CHECK(ribbon.draw(camera, aspect, beam, 2, fx::RibbonBlend::Additive));
    auto ribbonFrame = readColor();
    CHECK(changedPixels(trailFrame, ribbonFrame) > 100);
    CHECK(!isEnabled(Cap::DepthTest) && !isEnabled(Cap::Blend) && isEnabled(Cap::CullFace));
    CHECK(integer(depthWriteMask) == 1 && integer(depthCompareFunc) == GL_GREATER);
    CHECK(integer(GL_BLEND_SRC_RGB) == GL_DST_ALPHA && integer(GL_BLEND_DST_RGB) == GL_ZERO);
    CHECK(integer(GL_BLEND_SRC_ALPHA) == GL_ONE && integer(GL_BLEND_DST_ALPHA) == GL_ZERO);
    CHECK(integer(GL_BLEND_EQUATION_RGB) == GL_FUNC_SUBTRACT && integer(GL_BLEND_EQUATION_ALPHA) == GL_FUNC_REVERSE_SUBTRACT);
    CHECK(integer(GL_CURRENT_PROGRAM) == ribbonProgram &&
          integer(GL_VERTEX_ARRAY_BINDING) == static_cast<GLint>(callerVao.id()) &&
          integer(GL_DRAW_FRAMEBUFFER_BINDING) == ribbonFramebuffer &&
          integer(0x8894u) == ribbonBuffer);
    if (!ribbonDepth.empty()) CHECK(ribbonDepth == readDepth());
    CHECK(!ribbon.draw(camera, aspect, nullptr, 2));
    CHECK(!ribbon.draw(camera, aspect, trail, 1));
    CHECK(!ribbon.draw(camera, aspect, trail, fx::maxRibbonPoints + 1));
    CHECK(ribbonFrame == readColor());
    drawOpaque();
    fx::RibbonPoint invisible[2] = {beam[0], beam[1]};
    invisible[0].color.w = invisible[1].color.w = 0.f;
    CHECK(ribbon.draw(camera, aspect, invisible, 2, fx::RibbonBlend::Additive));
    CHECK(changedPixels(ribbonBackground, readColor()) == 0);
    CHECK(ribbon.draw(camera, aspect, trail, 4, fx::RibbonBlend::Alpha));
    CHECK(ribbon.draw(camera, aspect, beam, 2, fx::RibbonBlend::Additive));
    CHECK(readColor() == ribbonFrame); // bounded re-upload and deterministic replay
    CHECK(lastError() == Error::NoError);
    if (const char* path = std::getenv("FUHGL_RIBBON_SCREENSHOT")) {
        for (std::size_t i = 3; i < ribbonFrame.size(); i += 4) ribbonFrame[i] = 255;
        CHECK(fuhglgraphics::screenshot::writePng(path, ribbonFrame.data(), W, H));
    }

    // Use the same self-generated textures as the billboard regression.
    for (auto blend : {fx::RibbonBlend::Alpha, fx::RibbonBlend::Additive}) {
        auto drawRibbon = [&](const Texture* texture) {
            drawOpaque();
            CHECK(ribbon.draw(camera, aspect, beam, 2, blend, texture));
            return readColor();
        };
        const auto plain = drawRibbon(nullptr);
        const auto white = drawRibbon(&whiteSprite);
        if (white != plain) {
            unsigned int maxDifference = 0;
            std::size_t changedChannels = 0;
            for (std::size_t i = 0; i < plain.size(); ++i) {
                const auto difference = static_cast<unsigned int>(std::abs(int(plain[i]) - int(white[i])));
                if (difference) ++changedChannels;
                maxDifference = std::max(maxDifference, difference);
            }
            std::fprintf(stderr, "forward white ribbon: %zu changed channels, max delta %u\n",
                         changedChannels, maxDifference);
        }
        CHECK(white == plain);
        CHECK(drawRibbon(&clearSprite) == ribbonBackground);
        const auto textured = drawRibbon(&splitSprite);
        CHECK(changedPixels(plain, textured) > 100);
        CHECK(changedPixels(ribbonBackground, textured) > 100);
        drawOpaque();
        depth.bind(GL_TEXTURE0);
        functions().glActiveTexture(GL_TEXTURE0 + 1);
        CHECK(!ribbon.draw(camera, aspect, beam, 2, blend, &invalidSprite));
        CHECK(ribbon.draw(camera, aspect, beam, 2, blend, &splitSprite));
        CHECK(integer(0x84E0) == static_cast<GLint>(GL_TEXTURE0 + 1));
        functions().glActiveTexture(GL_TEXTURE0);
        CHECK(integer(GL_TEXTURE_BINDING_2D) == static_cast<GLint>(depth.id()));
        CHECK(readColor() == textured);
        CHECK(drawRibbon(nullptr) == plain);
        if (blend == fx::RibbonBlend::Alpha)
            capture("FUHGL_RIBBON_TEXTURE_SCREENSHOT", textured);
    }
    // Solid wall spans the whole viewport in front of both emitters. It must
    // be completely unchanged by either particle blend mode.
    opaque.push_back({&wall, nullptr, translate({0.f, 2.f, 3.f})});
    drawOpaque();
    const auto wallOnly = readColor();
    CHECK(lastError() == Error::NoError);
    CHECK(changedPixels(background, wallOnly) > std::size_t(W * H / 2));
    // The attachment is intentionally bound again only for the sampler-free pass.
    depth.bind(GL_TEXTURE0);
    CHECK(particles::drawForwardParticles(camera, aspect, {&fireSystem, &smokeSystem, &burst}) == 3);
    CHECK(changedPixels(wallOnly, readColor()) == 0);
    CHECK(ribbon.draw(camera, aspect, trail, 4, fx::RibbonBlend::Alpha));
    CHECK(ribbon.draw(camera, aspect, beam, 2, fx::RibbonBlend::Additive));
    CHECK(ribbon.draw(camera, aspect, beam, 2, fx::RibbonBlend::Alpha, &splitSprite));
    CHECK(changedPixels(wallOnly, readColor()) == 0);
    CHECK(lastError() == Error::NoError);
    std::fprintf(stderr, "forward particles: %s (%d checks)\n",
                 fuhglgraphicstest::failures() ? "FAIL" : "PASS", fuhglgraphicstest::checks());
    return fuhglgraphicstest::failures() ? 1 : 0;
}
