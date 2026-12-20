#pragma once

/// @file tool_catalog.hpp
/// @brief G12 MCP tool catalog (Qt-free, unit-testable): the tools the FuhGlGraphics
/// MCP server (mcp/mcp_server.hpp) and the asset creator expose over `tools/list` /
/// `tools/call`. Besides the scene-editing ops, the catalog makes the **procedural
/// functions** (G24–G31: noise, marching cubes, L-systems, WFC, voronoi, SDF/fractals,
/// creatures, world generator) and the **deferred renderer settings** (render::Effect
/// toggles + scene::EffectParams, incl. the G13 water parameters) accessible to an LLM.
///
/// `callTool()` executes one `tools/call` against a ToolHost: pure CPU for scene ops,
/// render settings, water params and procedural *data*; attaching generated geometry to
/// the scene needs the host's GL resolvers (meshResolver / meshDataResolver), otherwise
/// the tools return the generated data only ("attached": false).
///
/// Conventions: bool + error string, never exceptions; namespace fuhglgraphics::mcp.

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/render/render_graph_info.hpp>
#include <fuhglgraphics/scene/effects.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/scene/serialize.hpp>
#include <fuhglgraphics/water/water_surface.hpp>

#include <fuhgl/render/mesh.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::world { class WorldSimulation; }
namespace fuhglgraphics::assets { class AssetDatabase; }
namespace fuhglgraphics::weather { class WeatherSystem; }
namespace fuhglgraphics::procedural { struct GeneratedWorld; }

namespace fuhglgraphics::mcp {

/// @brief Everything a tools/call may touch (bound by the host: the Qt asset creator
/// binds its document + GL; the standalone mcp_server binds a plain CPU scene).
struct ToolHost {
    scene::Scene* scene = nullptr;          ///< target scene graph (scene_* tools)
    scene::Effects* effects = nullptr;      ///< render-settings target (render_* tools, e.g. &root().effects)
    water::WaterSurface* water = nullptr;   ///< G13 water surface (water_* tools)
    /// @brief Optional command stack (phase 13a). When bound, the scene mutation tools
    /// (scene_add_node / scene_remove_node / scene_set_trs / scene_add_shape /
    /// scene_add_light) execute through undoable commands and appear in the log — the
    /// `AI -> MCP -> Command -> Engine` seam; command_undo / command_redo / command_log
    /// need it. Null = the tools mutate the scene directly (backwards compatible).
    command::CommandStack* commands = nullptr;
    /// @brief Optional coupled world simulation (13d sim_* tools: query + control).
    world::WorldSimulation* simulation = nullptr;
    /// @brief Optional weather system (13d weather_* tools: state + parameters).
    weather::WeatherSystem* weather = nullptr;
    /// @brief Optional asset database (asset_list / asset_info / asset_import tools).
    assets::AssetDatabase* assets = nullptr;
    /// @brief Optional world registry (editor: one per document): `procedural_worldgen` publishes the
    /// generated world under its node name after attaching it; `world_spawn_life` looks it up to plan
    /// where humans and creatures can stand. Empty = the world is not kept after the call (the
    /// life tool then reports "no generated world").
    std::function<void(const std::string& node, std::shared_ptr<const procedural::GeneratedWorld>)> worldPublish;
    std::function<std::shared_ptr<const procedural::GeneratedWorld>(const std::string& node)> worldLookup;
    /// @brief B3d: the scene_select selection as "root/a/b" paths (resolved lazily against the
    /// scene's runtime view; paths of removed nodes stay listed with exists:false).
    std::vector<std::string> selection;
    /// @brief Shape-spec -> GL mesh (like scene::defaultShapeResolver); empty = data-only.
    scene::MeshResolver meshResolver;
    /// @brief Image file -> GL texture owned by the host (`scene_set_texture`); returns nullptr + `err` when the file
    /// cannot be read or decoded (PNG/JPEG). Empty = data-only: the tool stores the file reference only.
    std::function<const fuhgl::Texture*(const std::string& path, std::string* err)> textureResolver;
    /// @brief MeshData -> GL mesh (procedural attach); empty = data-only.
    std::function<std::unique_ptr<fuhgl::render::Mesh>(const fuhgl::render::MeshData&)> meshDataResolver;
    /// @brief Creates the water grid mesh (needs a current GL context); empty = unsupported.
    std::function<bool(water::WaterSurface&, int resolution, float size)> waterCreate;
    /// @brief Owns resolved GL meshes (host lifetime).
    std::vector<std::unique_ptr<fuhgl::render::Mesh>>* meshArena = nullptr;
    /// @brief Owns CPU MeshData copies referenced by MeshEntry::meshData (picking).
    std::vector<std::unique_ptr<fuhgl::render::MeshData>>* meshDataArena = nullptr;
    /// @brief Snapshot of the renderer's graph (passes, timings, resources) for `render_graph_info`;
    /// empty = no renderer attached (the tool then reports an error).
    std::function<render::RenderGraphInfo()> renderGraph;
    /// @brief Optional extra renderer statistics merged into `render_graph_info` (temporal state,
    /// clustered-lighting stats, frame time ...); returns a JSON object.
    std::function<io::Json()> renderStats;
    int glMajor = 3, glMinor = 3;           ///< for capability reporting (render_list_effects)
};

/// @brief MCP `tools/list` result: {"tools": [{name, description, inputSchema}, ...]}.
io::Json toolsListJson();

/// @brief True when `name` is a catalog tool.
bool toolExists(const std::string& name);

/// @brief Executes one `tools/call`: returns the tool's payload Json (the server wraps it
/// into the MCP result content). Returns Null + err on unknown tool / invalid arguments.
io::Json callTool(const std::string& name, const io::Json& arguments, ToolHost& host,
                  std::string* err = nullptr);

/// @brief Wraps a payload into an MCP tools/call result:
/// {"content": [{"type": "text", "text": <payload as JSON string>}], "isError": isError}.
io::Json makeToolResult(const io::Json& payload, bool isError = false);

} // namespace fuhglgraphics::mcp
