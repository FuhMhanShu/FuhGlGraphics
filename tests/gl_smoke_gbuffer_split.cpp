// Headless WG1 smoke test (label "gl_context"): the G-buffer fallback for devices with fewer
// than six draw buffers (WebGL 2 guarantees four). The same scene (ground + crate + sphere,
// material IDs, a decal, sun + point light, TAA with motion vectors, tonemapping) is rendered
// with all six targets in one pass and with the fallback forced via
// setMaxGBufferDrawBuffers(4) (two geometry passes). Verifies: the fallback is active (two
// passes, MSAA dropped), the final image and the material-ID / motion targets match the
// one-pass path, and no GL error occurs.
// Skips cleanly with exit code 77 when no GL >= 3.3 context is available.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include "test_framework.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kSkip = 77;
constexpr int W = 256, H = 192;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_gbuffer_split", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_gbuffer_split: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_gbuffer_split: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

std::vector<unsigned char> readTexture(const fuhgl::Texture& tex) {
    fuhgl::Framebuffer fb;
    fb.create();
    fb.setSize(W, H);
    fb.bind();
    fb.attachTexture2D(0, tex);
    std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4, 0);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    fuhgl::Framebuffer::unbind();
    return px;
}

std::vector<float> readTextureFloat(const fuhgl::Texture& tex) {
    fuhgl::Framebuffer fb;
    fb.create();
    fb.setSize(W, H);
    fb.bind();
    fb.attachTexture2D(0, tex);
    std::vector<float> px(static_cast<std::size_t>(W) * H * 4, 0.f);
    fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_FLOAT, px.data());
    fuhgl::Framebuffer::unbind();
    return px;
}

} // namespace

int main() {
    using namespace fuhglgraphics;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    scene::Scene scene;
    fuhgl::render::Mesh ground, crate, ball;
    fuhgl::render::shapes::quad(ground, 10.f, {0.5f, 0.5f, 0.52f});
    fuhgl::render::shapes::box(crate, {0.5f, 0.5f, 0.5f}, {0.6f, 0.45f, 0.3f});
    fuhgl::render::shapes::box(ball, {0.45f, 0.6f, 0.45f}, {0.3f, 0.5f, 0.8f});
    scene::MeshEntry& ge = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
    ge.albedo = {0.5f, 0.5f, 0.52f};
    ge.materialId = 1;
    ge.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    scene::Node& crateNode = scene.root().createChild("crate");
    crateNode.translation = {1.4f, 0.5f, 0.3f};
    scene::MeshEntry& ce = crateNode.attach<scene::MeshComponent>().addMesh(&crate);
    ce.albedo = {0.6f, 0.45f, 0.3f};
    ce.materialId = 2;
    scene::Node& ballNode = scene.root().createChild("ball");
    ballNode.translation = {-1.2f, 0.6f, 0.2f};
    scene::MeshEntry& be = ballNode.attach<scene::MeshComponent>().addMesh(&ball);
    be.albedo = {0.3f, 0.5f, 0.8f};
    be.metallic = 0.6f;
    be.roughness = 0.3f;
    be.materialId = 3;

    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.3f, -1.f, -0.4f}, {1.f, 0.95f, 0.85f}, 2.f);
    scene.root().createChild("fill").attach<scene::LightComponent>().light =
        fuhgl::render::Light::point({-2.f, 3.f, 2.f}, {0.4f, 0.5f, 0.7f}, 6.f, 20.f);

    scene::Node& decalNode = scene.root().createChild("mark");
    decalNode.translation = {0.f, 0.02f, 0.8f};
    scene::DecalComponent& dc = decalNode.attach<scene::DecalComponent>();
    dc.decal.halfExtents = {0.8f, 0.05f, 0.8f};
    dc.decal.albedo = {0.9f, 0.08f, 0.05f};
    dc.decal.materialIdMask = 1u;

    fuhgl::FirstPersonCamera cam;
    cam.position = {3.0f, 3.2f, 5.2f};
    cam.fovY = fuhgl::math::radians(55.f);
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(fuhgl::math::Vec3{0.f, 0.3f, 0.f} - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);
    scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;

    scene.root().effects.enable(render::Effect::Tonemap);
    scene.root().effects.enable(render::Effect::Taa);
    scene.root().effects.enable(render::Effect::Decals);

    struct Result {
        std::vector<unsigned char> image, matId;
        std::vector<float> motion;
        int passes = 0, msaa = 0;
    };
    auto run = [&](int cap, int msaa) {
        Result r;
        render::DeferredRenderer renderer;
        renderer.setMaxGBufferDrawBuffers(cap);
        if (!renderer.create(W, H, msaa)) {
            std::fprintf(stderr, "gl_smoke_gbuffer_split: create failed (%s)\n", renderer.createError().c_str());
            return r;
        }
        r.passes = renderer.gBufferPasses();
        r.msaa = renderer.msaaSamples();
        cam.position = {3.0f, 3.2f, 5.2f};
        for (int i = 0; i < 6; ++i) {
            cam.position.x = 3.0f - 0.05f * static_cast<float>(i); // camera motion -> motion vectors
            scene::FrameData frame;
            scene.fillFrame(frame, nullptr, W, H);
            frame.effects.applyTo(renderer);
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                            frame.lightProbes, &frame.decals);
        }
        fuhgl::gl::flush();
        renderer.output().bind();
        r.image.assign(static_cast<std::size_t>(W) * H * 4, 0);
        fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, r.image.data());
        fuhgl::Framebuffer::unbind();
        r.matId = readTexture(renderer.texMaterialId());
        r.motion = readTextureFloat(renderer.texMotion());
        return r;
    };

    const Result full = run(0, 0);
    const Result split = run(4, 0);
    const Result splitMsaa = run(4, 4);
    CHECK(fuhgl::gl::lastError() == fuhgl::gl::Error::NoError);
    CHECK(!full.image.empty() && !split.image.empty() && !splitMsaa.image.empty());
    if (full.image.empty() || split.image.empty() || splitMsaa.image.empty()) return 1;

    long maxImg = 0, diffImg = 0, diffMat = 0, lit = 0, red = 0;
    float maxMotion = 0.f, motionRange = 0.f;
    for (std::size_t i = 0; i < full.image.size(); i += 4) {
        long px = 0;
        for (int c = 0; c < 3; ++c) {
            const long dd = std::labs(static_cast<long>(full.image[i + c]) - split.image[i + c]);
            px = dd > px ? dd : px;
        }
        maxImg = px > maxImg ? px : maxImg;
        if (px > 2) ++diffImg;
        if (full.image[i] + full.image[i + 1] + full.image[i + 2] > 60) ++lit;
        if (split.image[i] > split.image[i + 1] + 60) ++red;
        if (full.matId[i] != split.matId[i]) ++diffMat;
        for (int c = 0; c < 2; ++c) {
            maxMotion = std::fmax(maxMotion, std::fabs(full.motion[i + c] - split.motion[i + c]));
            motionRange = std::fmax(motionRange, std::fabs(full.motion[i + c]));
        }
    }
    std::fprintf(stderr,
                 "gl_smoke_gbuffer_split: passes full=%d split=%d (msaa request 4 -> %d), image max diff %ld, "
                 "pixels >2: %ld, lit %ld, decal red %ld, matId diff %ld, motion max diff %g (range %g)\n",
                 full.passes, split.passes, splitMsaa.msaa, maxImg, diffImg, lit, red, diffMat, maxMotion,
                 motionRange);
    CHECK(full.passes == 1);
    CHECK(split.passes == 2);
    CHECK(splitMsaa.passes == 2 && splitMsaa.msaa == 0);
    CHECK(lit > W * H / 3);          // the scene is visible
    CHECK(red > 200);                // the decal is drawn on the fallback too
    CHECK(motionRange > 1e-4f);      // the camera moved: motion vectors are non-zero
    CHECK(diffMat == 0);             // material IDs identical
    CHECK(maxMotion < 1e-4f);        // motion identical
    CHECK(diffImg < W * H / 500);    // final image identical up to rounding
    CHECK(maxImg <= 8);

    std::fprintf(stderr, "gl_smoke_gbuffer_split: %s (GL %d.%d)\n", fuhglgraphicstest::failures() ? "FAIL" : "PASS",
                 fuhgl::gl::version().major, fuhgl::gl::version().minor);
    return fuhglgraphicstest::failures() ? 1 : 0;
}
