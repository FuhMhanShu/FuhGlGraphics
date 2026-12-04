// Unit tests for the Milestone A frame profiler (CPU path, no GL context) and the
// render-graph introspection helpers (RenderGraphInfo, DOT/JSON export).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/render/deferred_renderer.hpp>
#include <fuhglgraphics/render/gpu_profiler.hpp>
#include <fuhglgraphics/render/render_graph_info.hpp>

#include <string>

using namespace fuhglgraphics::render;

namespace {

void profilerCpuPath() {
    GpuProfiler prof;
    prof.create(/*useGl=*/false); // CPU timing only: no GL calls at all
    CHECK(!prof.gpuTimingAvailable());
    CHECK(!prof.latest().valid());

    // push/pop outside a frame is ignored
    prof.push("stray");
    prof.pop();

    prof.beginFrame();
    prof.counters().drawCalls = 7;
    prof.counters().triangles = 1234;
    prof.push("gbuffer");
    prof.pop();
    prof.push("post");
    prof.push("lighting");
    prof.pop();
    prof.push("tonemap");
    prof.pop();
    prof.pop();
    prof.endFrame();

    const FrameProfile f = prof.latest(); // CPU-only resolves at endFrame() (copy: latest() moves on)
    CHECK(f.valid());
    CHECK(f.frame == 1);
    CHECK(f.gpuMs < 0.0);
    CHECK(f.scopes.size() == 4);
    CHECK(f.counters.drawCalls == 7);
    CHECK(f.counters.triangles == 1234);
    const ProfileScope* post = f.find("post");
    const ProfileScope* lighting = f.find("lighting");
    CHECK(post && lighting);
    if (post && lighting) {
        CHECK(post->depth == 0);
        CHECK(lighting->depth == 1);
        CHECK(f.scopes[static_cast<std::size_t>(lighting->parent)].name == "post");
        CHECK(lighting->gpuMs < 0.0);
        CHECK(post->cpuMs >= lighting->cpuMs);
    }
    CHECK(f.scopes[0].name == "gbuffer" && f.scopes[0].parent == -1);

    // counters reset per frame; unbalanced push is closed at endFrame()
    prof.beginFrame();
    CHECK(prof.counters().drawCalls == 0);
    prof.push("open");
    prof.endFrame();
    CHECK(prof.latest().frame == 2);
    CHECK(prof.latest().scopes.size() == 1);
    CHECK(prof.averages().frames() == 2);

    // disabled: everything is a no-op, latest stays at frame 2
    prof.setEnabled(false);
    prof.beginFrame();
    prof.push("x");
    prof.pop();
    prof.endFrame();
    CHECK(prof.latest().frame == 2);

    // null-safe guard
    { ProfileScopeGuard g(nullptr, "nothing"); }

    // text + JSON
    const std::string txt = formatFrameProfile(f);
    CHECK(txt.find("lighting") != std::string::npos);
    CHECK(txt.find("gpu      n/a") != std::string::npos);
    const std::string js = frameProfileToJson(f);
    CHECK(js.find("\"drawCalls\":7") != std::string::npos);
    CHECK(js.find("\"name\":\"tonemap\"") != std::string::npos);
    CHECK(js.front() == '{' && js.back() == '}');
}

void accumulator() {
    ProfileAccumulator acc(2); // window of 2 frames
    FrameProfile a;
    a.frame = 1;
    a.cpuMs = 2.0;
    a.scopes.push_back({"lighting", 0, -1, 1.0, 4.0});
    acc.add(a);
    const ScopeAverage* l = acc.find("lighting");
    CHECK(l != nullptr);
    if (l) {
        CHECK_NEAR(l->cpuMs, 1.0, 1e-12);
        CHECK_NEAR(l->gpuMs, 4.0, 1e-12);
    }
    FrameProfile b = a;
    b.frame = 2;
    b.cpuMs = 4.0;
    b.scopes[0].cpuMs = 3.0;
    b.scopes[0].gpuMs = -1.0; // unavailable sample: GPU mean over the available ones only
    acc.add(b);
    l = acc.find("lighting");
    if (l) {
        CHECK_NEAR(l->cpuMs, 2.0, 1e-12);
        CHECK_NEAR(l->cpuMaxMs, 3.0, 1e-12);
        CHECK_NEAR(l->gpuMs, 4.0, 1e-12);
        CHECK(l->samples == 2);
    }
    CHECK_NEAR(acc.frameCpuMs(), 3.0, 1e-12);
    // a spike (e.g. first-use shader compile) leaves the window after `window` frames
    FrameProfile c = a;
    c.frame = 3;
    c.scopes[0].cpuMs = 5.0;
    c.scopes[0].gpuMs = 6.0;
    acc.add(c); // window now {3, 5} for cpu, {-1, 6} for gpu
    l = acc.find("lighting");
    if (l) {
        CHECK_NEAR(l->cpuMs, 4.0, 1e-12);
        CHECK_NEAR(l->gpuMs, 6.0, 1e-12);
        CHECK_NEAR(l->gpuMaxMs, 6.0, 1e-12);
    }
    acc.add(FrameProfile{}); // invalid frame ignored
    CHECK(acc.frames() == 3);
    acc.clear();
    CHECK(acc.frames() == 0 && acc.scopes().empty());
}

void graphInfo() {
    CHECK(bytesPerTexel(0x881A) == 8); // RGBA16F
    CHECK(bytesPerTexel(0x8058) == 4); // RGBA8
    CHECK(bytesPerTexel(0x822F) == 4); // RG16F
    CHECK(bytesPerTexel(0x1234) == 0);
    CHECK(std::string(formatName(0x881A)) == "RGBA16F");

    RenderGraphInfo g;
    g.resources.push_back({"gDepth", 100, 50, 0x81A6, true});
    g.resources.push_back({"hdr", 100, 50, 0x881A, false});
    g.resources.push_back({"ldr", 200, 100, 0x8058, false});
    RenderGraphInfo::Pass lighting;
    lighting.name = "lighting";
    lighting.inputs = {"gDepth"};
    lighting.outputs = {"hdr"};
    lighting.ranLastFrame = true;
    lighting.gpuMs = 0.25;
    RenderGraphInfo::Pass tonemap;
    tonemap.name = "tonemap";
    tonemap.inputs = {"hdr"};
    tonemap.outputs = {"ldr"};
    g.passes = {lighting, tonemap};
    g.order = {0, 1};
    CHECK(g.referencesValid());
    CHECK(g.ownedBytes() == 100u * 50u * 8u + 200u * 100u * 4u);
    CHECK(g.externalBytes() == 100u * 50u * 4u);
    CHECK(g.findPass("tonemap") && !g.findPass("nope"));

    const std::string dot = renderGraphToDot(g);
    CHECK(dot.rfind("digraph RenderGraph {", 0) == 0);
    CHECK(dot.find("\"res:hdr\" -> \"pass:tonemap\"") != std::string::npos);
    CHECK(dot.find("\"pass:lighting\" -> \"res:hdr\"") != std::string::npos);
    CHECK(dot.find("gpu 0.250 ms") != std::string::npos);
    CHECK(dot.find("style=dashed") != std::string::npos); // external resource
    const std::string js = renderGraphToJson(g);
    CHECK(js.find("\"name\":\"lighting\"") < js.find("\"name\":\"tonemap\""));
    CHECK(js.find("\"ran\":true") != std::string::npos);
    CHECK(js.find("\"ownedBytes\":120000") != std::string::npos);

    // A2: alias of a bypassed writer shows up in DOT + JSON
    g.resources[2].aliasOf = "hdr";
    g.passes[1].passthrough = true;
    CHECK(renderGraphToDot(g).find("\"res:ldr\" -> \"res:hdr\" [style=dotted,label=\"alias\"]") != std::string::npos);
    CHECK(renderGraphToJson(g).find("\"aliasOf\":\"hdr\"") != std::string::npos);
    CHECK(renderGraphToJson(g).find("\"passthrough\":true") != std::string::npos);
    g.aliasing = true;
    g.allocatedTextures = 3;
    CHECK(renderGraphToJson(g).find("\"aliasing\":true,\"allocatedTextures\":3") != std::string::npos);

    g.passes[1].inputs.push_back("missing");
    CHECK(!g.referencesValid());

    // a renderer that was never created has an empty graph (no GL needed)
    DeferredRenderer r;
    const RenderGraphInfo none = r.postGraphInfo();
    CHECK(none.passes.empty() && none.order.empty());
    const RenderGraphInfo noneFrame = r.frameGraphInfo(); // A5: same for the whole frame
    CHECK(noneFrame.passes.empty() && noneFrame.order.empty());
    CHECK(!r.profiler().latest().valid());
}

} // namespace

void runProfilerTests() {
    profilerCpuPath();
    accumulator();
    graphInfo();
}
