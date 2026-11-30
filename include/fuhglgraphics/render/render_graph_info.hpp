#pragma once

/// @file render_graph_info.hpp
/// @brief Read-only snapshot of a render graph (Milestone A / phase 2 groundwork): the
/// declared resources (size, format, VRAM estimate), the passes (inputs/outputs, whether
/// they ran last frame, CPU/GPU time) and the compiled execution order. Pure data + pure
/// helpers (no GL) — the editor's RenderGraph view, the MCP `render_graph` tool and the
/// tests consume it. Produced by DeferredRenderer::postGraphInfo().

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace fuhglgraphics::render {

/// @brief Bytes per texel of the internal formats used by the renderer (0 = unknown).
/// Values are GL enum constants, so this header does not pull in the GL headers.
inline std::size_t bytesPerTexel(std::uint32_t internalFormat) {
    switch (internalFormat) {
    case 0x8229: return 1;  // GL_R8
    case 0x822B: return 2;  // GL_RG8
    case 0x8058: return 4;  // GL_RGBA8
    case 0x8059: return 4;  // GL_RGB10_A2
    case 0x8C43: return 4;  // GL_SRGB8_ALPHA8
    case 0x822D: return 2;  // GL_R16F
    case 0x822F: return 4;  // GL_RG16F
    case 0x881A: return 8;  // GL_RGBA16F
    case 0x822E: return 4;  // GL_R32F
    case 0x8230: return 8;  // GL_RG32F
    case 0x8814: return 16; // GL_RGBA32F
    case 0x8C3A: return 4;  // GL_R11F_G11F_B10F
    case 0x81A5: return 2;  // GL_DEPTH_COMPONENT16
    case 0x81A6: return 4;  // GL_DEPTH_COMPONENT24 (padded)
    case 0x8CAC: return 4;  // GL_DEPTH_COMPONENT32F
    case 0x88F0: return 4;  // GL_DEPTH24_STENCIL8
    default: return 0;
    }
}

/// @brief Short format name for display ("RGBA16F", "?" when unknown).
inline const char* formatName(std::uint32_t internalFormat) {
    switch (internalFormat) {
    case 0x8229: return "R8";
    case 0x822B: return "RG8";
    case 0x8058: return "RGBA8";
    case 0x8059: return "RGB10_A2";
    case 0x8C43: return "SRGB8_A8";
    case 0x822D: return "R16F";
    case 0x822F: return "RG16F";
    case 0x881A: return "RGBA16F";
    case 0x822E: return "R32F";
    case 0x8230: return "RG32F";
    case 0x8814: return "RGBA32F";
    case 0x8C3A: return "R11G11B10F";
    case 0x81A5: return "D16";
    case 0x81A6: return "D24";
    case 0x8CAC: return "D32F";
    case 0x88F0: return "D24S8";
    default: return "?";
    }
}

struct RenderGraphInfo {
    struct Resource {
        std::string name;
        int width = 0, height = 0;
        std::uint32_t format = 0; ///< GL internal format (0 = unknown)
        bool external = false;    ///< borrowed (e.g. G-buffer) vs. owned by the graph
        std::string aliasOf;      ///< last frame: its writer was bypassed, readers got this one
        std::size_t bytes() const { return static_cast<std::size_t>(width) * height * bytesPerTexel(format); }
    };
    struct Pass {
        std::string name;
        std::vector<std::string> inputs, outputs;
        bool feedback = false;     ///< reads its own output (previous frame, TAA)
        bool passthrough = false;  ///< may be bypassed: output then aliases input 0
        bool ranLastFrame = false; ///< executed in the most recent render()
        double cpuMs = -1.0;       ///< rolling average, -1 = no sample yet
        double gpuMs = -1.0;       ///< rolling average, -1 = unavailable
    };
    std::vector<Resource> resources;
    std::vector<Pass> passes;  ///< declaration order
    std::vector<int> order;    ///< execution order (indices into passes)
    // A3 (FuhGLCore F48; zero/false without it)
    bool aliasing = false;           ///< transient aliasing active
    int allocatedTextures = 0;       ///< textures really allocated for owned resources
    std::size_t allocatedBytes = 0;  ///< their size (compare with ownedBytes())
    int undeclaredReads = 0;         ///< distinct undeclared (pass, resource) reads seen

    const Pass* findPass(const std::string& n) const {
        for (const Pass& p : passes) if (p.name == n) return &p;
        return nullptr;
    }
    const Resource* findResource(const std::string& n) const {
        for (const Resource& r : resources) if (r.name == n) return &r;
        return nullptr;
    }
    /// @brief VRAM estimate of the textures owned by the graph (externals excluded).
    std::size_t ownedBytes() const {
        std::size_t b = 0;
        for (const Resource& r : resources) if (!r.external) b += r.bytes();
        return b;
    }
    std::size_t externalBytes() const {
        std::size_t b = 0;
        for (const Resource& r : resources) if (r.external) b += r.bytes();
        return b;
    }
    /// @brief Every declared pass input/output names a declared resource.
    bool referencesValid() const {
        for (const Pass& p : passes) {
            for (const std::string& r : p.inputs) if (!findResource(r)) return false;
            for (const std::string& r : p.outputs) if (!findResource(r)) return false;
        }
        return true;
    }
};

/// @brief Graphviz DOT of the graph: passes = boxes (grey when skipped last frame, label
/// with GPU/CPU ms), resources = ellipses (size/format), edges = reads/writes.
inline std::string renderGraphToDot(const RenderGraphInfo& g) {
    auto q = [](const std::string& s) {
        std::string o = "\"";
        for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
        return o + "\"";
    };
    std::string o = "digraph RenderGraph {\n  rankdir=LR;\n  node [fontname=\"Helvetica\",fontsize=10];\n";
    char buf[160];
    for (const RenderGraphInfo::Resource& r : g.resources) {
        std::snprintf(buf, sizeof buf, "%s\\n%dx%d %s", r.name.c_str(), r.width, r.height, formatName(r.format));
        o += "  " + q("res:" + r.name) + " [shape=ellipse,label=" + q(buf) +
             (r.external ? ",style=dashed" : "") + "];\n";
        if (!r.aliasOf.empty()) // bypassed writer: readers were redirected to the source
            o += "  " + q("res:" + r.name) + " -> " + q("res:" + r.aliasOf) + " [style=dotted,label=\"alias\"];\n";
    }
    for (std::size_t k = 0; k < g.order.size(); ++k) {
        const int pi = g.order[k];
        if (pi < 0 || pi >= static_cast<int>(g.passes.size())) continue;
        const RenderGraphInfo::Pass& p = g.passes[static_cast<std::size_t>(pi)];
        if (p.gpuMs >= 0.0)
            std::snprintf(buf, sizeof buf, "#%zu %s\\ngpu %.3f ms", k, p.name.c_str(), p.gpuMs);
        else if (p.cpuMs >= 0.0)
            std::snprintf(buf, sizeof buf, "#%zu %s\\ncpu %.3f ms", k, p.name.c_str(), p.cpuMs);
        else
            std::snprintf(buf, sizeof buf, "#%zu %s", k, p.name.c_str());
        o += "  " + q("pass:" + p.name) + " [shape=box,label=" + q(buf) +
             (p.ranLastFrame ? ",style=filled,fillcolor=\"#cfe8ff\"" : ",style=filled,fillcolor=\"#dddddd\",fontcolor=\"#777777\"") +
             "];\n";
        for (const std::string& in : p.inputs) o += "  " + q("res:" + in) + " -> " + q("pass:" + p.name) + ";\n";
        for (const std::string& out : p.outputs)
            o += "  " + q("pass:" + p.name) + " -> " + q("res:" + out) + (p.feedback ? " [style=bold]" : "") + ";\n";
    }
    o += "}\n";
    return o;
}

/// @brief Compact JSON (passes in execution order + resources + VRAM totals).
inline std::string renderGraphToJson(const RenderGraphInfo& g) {
    auto str = [](const std::string& s) {
        std::string o = "\"";
        for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
        return o + "\"";
    };
    auto num = [](double v) { char b[32]; std::snprintf(b, sizeof b, "%.4f", v); return std::string(b); };
    auto list = [&](const std::vector<std::string>& v) {
        std::string o = "[";
        for (std::size_t i = 0; i < v.size(); ++i) o += (i ? "," : "") + str(v[i]);
        return o + "]";
    };
    std::string o = "{\"passes\":[";
    bool first = true;
    for (int pi : g.order) {
        if (pi < 0 || pi >= static_cast<int>(g.passes.size())) continue;
        const RenderGraphInfo::Pass& p = g.passes[static_cast<std::size_t>(pi)];
        o += (first ? "" : ",");
        first = false;
        o += "{\"name\":" + str(p.name) + ",\"inputs\":" + list(p.inputs) + ",\"outputs\":" + list(p.outputs) +
             ",\"feedback\":" + (p.feedback ? "true" : "false") + ",\"passthrough\":" + (p.passthrough ? "true" : "false") + ",\"ran\":" + (p.ranLastFrame ? "true" : "false") +
             ",\"cpuMs\":" + num(p.cpuMs) + ",\"gpuMs\":" + num(p.gpuMs) + "}";
    }
    o += "],\"resources\":[";
    for (std::size_t i = 0; i < g.resources.size(); ++i) {
        const RenderGraphInfo::Resource& r = g.resources[i];
        o += (i ? "," : "");
        o += "{\"name\":" + str(r.name) + ",\"width\":" + std::to_string(r.width) + ",\"height\":" +
             std::to_string(r.height) + ",\"format\":" + str(formatName(r.format)) + ",\"external\":" +
             (r.external ? "true" : "false") + ",\"aliasOf\":" + str(r.aliasOf) + ",\"bytes\":" + std::to_string(r.bytes()) + "}";
    }
    o += "],\"ownedBytes\":" + std::to_string(g.ownedBytes()) + ",\"externalBytes\":" + std::to_string(g.externalBytes()) +
         ",\"aliasing\":" + (g.aliasing ? "true" : "false") + ",\"allocatedTextures\":" + std::to_string(g.allocatedTextures) +
         ",\"allocatedBytes\":" + std::to_string(g.allocatedBytes) + ",\"undeclaredReads\":" + std::to_string(g.undeclaredReads) + "}";
    return o;
}

} // namespace fuhglgraphics::render
