// Headless smoke test (label "gl_context") for the Milestone A4 GPU resource registry: the
// DeferredRenderer registers its G-buffer / output / reflection / internal textures, the
// shadow maps and the post-graph pool per category with exact size estimates and GL object
// labels; resize and MSAA re-register; destroying the renderer leaves nothing behind.
// Skips (77) without GL >= 3.3.

#include <fuhglgraphics/graphics.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/gpu/gpu_resources.hpp>
#include <fuhgl/gl/debug.hpp>
#include <fuhglgraphics/render/render_graph_info.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kSkip = 77;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_gpu_resources", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_gpu_resources: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_gpu_resources: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_gpu_resources: FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
    namespace gpu = fuhglgraphics::gpu;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    gpu::GpuResourceRegistry reg;
    fuhgl::render::Mesh box;
    fuhgl::render::shapes::box(box, {0.8f, 0.8f, 0.8f}, {0.9f, 0.4f, 0.2f});
    fuhgl::render::Material mat = fuhgl::render::materials::pbr({0.9f, 0.35f, 0.15f}, 0.1f, 0.4f);
    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 1.f, 5.f};
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.items.push_back({&box, &mat, fuhgl::math::Mat4{}});
    scene.lights.push_back(fuhgl::render::Light::directional({-0.4f, -1.f, -0.3f}, {1.f, 1.f, 1.f}, 3.f));

    auto gb = [&]() { return reg.stats(gpu::ResourceCategory::GBuffer).bytes; };
    {
        DeferredRenderer renderer;
        renderer.setGpuRegistry(&reg);
        const int W = 320, H = 180;
        if (!renderer.create(W, H, 0)) return 1;
        renderer.enableShadows(512);
        scene.width = W;
        scene.height = H;
        scene.aspect = static_cast<float>(W) / H;
        renderer.render(scene);
        renderer.render(scene);
        std::fprintf(stderr, "%s", gpu::formatGpuMemory(reg, 6).c_str());

        // G-buffer: 4x RGBA8 (albedo, normal, pbr, matid) + RGBA16F + RG16F + D24 per pixel;
        // GLES/WebGL 2 add the decal source copies (albedo, normal, D24: 12 B/px, WG1a) because
        // the decal pass may not sample what it renders into there
        const std::size_t px = static_cast<std::size_t>(W) * H;
        const std::size_t gbPerPx = 32 + (fuhglgraphics::test::isGles() ? 12 : 0);
        expect(gb() == px * gbPerPx, "G-buffer bytes = 32 B/px (+12 on GLES/WebGL)");
        expect(reg.stats(gpu::ResourceCategory::Output).bytes == px * 4, "output RGBA8");
        expect(reg.stats(gpu::ResourceCategory::Reflection).bytes > 0, "reflection targets");
        expect(reg.stats(gpu::ResourceCategory::Shadow).bytes == 512u * 512u * 4u, "512^2 D24 shadow map");
        const RenderGraphInfo gi = renderer.postGraphInfo();
#ifdef FUHGL_RENDER_GRAPH_F48
        expect(reg.stats(gpu::ResourceCategory::PostGraph).bytes == gi.allocatedBytes, "post graph = graph allocation");
#else
        expect(reg.stats(gpu::ResourceCategory::PostGraph).bytes == gi.ownedBytes(), "post graph = declared");
#endif
        expect(reg.stats(gpu::ResourceCategory::Internal).count >= 9, "dummies registered");
        // GL object labels (KHR_debug)
        if (fuhgl::gl::functions().glGetObjectLabel) {
            const std::string label = fuhgl::gl::getObjectLabel(fuhgl::gl::ObjectType::Texture, renderer.texAlbedo().id());
            expect(label == "FGG.gbuffer.albedo", "albedo texture labelled");
        }
        // the registry knows the GL names
        bool foundAlbedo = false;
        for (const gpu::ResourceRecord& r : reg.snapshot())
            if (r.name == "FGG.gbuffer.albedo") foundAlbedo = r.glName == renderer.texAlbedo().id() && r.width == W;
        expect(foundAlbedo, "albedo record carries GL name + size");

        // resize: re-registered at the new size, old registrations gone (no duplicates)
        const std::uint32_t liveBefore = reg.liveCount();
        renderer.resize(2 * W, 2 * H);
        renderer.render(scene);
        expect(gb() == 4 * px * gbPerPx, "G-buffer bytes follow resize");
        expect(reg.liveCount() == liveBefore, "same number of registrations after resize");
        expect(reg.peakBytes() >= reg.totalBytes(), "peak >= live");

        // a second registry: move everything over
        gpu::GpuResourceRegistry other;
        renderer.setGpuRegistry(&other);
        expect(reg.liveCount() == 0 && other.liveCount() == liveBefore, "registrations moved to the new registry");
        renderer.setGpuRegistry(&reg);
        expect(other.liveCount() == 0 && reg.liveCount() == liveBefore, "and back");
    }
    expect(reg.liveCount() == 0 && reg.totalBytes() == 0, "renderer destroyed -> registry empty");

    // MSAA: multisampled G-buffer + depth renderbuffer + resolve targets
    {
        DeferredRenderer msaa;
        msaa.setGpuRegistry(&reg);
        if (msaa.create(160, 90, 4) && fuhglgraphics::test::isGles()) {
            // GLES/WebGL 2: no multisampled textures -> the renderer drops MSAA (plain G-buffer)
            expect(fuhgl::gl::functions().glGetError() == 0, "MSAA request without GL error (GLES)");
            msaa.render(scene);
            expect(!msaa.effectEnabled(fuhglgraphics::render::Effect::Msaa), "MSAA off on GLES/WebGL 2");
            expect(gb() == 160u * 90u * 44u, "single-sampled G-buffer bytes (GLES)");
        } else if (msaa.effectEnabled(fuhglgraphics::render::Effect::Msaa)) {
            expect(fuhgl::gl::functions().glGetError() == 0, "MSAA create without GL error");
            msaa.render(scene);
            bool rb = false;
            for (const gpu::ResourceRecord& r : reg.snapshot())
                rb = rb || (r.kind == gpu::ResourceKind::Renderbuffer && r.samples == 4);
            expect(rb, "MSAA depth renderbuffer registered");
            const std::size_t px = 160u * 90u;
            // 4x MSAA colour (28 B/px x 4) + D24 texture + D24S8 renderbuffer x4 + resolve (28 B/px)
            expect(gb() == px * (28 * 4 + 4 + 4 * 4 + 28), "MSAA G-buffer bytes");
        }
    }
    expect(reg.liveCount() == 0, "MSAA renderer destroyed -> registry empty");
    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");
    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_gpu_resources: PASS\n");
    return 0;
}
