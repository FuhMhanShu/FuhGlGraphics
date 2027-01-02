// PI-4 (label "unit", CPU only): tier detection, tier-gated effect support and the IFrameRenderer
// contract (a stub implements it; the real DeferredRenderer/LowRenderer need a GL context and are
// covered by the gl_smoke tests).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/render/deferred_renderer.hpp> // WG1: gBufferPassesFor
#include <fuhglgraphics/render/frame_renderer.hpp>

#include <type_traits>

namespace {

using namespace fuhglgraphics::render;
using fuhgl::gl::Features;
using fuhgl::gl::Version;

struct StubRenderer final : IFrameRenderer {
    int frames = 0;
    RendererKind kind() const override { return RendererKind::Low; }
    bool create(int, int, int) override { return true; }
    void resize(int, int) override {}
    void renderFrame(const FrameInputs& in) override { if (in.scene) ++frames; }
    fuhgl::Framebuffer& output() override { static fuhgl::Framebuffer* none = nullptr; return *none; }
    int width() const override { return 1; }
    int height() const override { return 1; }
    bool effectSupported(Effect e) const override { return effectAllowedOnTier(e, HardwareTier::Low); }
    void setEffectEnabled(Effect, bool) override {}
};

void testTierDetection() {
    Features none, compute;
    compute.compute = true;
    CHECK(detectHardwareTier(Version{3, 1}, none) == HardwareTier::Low);
    CHECK(detectHardwareTier(Version{3, 3}, none) == HardwareTier::Mid);
    CHECK(detectHardwareTier(Version{4, 2}, compute) == HardwareTier::Mid);
    CHECK(detectHardwareTier(Version{4, 3}, compute) == HardwareTier::High);
    CHECK(detectHardwareTier(Version{4, 6}, none) == HardwareTier::Mid);
}

void testEffectGating() {
    // Low keeps the cheap set, drops the expensive screen-space / temporal / volumetric effects
    for (Effect e : {Effect::Tonemap, Effect::Upscale, Effect::Shadows, Effect::CsmShadows, Effect::Particles,
                     Effect::Water, Effect::Sky})
        CHECK(effectAllowedOnTier(e, HardwareTier::Low));
    for (Effect e : {Effect::Ssao, Effect::Hbao, Effect::Ssr, Effect::Gi, Effect::VolumetricFog, Effect::Taa,
                     Effect::Decals, Effect::Dof, Effect::Bloom, Effect::LightProbes, Effect::GpuSkinning,
                     Effect::Msaa})
        CHECK(!effectAllowedOnTier(e, HardwareTier::Low));
    // Mid/High allow everything; the version gate still applies on top
    for (int i = 0; i < kEffectCount; ++i) {
        const Effect e = static_cast<Effect>(i);
        CHECK(effectAllowedOnTier(e, HardwareTier::Mid));
        CHECK(effectAllowedOnTier(e, HardwareTier::High));
    }
    fuhgl::gl::DeviceInfo info;
    info.version = Version{3, 3};
    CHECK(effectSupported(Effect::Ssao, info, HardwareTier::Mid));
    CHECK(!effectSupported(Effect::Ssao, info, HardwareTier::Low));
    CHECK(effectSupported(Effect::GpuSkinning, info, HardwareTier::High)); // palette in a uniform buffer
    CHECK(!effectSupported(Effect::VoxelGi, info, HardwareTier::High));    // needs GL 4.3
    info.version = Version{3, 1};
    CHECK(!effectSupported(Effect::Tonemap, info, HardwareTier::Low)); // shaders are 330; 3.1 uses the GLSL variants
    // WG1: six G-buffer targets need six draw buffers and colour attachments, else two passes
    CHECK(gBufferPassesFor(8, 8) == 1);
    CHECK(gBufferPassesFor(6, 8) == 1);
    CHECK(gBufferPassesFor(4, 4) == 2);   // WebGL 2 / GLES 3.0 minimum
    CHECK(gBufferPassesFor(8, 4) == 2);   // attachments limit too
    CHECK(gBufferPassesFor(8, 8, 4) == 2); // forced fallback
    CHECK(gBufferPassesFor(8, 8, 6) == 1);
#if defined(FUHGL_GL_API_FAMILY_W2A)
    // W3b: WebGL 2 / GLES 3.0 report version() 0.0 but count as GL 3.3 (no compute effects)
    int major = -1, minor = -1;
    effectGlLevel(fuhgl::gl::Api{fuhgl::gl::ApiFamily::WebGL, {3, 0}}, major, minor);
    CHECK(major == 3 && minor == 3);
    effectGlLevel(fuhgl::gl::Api{fuhgl::gl::ApiFamily::GLES, {2, 0}}, major, minor);
    CHECK(major == 0 && minor == 0);
    effectGlLevel(fuhgl::gl::Api{fuhgl::gl::ApiFamily::DesktopGL, {4, 6}}, major, minor);
    CHECK(major == 4 && minor == 6);
    fuhgl::gl::DeviceInfo web;
    web.api = fuhgl::gl::Api{fuhgl::gl::ApiFamily::WebGL, {3, 0}};
    CHECK(effectSupported(Effect::Taa, web));
    CHECK(effectSupported(Effect::Ibl, web, HardwareTier::High));
    CHECK(effectSupported(Effect::GpuSkinning, web));
    CHECK(!effectSupported(Effect::VoxelGi, web));
#endif
}

void testInterface() {
    StubRenderer r;
    IFrameRenderer& i = r;
    CHECK(i.kind() == RendererKind::Low);
    i.renderFrame(FrameInputs{}); // null scene: no-op
    CHECK(r.frames == 0);
    fuhgl::render::SceneView sv;
    FrameInputs in;
    in.scene = &sv;
    i.renderFrame(in);
    CHECK(r.frames == 1);
    CHECK(std::is_abstract_v<IFrameRenderer>);
}

} // namespace

void runFrameRendererTests() {
    testTierDetection();
    testEffectGating();
    testInterface();
}
