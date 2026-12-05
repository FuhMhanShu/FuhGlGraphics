#include "profiler.hpp"

#include <cstdio>

namespace fuhglgraphics::editor {

namespace {

const char* resetName(render::TemporalReset r) {
    switch (r) {
    case render::TemporalReset::Manual: return "manual";
    case render::TemporalReset::Resize: return "resize";
    case render::TemporalReset::CameraCut: return "camera cut";
    case render::TemporalReset::Disabled: return "disabled";
    default: return "none";
    }
}

io::Json num(double v) {
    io::Json j;
    j.type = io::Json::Type::Number;
    j.number = v;
    return j;
}
io::Json boolean(bool b) {
    io::Json j;
    j.type = io::Json::Type::Bool;
    j.boolean = b;
    return j;
}
io::Json str(const std::string& s) {
    io::Json j;
    j.type = io::Json::Type::String;
    j.str = s;
    return j;
}

} // namespace

std::string formatProfile(const render::DeferredRenderer& r) {
    const render::RenderGraphInfo info = r.postGraphInfo();
    std::string out;
    char line[200];
    std::snprintf(line, sizeof line, "frame %.2f ms (%d x %d)\n", static_cast<double>(r.lastFrameMs()), r.internalWidth(),
                  r.internalHeight());
    out += line;
    out += "pass                      cpu ms   gpu ms\n";
    double cpu = 0, gpu = 0;
    for (int idx : info.order) {
        if (idx < 0 || static_cast<std::size_t>(idx) >= info.passes.size()) continue;
        const auto& p = info.passes[static_cast<std::size_t>(idx)];
        if (!p.ranLastFrame) continue;
        char c[16] = "-", g[16] = "-";
        if (p.cpuMs >= 0) { std::snprintf(c, sizeof c, "%.3f", p.cpuMs); cpu += p.cpuMs; }
        if (p.gpuMs >= 0) { std::snprintf(g, sizeof g, "%.3f", p.gpuMs); gpu += p.gpuMs; }
        std::snprintf(line, sizeof line, "%-24s %8s %8s%s\n", p.name.c_str(), c, g, p.feedback ? "  (feedback)" : "");
        out += line;
    }
    std::snprintf(line, sizeof line, "%-24s %8.3f %8.3f\n", "total (passes)", cpu, gpu);
    out += line;
    std::snprintf(line, sizeof line, "graph VRAM: %.1f MB owned, %.1f MB allocated%s, undeclared reads %d\n",
                  static_cast<double>(info.ownedBytes()) / 1048576.0, static_cast<double>(info.allocatedBytes) / 1048576.0,
                  info.aliasing ? " (aliasing)" : "", info.undeclaredReads);
    out += line;
    const auto& t = r.temporal();
    std::snprintf(line, sizeof line, "temporal: frame %llu, history %s, last reset %s, cuts %u\n",
                  static_cast<unsigned long long>(t.frameIndex()), t.valid() ? "valid" : "empty", resetName(t.lastReset()),
                  t.resetCount(render::TemporalReset::CameraCut));
    out += line;
    const auto& c = r.clusterStats();
    if (c.active) {
        std::snprintf(line, sizeof line, "clusters: %d lights (%d global), %d clusters, avg %.1f / max %d, build %.2f ms\n", c.lights,
                      c.globalLights, c.clusters, static_cast<double>(c.avgPerCluster), c.maxPerCluster, c.buildMs);
        out += line;
    } else {
        out += "clusters: off\n";
    }
    return out;
}

io::Json profileStatsJson(const render::DeferredRenderer& r) {
    io::Json j;
    j.type = io::Json::Type::Object;
    j.obj["frameMs"] = num(r.lastFrameMs());
    io::Json t;
    t.type = io::Json::Type::Object;
    const auto& th = r.temporal();
    t.obj["frameIndex"] = num(static_cast<double>(th.frameIndex()));
    t.obj["historyValid"] = boolean(th.valid());
    t.obj["lastReset"] = str(resetName(th.lastReset()));
    t.obj["cameraCuts"] = num(th.resetCount(render::TemporalReset::CameraCut));
    j.obj["temporal"] = t;
    io::Json c;
    c.type = io::Json::Type::Object;
    const auto& cs = r.clusterStats();
    c.obj["active"] = boolean(cs.active);
    c.obj["lights"] = num(cs.lights);
    c.obj["clusters"] = num(cs.clusters);
    c.obj["entries"] = num(cs.entries);
    c.obj["maxPerCluster"] = num(cs.maxPerCluster);
    c.obj["avgPerCluster"] = num(cs.avgPerCluster);
    c.obj["buildMs"] = num(cs.buildMs);
    j.obj["clusters"] = c;
    return j;
}

} // namespace fuhglgraphics::editor
