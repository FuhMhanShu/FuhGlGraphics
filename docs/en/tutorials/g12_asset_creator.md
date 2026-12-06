# Tutorial G12 — Editor + MCP (LLM bridge)

> 🇩🇪 **Deutsche Version:** [docs/de/tutorials/g12_asset_creator.md](../../de/tutorials/g12_asset_creator.md)

**Goal:** the G12 editor `fuhglgraphics_editor` (`tools/editor/`, Qt-free): create/load/edit assets with a
scene tree + inspector + asset browser, a viewport rendered by the G3
`DeferredRenderer`, and an **MCP** console — where the MCP surface also exposes the
**procedural functions (G24–G31)** and the **deferred-render settings (incl. G13 water)**.
Design: [docs/editor/overview.md](../../editor/overview.md). The Qt-free MCP layer lives in the
library: `include/fuhglgraphics/mcp/`.

## 1. The MCP layer (Qt-free, unit-tested — `mcp/`)

```
mcp/jsonrpc.hpp        JSON-RPC 2.0 build/parse (request/notification/response/error),
                       line framing (extractLine), id matching — on top of io::Json
mcp/tool_catalog.hpp   the tool catalog: toolsListJson() (MCP tools/list) + callTool()
                       (tools/call dispatch) against a ToolHost
mcp/mcp_server.hpp     stdio MCP server: initialize / notifications/initialized / ping /
                       tools/list / tools/call (one JSON-RPC message per line)
```

`ToolHost` binds what a tool may touch: the `scene::Scene*`, the render-settings target
`scene::Effects*` (effect list + `EffectParams`), the active G13 `water::WaterSurface*`,
and the GL resolvers (`meshResolver` for shape specs, `meshDataResolver` for generated
`MeshData`, `waterCreate` for the water grid). Without GL resolvers the tools still work —
they return the generated **data** and answer `"attached": false`.

### Tool groups

| Group | Tools |
| --- | --- |
| Scene | `scene_list_nodes`, `scene_add_node`, `scene_remove_node`, `scene_set_trs`, `scene_add_shape` (box/quad/sphere), `scene_add_light` |
| Deferred-render settings | `render_list_effects` (all `render::Effect` + supported flag), `render_set_effect {effect, enabled}`, `render_get_settings`, `render_set_param {name, value}` (every `EffectParams` field, e.g. `bloomThreshold`, `tonemapOperator: "reinhard"`), `render_set_params {params:{...}}`, `render_graph_info` (profiler: render-graph passes with CPU/GPU ms, execution order, resources + VRAM, temporal and clustered-lighting stats; needs a renderer: editor console only, the stdio server reports an error) |
| G13 water | `water_add_to_scene`, `water_get_params`, `water_set_params` (Gerstner `waves[]`, colors, foam, reflection strength, ...) |
| Procedural G24–G31 | `procedural_noise` (value/perlin/simplex × 2D/3D + fbm/ridged/turbulence), `procedural_marching_cubes` (mandelbulb/sphere/box/blob fields), `procedural_lsystem` (tree/fern/bush), `procedural_wfc` (dungeon/city), `procedural_voronoi` (cells + extrusion), `procedural_sdf` (mandelbulb/roundedBox/sphere/box/cylinder), `procedural_creature` (quadruped/reptile), `procedural_worldgen` (landscape/city) — each with `attach: true` to add the result as a scene node |

## 2. Standalone MCP server (headless, Qt-free)

`tools/mcp_server` builds `fuhglgraphics_mcp_server` — speaks MCP on stdio, so **any** MCP
client  can use the catalog; headless it serves
scene/render/water/procedural-data tools (attach answers `attached: false` without GL):

```bash
printf '%s\n' \
 '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}' \
 '{"jsonrpc":"2.0","id":2,"method":"tools/list"}' \
 '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"render_set_effect","arguments":{"effect":"bloom","enabled":true}}}' \
 '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"render_set_param","arguments":{"name":"bloomThreshold","value":2.5}}}' \
 '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"procedural_wfc","arguments":{"preset":"dungeon","width":6,"height":6,"seed":3}}}' \
 | ./fuhglgraphics_mcp_server
# id 3 -> {"effect":"bloom","enabled":true,"supported":true}
# id 4 -> {"name":"bloomThreshold","value":2.5}
# id 5 -> {"preset":"dungeon","cells":[{"x":0,"z":0,"tile":"pillar","rot":2}, ...], ...}
```

## 3. The editor

```bash
fuhglgraphics_editor [scene.fasset] [--screenshot out.png --frames N --select NODE]
```

Qt-free (FuhGLCore window + G41 UI + G3 renderer), see [docs/editor/overview.md](../../editor/overview.md):

- **Left:** scene tree. **Center:** G3 viewport - orbit camera (right-drag rotate, middle-drag
  pan, wheel zoom), click to pick (`scene::pick`), translate/rotate/scale gizmo (`W`/`E`/`R`; one
  undoable command per drag). **Right tabs:** Inspector (name, TRS, light), Assets (project
  folder: `.fasset`/`.glb`/`.gltf`, double-click opens/imports), Console, Log.
- **Edits are commands:** Ctrl+Z / Ctrl+Y undo/redo; the same command stack serves MCP.
- **Console tab:** `help`, `tools`, `<tool> {json}` against the in-process catalog, e.g.
  `procedural_lsystem {"preset":"tree","attach":true}`; external LLM clients use
  `fuhglgraphics_mcp_server`.
- **Project file:** `.fasset` JSON (`scene::serialize` + `io::writeJson`). **Export:** File ->
  "Export glTF (.glb)..." via `io::exportSceneGlb` (pure CPU; mesh-less entries are skipped and
  reported; round-trips through `io::loadGltf`).

## 4. Library-side JSON for render settings (G11 config)

`scene::effectsToJson` / `scene::effectsFromJson` / `scene::setEffectParam` /
`scene::effectParamToJson` / `scene::effectParamNames` (in `scene/serialize.hpp`) map the
whole `Effects` (list + params) to/from JSON — used by the MCP render tools, by `.fasset`
files and by any JSON renderer config.

## 5. Tests / CI

- `tests/test_mcp.cpp` (label `unit`, no GL/Qt): jsonrpc round-trips + framing, the full
  catalog (scene/render/water/procedural tools incl. the attach path with a GL-free
  resolver), the stdio server end-to-end over stringstreams, `io::AssetCache`.
- CI `build-and-test`: stdio smoke of `fuhglgraphics_mcp_server` (initialize → tools/list
  → `render_set_param` / `procedural_noise` / `procedural_wfc`) and
  `fuhglgraphics_editor_smoke` (label `gl_context`).
