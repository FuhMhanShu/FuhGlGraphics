#pragma once
// Profiler text for the editor's Profiler tab and the MCP `render_graph_info` extras:
// render-graph pass timings + resources, frame time, temporal state, clustered-lighting stats.

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/render/deferred_renderer.hpp>

#include <string>

namespace fuhglgraphics::editor {

/// @brief Multi-line human-readable profile of the renderer's last frame(s).
std::string formatProfile(const render::DeferredRenderer& r);
/// @brief Same extras as JSON object (frameMs, temporal, clusters) for `render_graph_info`.
io::Json profileStatsJson(const render::DeferredRenderer& r);

} // namespace fuhglgraphics::editor
