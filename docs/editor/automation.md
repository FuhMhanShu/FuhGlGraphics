# Automation: MCP and console

The engine can be controlled by an AI or a script through the Model Context Protocol. All of it goes
through one path: `AI → MCP → Command → Engine`.

## Why does it exist?

A scene editor that only a human can click is a dead end for automation. With the same command layer
behind UI, console and MCP, an AI edit is undoable, logged and identical in effect to a manual one.

## How it works

- **Catalog**: 57 tools (`mcp/tool_catalog.cpp`), JSON-RPC 2.0 line-delimited on stdio
  (`initialize`, `tools/list`, `tools/call`, `ping`).
- **Hosts**: a `ToolHost` binds what a tool may touch. A tool whose target is not bound reports an error
  (for example `no simulation in host`).

| Host | scene + effects | commands (undo) | water | GL mesh resolvers | simulation / weather / assets |
| --- | --- | --- | --- | --- | --- |
| `fuhglgraphics_mcp_server` (stock, headless) | yes | no | no | no (`attached:false`) | simulation + weather (as data), no assets |
| editor console (in-process) | yes | yes | if a water node is active | yes | simulation; weather of a Weather node; no assets |
| your application | what you bind in `ToolHost` | | | | `simulation`, `weather`, `assets` |

Checked against the built server: `sim_stats` answers `simulation not started: call sim_init first ...`, `command_undo` answers
`no command stack in host`, and without a GL mesh resolver `scene_add_shape` creates the node but reports
`attached: false` — so `scene_set_material` on it fails with `node has no MeshComponent`. Mesh-dependent
tools therefore need the editor (or your own host).

The simulation and the weather are bound in both shipped hosts, but they start empty: **`sim_init`** builds the
simulation grid on a generated world (the world published by `procedural_worldgen` with `attach:true`, or a new one from
`seed`/`mode`/`worldSize`). The stock server owns a weather system as plain data; nothing ticks it, so use
**`weather_advance`** (or `sim_step` with `advanceWeather:true`) to let a `weather_set` transition arrive. The editor
reads the weather of a **Weather node** (World tab) which the editor ticks in real time; without one `weather_*`
says so. `asset_*` still needs an application that binds `ToolHost::assets`. `command_undo` / `command_redo` /
`command_log` need the command stack (the editor binds it).

## The tools

| Group | Tools |
| --- | --- |
| scene | `scene_list_nodes`, `scene_find`, `scene_select`, `scene_inspect`, `scene_query`, `scene_add_node`, `scene_remove_node`, `scene_set_trs`, `scene_add_shape`, `scene_add_light`, `scene_set_material`, `scene_set_texture`, `scene_set_effect`, `scene_set_effect_param`, `scene_apply_look` |
| command | `command_undo`, `command_redo`, `command_log` |
| render | `render_list_effects`, `render_list_looks`, `render_set_effect`, `render_get_settings`, `render_graph_info`, `render_set_param`, `render_set_params` |
| water | `water_get_params`, `water_set_params`, `water_set_sea_state`, `water_add_to_scene` |
| terrain | `terrain_query`, `terrain_brush` |
| procedural | `procedural_noise`, `procedural_marching_cubes`, `procedural_lsystem`, `procedural_wfc`, `procedural_voronoi`, `procedural_sdf`, `procedural_creature`, `procedural_worldgen` |
| simulation | `sim_init`, `sim_stats`, `sim_get_cell`, `sim_set_params`, `sim_step`, `sim_ignite`, `sim_pause`, `sim_save`, `sim_load` |
| weather | `weather_get`, `weather_set`, `weather_advance` |
| assets | `asset_list`, `asset_info`, `asset_import` |

## Usage

Standalone server (any MCP client, stdio):

```bash
./build/tools/mcp_server/fuhglgraphics_mcp_server
```
```json
{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"render_set_effect","arguments":{"effect":"bloom","enabled":true}}}
```

In the editor, open the **Console** tab: `help`, `tools`, or `<tool> {json}`:

```
scene_add_shape {"shape":"sphere","name":"Ball"}
scene_set_trs {"name":"Ball","translation":[0,1,0]}
command_undo {}
```

(Check parameter names with `tools`; they come from the schemas in `tool_catalog.cpp`.)

## Example

[Journey 6: control the engine with AI](../tutorials/06-control-with-ai.md) ·
`python3 tools/mcp_reference/test_mcp_server.py` for the Python reference server.

## Limitations

No authentication or sandboxing — the server trusts its stdio peer. There are no tools for frame
capture, streaming control or asset creation beyond those listed.

## Related systems

[Console cookbook](console-cookbook.md) (verified recipes) · [Engine overview: MCP lifecycle](../concepts/engine-overview.md) · [Scene editor](scene-editor.md)

## Source / Implementation

`include/fuhglgraphics/mcp/`, `src/mcp/`, `tools/mcp_server/main.cpp`, `tools/editor/editor_app.cpp`
(console), `EditorDocument::makeToolHost`.
