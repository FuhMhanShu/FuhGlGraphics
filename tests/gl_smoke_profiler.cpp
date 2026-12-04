// Headless smoke test (label "gl_context") for the Milestone A frame profiler and the
// post-graph introspection of fuhglgraphics::render::DeferredRenderer. Renders a small lit
// scene for several frames and verifies: profiler scopes (top-level stages + one child per
// executed post pass), GPU timestamps when the driver has timer queries, draw/triangle/pass
// counters, the graph snapshot (execution order, ran flags, VRAM estimate, DOT/JSON) and
// that disabling the profiler changes nothing in the image. Prints the per-pass timings —
// the measurement baseline for the render-graph work. Skips (77) without GL >= 3.3.

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/render/gpu_profiler.hpp>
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
    if (!window.create("gl_smoke_profiler", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_profiler: no GL context — SKIP\n");
        return false;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "gl_smoke_profiler: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "gl_smoke_profiler: FAIL %s\n", what);
        ++failures;
    }
}

} // namespace

int main() {
    using namespace fuhglgraphics::render;
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    const int W = 320, H = 180;
    DeferredRenderer renderer;
    if (!renderer.create(W, H, 0)) {
        std::fprintf(stderr, "gl_smoke_profiler: create failed\n");
        return 1;
    }
    renderer.enableShadows(512);
    renderer.setEffectEnabled(Effect::Ssao, true);
    renderer.setEffectEnabled(Effect::Bloom, true);

    fuhgl::render::Mesh box, ground;
    fuhgl::render::shapes::box(box, {0.8f, 0.8f, 0.8f}, {0.9f, 0.4f, 0.2f});
    fuhgl::render::shapes::quad(ground, 8.f, {0.35f, 0.4f, 0.38f});
    fuhgl::render::Material boxMat = fuhgl::render::materials::pbr({0.9f, 0.35f, 0.15f}, 0.1f, 0.4f);
    fuhgl::render::Material groundMat = fuhgl::render::materials::pbr({0.4f, 0.45f, 0.4f}, 0.f, 0.9f);
    fuhgl::FirstPersonCamera cam;
    cam.position = {0.f, 2.2f, 6.f};
    cam.pitch = -0.22f;
    fuhgl::render::SceneView scene;
    scene.camera = &cam;
    scene.width = W;
    scene.height = H;
    scene.aspect = static_cast<float>(W) / static_cast<float>(H);
    scene.items.push_back({&ground, &groundMat, fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f)});
    scene.items.push_back({&box, &boxMat, fuhgl::math::translate({0.f, 0.8f, 0.f})});
    scene.lights.push_back(fuhgl::render::Light::directional({-0.4f, -1.f, -0.3f}, {1.f, 0.9f, 0.75f}, 3.f));
    renderer.setShadowSceneBounds({0.f, 0.f, 0.f}, 12.f);

    const int kFrames = 40; // > the 32-frame window, so the first-use shader-compile spike drops out
    for (int i = 0; i < kFrames; ++i) renderer.render(scene);
    GpuProfiler& prof = renderer.profiler();
    prof.flush();
    const FrameProfile& f = prof.latest();
    std::fprintf(stderr, "gl_smoke_profiler: renderer '%s', GPU timing %s\n%s",
                 fuhgl::gl::queryDeviceInfo().renderer.c_str(), prof.gpuTimingAvailable() ? "on" : "off",
                 formatFrameProfile(f).c_str());

    expect(f.valid() && f.frame == static_cast<std::uint64_t>(kFrames), "latest frame after flush");
    for (const char* top : {"shadows", "gbuffer", "post"}) {
        const ProfileScope* s = f.find(top);
        expect(s && s->depth == 0, top);
    }
    for (const char* pass : {"ssao", "lighting", "bloom", "taa", "tonemap", "present"}) {
        const ProfileScope* s = f.find(pass);
        expect(s && s->depth == 1 && f.scopes[static_cast<std::size_t>(s->parent)].name == "post", pass);
    }
    expect(f.find("glass") == nullptr && f.find("fire") == nullptr, "inactive passes not profiled");
    expect(f.counters.drawCalls == 2, "2 G-buffer draw calls");
    expect(f.counters.triangles == 12 + 2, "box 12 + quad 2 triangles");
    expect(f.counters.passesRun > 5 && f.counters.passesSkipped >= 3, "pass counters");
    if (prof.gpuTimingAvailable()) {
        expect(f.gpuMs > 0.0, "frame GPU time");
        const ProfileScope* l = f.find("lighting");
        expect(l && l->gpuMs >= 0.0, "lighting GPU time");
        const ProfileScope* post = f.find("post");
        expect(post && l && post->gpuMs + 1e-3 >= l->gpuMs, "nested GPU <= parent");
    }
    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");

    // --- render-graph snapshot ---
    const RenderGraphInfo g = renderer.postGraphInfo();
    expect(g.referencesValid(), "graph references valid");
    expect(!g.passes.empty() && g.order.size() == g.passes.size(), "order covers all passes");
    const RenderGraphInfo::Pass* lighting = g.findPass("lighting");
    const RenderGraphInfo::Pass* glass = g.findPass("glass");
    expect(lighting && lighting->ranLastFrame && lighting->cpuMs >= 0.0, "lighting ran + timed");
    expect(glass && !glass->ranLastFrame, "glass skipped");
    // order: lighting before tonemap before present
    auto pos = [&](const char* n) {
        for (std::size_t k = 0; k < g.order.size(); ++k)
            if (g.passes[static_cast<std::size_t>(g.order[k])].name == n) return static_cast<int>(k);
        return -1;
    };
    expect(pos("ssao") < pos("lighting") && pos("lighting") < pos("tonemap") && pos("tonemap") < pos("present"),
           "execution order");
    const RenderGraphInfo::Resource* hdr = g.findResource("hdr");
    expect(hdr && hdr->width == W && hdr->height == H && hdr->bytes() == static_cast<std::size_t>(W) * H * 8,
           "hdr resource size/format");
    const std::string dot = renderGraphToDot(g);
    expect(dot.find("\"pass:lighting\" -> \"res:hdr\"") != std::string::npos, "DOT edge");
    std::size_t hdrChain = 0;
    for (const auto& r : g.resources)
        if (!r.external && r.format == 0x881A && r.width == W) ++hdrChain;
    std::fprintf(stderr,
                 "gl_smoke_profiler: post graph %zu passes, %zu resources, owned %.2f MiB (%zu full-res RGBA16F "
                 "targets), external %.2f MiB at %dx%d\n",
                 g.passes.size(), g.resources.size(), g.ownedBytes() / 1048576.0, hdrChain,
                 g.externalBytes() / 1048576.0, W, H);
    for (int pi : g.order) {
        const auto& p = g.passes[static_cast<std::size_t>(pi)];
        std::fprintf(stderr, "  %-10s %s cpu %7.3f ms gpu %7.3f ms\n", p.name.c_str(), p.ranLastFrame ? "run " : "skip",
                     p.cpuMs, p.gpuMs);
    }

    // --- A5 whole-frame snapshot: the pre-graph passes (reflection, shadows, gbuffer) in
    // front of the post chain, one order, same data model ---
    {
        const RenderGraphInfo fg = renderer.frameGraphInfo();
        expect(fg.referencesValid(), "frame graph references valid");
        expect(fg.order.size() == fg.passes.size(), "frame order covers all passes");
        expect(fg.findResource("refl") && fg.findResource("refl")->external, "frame resource refl");
        expect(fg.findResource("shadowMaps") && fg.findResource("shadowMaps")->external, "frame resource shadowMaps");
        const RenderGraphInfo::Pass* fgb = fg.findPass("gbuffer");
        const RenderGraphInfo::Pass* fsh = fg.findPass("shadows");
        const RenderGraphInfo::Pass* frl = fg.findPass("reflection");
        expect(fgb && fgb->ranLastFrame, "gbuffer ran (frame pass)");
        expect(fsh && fsh->ranLastFrame, "shadows ran (frame pass)");
        expect(frl && !frl->ranLastFrame, "reflection skipped without water");
        auto fpos = [&](const char* n) {
            for (std::size_t k = 0; k < fg.order.size(); ++k)
                if (fg.passes[static_cast<std::size_t>(fg.order[k])].name == n) return static_cast<int>(k);
            return -1;
        };
        expect(fpos("shadows") < fpos("gbuffer") && fpos("gbuffer") < fpos("lighting") &&
                   fpos("lighting") < fpos("present"),
               "frame execution order");
        // A5: the frame passes are real passes of the render graph (FuhGLCore F50), run first
        // in declaration order — not a separately merged list
        fuhgl::render::RenderGraph& graph = renderer.postGraph();
        expect(graph.passSelfTargeted("reflection") && graph.passSelfTargeted("shadows") &&
                   graph.passSelfTargeted("gbuffer") && !graph.passSelfTargeted("lighting"),
               "frame passes are self-targeted graph passes");
        expect(fpos("reflection") == 0 && fpos("shadows") == 1 && fpos("gbuffer") == 2,
               "reflection -> shadows -> gbuffer lead the execution order (stable resolver)");
        expect(fg.passes.size() == renderer.postGraphInfo().passes.size() &&
                   graph.passCount() == static_cast<int>(fg.passes.size()),
               "one graph: frameGraphInfo == postGraphInfo == the compiled graph");
        std::fprintf(stderr, "gl_smoke_profiler: frame graph %zu passes, %zu resources\n",
                     fg.passes.size(), fg.resources.size());
    }

    // --- A2 pass routing: passes whose effect is off / without content are bypassed and
    // their outputs alias the upstream resource ---
    for (const char* n : {"hbao", "gi", "ssr", "water", "particles", "volumetric", "flare", "upscale", "ca", "dof"}) {
        const RenderGraphInfo::Pass* p = g.findPass(n);
        expect(p && !p->ranLastFrame && p->passthrough == (std::string(n) != "hbao"), n);
    }
    for (const char* n : {"ssao", "lighting", "bloom", "taa", "tonemap", "present"}) {
        const RenderGraphInfo::Pass* p = g.findPass(n);
        expect(p && p->ranLastFrame, n);
    }
    {
        const RenderGraphInfo::Resource* hdrS = g.findResource("hdrS");
        const RenderGraphInfo::Resource* hdrV = g.findResource("hdrV");
        const RenderGraphInfo::Resource* dof = g.findResource("dof");
        const RenderGraphInfo::Resource* hdrB = g.findResource("hdrB");
        expect(hdrS && hdrS->aliasOf == "hdr", "hdrS aliases hdr (gi + ssr bypassed)");
        expect(hdrV && hdrV->aliasOf == "hdr", "hdrV aliases hdr (transparents + fog bypassed)");
        expect(dof && dof->aliasOf == "taa", "dof aliases taa (upscale + ca + dof bypassed)");
        expect(hdrB && hdrB->aliasOf.empty(), "bloom output is real");
        expect(dot.find("[style=dotted,label=\"alias\"]") != std::string::npos, "DOT alias edge");
    }
    // AO: turning SSAO off writes the neutral 1.0 once, then the pass is skipped and the
    // target keeps 1.0 (texSsao() contract unchanged)
    {
        renderer.setEffectEnabled(Effect::Ssao, false);
        renderer.render(scene);
        expect(renderer.postGraphInfo().findPass("ssao")->ranLastFrame, "ssao runs once to neutralize");
        renderer.render(scene);
        expect(!renderer.postGraphInfo().findPass("ssao")->ranLastFrame, "ssao skipped afterwards");
        fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0);
        fuhgl::gl::functions().glBindTexture(fuhgl::gl::GL_TEXTURE_2D, renderer.texSsao().id());
        std::vector<float> ao(static_cast<std::size_t>(W) * H * 2, 0.f);
        fuhgl::gl::getTexImage(fuhgl::gl::GL_TEXTURE_2D, 0, fuhgl::gl::GL_RG, fuhgl::gl::GL_FLOAT, ao.data());
        expect(ao[(static_cast<std::size_t>(H / 2) * W + W / 2) * 2] == 1.f, "ssao target holds 1.0 when off");
        renderer.setEffectEnabled(Effect::Ssao, true);
        renderer.render(scene);
        expect(renderer.postGraphInfo().findPass("ssao")->ranLastFrame, "ssao runs again when on");
    }
    // render scale < 1: the upscale pass must run (sizes differ)
    renderer.setRenderScale(0.5f);
    renderer.render(scene);
    expect(renderer.postGraphInfo().findPass("upscale")->ranLastFrame, "upscale runs at scale 0.5");
    renderer.setRenderScale(1.f);
    renderer.render(scene);

    // --- A3 transient aliasing (FuhGLCore F48): fewer textures, identical frames ---
    {
        auto frame = [&]() {
            std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4);
            renderer.output().bind();
            fuhgl::gl::readPixels(0, 0, W, H, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
            fuhgl::Framebuffer::unbind();
            return px;
        };
        renderer.setEffectEnabled(Effect::Taa, false); // no history: frames comparable
        const bool aliasingAvailable = renderer.transientAliasing();
        renderer.setTransientAliasing(true);
        renderer.render(scene);
        renderer.render(scene);
        const auto aliased = frame();
        const RenderGraphInfo ga = renderer.postGraphInfo();
        renderer.setTransientAliasing(false);
        renderer.render(scene);
        renderer.render(scene);
        const auto plain = frame();
        const RenderGraphInfo gp = renderer.postGraphInfo();
        renderer.setTransientAliasing(true);
        std::fprintf(stderr,
                     "gl_smoke_profiler: aliasing %s: %d textures %.2f MiB (plain %d textures %.2f MiB), "
                     "undeclared reads %d\n",
                     aliasingAvailable ? "on" : "unavailable", ga.allocatedTextures, ga.allocatedBytes / 1048576.0,
                     gp.allocatedTextures, gp.allocatedBytes / 1048576.0, ga.undeclaredReads);
        expect(aliased == plain, "aliasing leaves the frame bit-identical");
        if (aliasingAvailable) {
            expect(ga.aliasing && !gp.aliasing, "aliasing flag");
            expect(ga.undeclaredReads == 0 && gp.undeclaredReads == 0, "no undeclared reads");
            expect(ga.allocatedBytes * 2 < gp.allocatedBytes, "aliasing at least halves the graph VRAM");
        }
        renderer.setEffectEnabled(Effect::Taa, true);
    }

    // --- the profiler must not change the image ---
    auto center = [&]() {
        renderer.output().bind();
        unsigned char px[4] = {0, 0, 0, 0};
        fuhgl::gl::readPixels(W / 2, H / 2, 1, 1, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px);
        fuhgl::Framebuffer::unbind();
        return (px[0] << 16) | (px[1] << 8) | px[2];
    };
    renderer.setEffectEnabled(Effect::Taa, false); // deterministic frames (no jitter history)
    renderer.render(scene);
    const int withProfiler = center();
    prof.setEnabled(false);
    renderer.render(scene);
    const int withoutProfiler = center();
    expect(withProfiler == withoutProfiler && withProfiler != 0, "profiler does not change the image");
    const std::uint64_t frozen = prof.latest().frame;
    renderer.render(scene);
    expect(prof.latest().frame == frozen, "disabled profiler records nothing");

    if (failures) return 1;
    std::fprintf(stderr, "gl_smoke_profiler: PASS (GL %d.%d)\n", renderer.glMajor(), renderer.glMinor());
    return 0;
}
