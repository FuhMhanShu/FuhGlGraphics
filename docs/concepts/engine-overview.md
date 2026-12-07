# Engine overview

**A seed becomes a living world** — and this page shows how, in one picture first and in detail after.

```
Seed ─► Generate ─► Stream ─► Simulate ─► Render ─► Edit ─► Control
        procedural/  world/     world/      render/   tools/    mcp/
        (CPU data)   streaming  weather/    (render   editor    command/
                                            graph)
```

![Seed 1337: one generateWorld() call, rendered](../images/showcase/hero.png)

## How it actually works

- **Data first.** `generateWorld()` returns plain CPU data (`GeneratedWorld`). It needs no GL context; the
  streamer, the simulation and the renderer all read that same data.
- **Time is fixed-step.** The simulation advances in fixed steps on one coarse grid (moisture, vegetation,
  fuel, fire); the renderer only reads its fields.
- **One frame is one render graph.** The passes are declared once, ordered and timed by the graph
  ([frame lifecycle](#frame-lifecycle)).
- **One command model.** The editor and the MCP tools change state through `command::CommandStack`
  where the host binds it ([MCP lifecycle](#mcp-lifecycle)).
- **You own the loop.** There is no `Engine` object; applications call `update` on the systems they use.

The sections below follow the four lifecycles; each diagram was checked against the code and names the file that
implements a step. For the module layering see [Architecture](architecture.md).

## The five pillars

```
                         FuhGlGraphics
        ┌────────────┬───────┴──────┬────────────┐
     RENDER       GENERATE       SIMULATE       BUILD
   render/       procedural/    weather/       scene/ io/ assets/
   water/        world/         world/         gpu/ world/streaming
   particles/    (worldgen)     simulation     command/ shader/
        └────────────┴───────┬──────┴────────────┘
                          CONTROL
                  tools/editor  ·  mcp/ + tools/mcp_server
```

| Pillar | What it does | Main types |
| --- | --- | --- |
| **Render** | turns a `SceneView` into pixels with a render graph of ~25 passes | `render::DeferredRenderer`, `render::Effect` |
| **Generate** | builds terrain, roads, cities, vegetation, creatures from a seed | `procedural::generateWorld`, `WorldGenParams` |
| **Simulate** | moves weather, moisture, vegetation and fire forward in fixed steps | `weather::WeatherSystem`, `world::WorldSimulation` |
| **Build** | holds, loads, streams and saves everything | `scene::Scene`, `world::WorldStreamer`, `assets::AssetDatabase` |
| **Control** | changes state through undoable commands | `command::CommandStack`, editor, `mcp::callTool` |

**The engine does not own your main loop.** The application (an example tool, the editor, your
game) calls `update` on the systems it uses and then renders. The order below is the order every
shipped application uses.

## Frame lifecycle

```
Input                       window events → ui::UiRoot / viewport camera
 ↓
Simulation                  WeatherSystem::update(dt)         (scene::WeatherComponent)
                            SimulationRuntime::update(dt)     fixed steps, field atlas upload, fire nodes
 ↓
Animation                   AnimationPlayer / skinning update  (EditorDocument::tickAnimation)
 ↓
Streaming                   WorldStreamer::update(cameraPos)   unload / request / budgeted upload
 ↓
Scene update                Scene::updateWorldTransforms()     flat runtime view, pre-order
 ↓
Culling + frame data        Scene::fillFrame(frame, camera, w, h, cull)
                            frustum culling on world AABBs → FrameData (SceneView, material ids,
                            effects, decals, water, skins, weather, instance batches)
 ↓
Renderer setup              frame.effects.applyTo(renderer)
 ↓
RenderGraph                 DeferredRenderer::render(frame.view, …)
   reflection → shadows → gbuffer                                  (self-targeted passes)
   ssao / hbao → lighting → gi → ssr                               (indirect + reflections)
   water → particles → fire → haze → glass                         (transparents on the HDR image)
   volumetric → bloom → flare                                      (HDR post)
   taa → upscale → ca → dof → tonemap                              (resolve + LDR)
   [custom post passes] → comic → present
 ↓
UI / HUD                    ui::makeOverlayPass is a custom post pass after the tonemap;
                            the debug HUD is drawn after the graph
 ↓
Present                     blit renderer.output() to the window
```

Notes grounded in the code:

- `Scene::fillFrame` first syncs the **runtime view** (`scene/runtime_view.hpp`), a flat pre-order
  array of nodes rebuilt when the graph structure changes, so a frame walks contiguous memory
  instead of chasing pointers. The first `WeatherComponent` found is applied to the frame there.
- The pass order is declared in `DeferredRenderer` (`src/render/deferred_renderer.cpp`); the graph
  resolves it, culls passes whose effect is off, aliases transient textures and times every pass
  (`GpuProfiler`, MCP tool `render_graph_info`). Details: [render graph](../developer/render-graph.md).
- Passes the GPU cannot run are disabled with a warning (`effectSupported`); the baseline is
  OpenGL 3.3, GL 4.3 enables compute-based GPU skinning, particles and instance culling.

## World lifecycle

```
Seed + WorldGenParams
 ↓
generateWorld()             CPU only, no GL. Stages (WorldStage):
                            Terrain → Hydrology → Climate → Settlements → Vegetation → Life
                            (Mode::City runs a single City stage). Every stage is hashed.
 ↓
GeneratedWorld              plain data: heightmap, splatmap, rivers, biomes, roads, houses,
                            vegetation spots, clutter, life zones, cities
 ↓
WorldStreamer               world split into N×N chunks; worker threads build ChunkData:
(world/streaming.hpp)       terrain patch with LOD levels + skirts, static-batched objects,
                            road ribbons, buildings, optional cities
 ↓
GPU upload                  GL thread, budgeted (uploadsPerFrame / uploadBudgetMs); a chunk is
                            attached to the scene only when complete; LRU region cache on unload
 ↓
Culling / LOD               terrain + object LOD steps per chunk, per-kind draw distances,
                            instanced vegetation/houses as culled InstanceBatches
 ↓
Rendering                   the normal frame lifecycle above
```

- **Determinism.** The same seed, parameters and engine version give the same world; `worldHash()`
  fingerprints every stage so a mismatch names the stage that diverged. See
  [Procedural worlds](procedural-worlds.md#determinism).
- **Asset generation** in the sense of "meshes for the GPU" happens in the chunk builders
  (`ChunkData`), not in `generateWorld` — the generator output is data, not GL objects.
- **Simulation hook.** `WorldStreamer::setSimulation()` lets the terrain tint and the surviving
  vegetation follow the simulation state (burnt trees stay as charred remnants).

## GPU-driven path (what exists today)

```
GeneratedWorld ──► WorldStreamer ──► InstanceBatch per prototype (all resident chunks)
                                             │
                          GL ≥ 4.3: compute shader tests every instance's bounding sphere,
                          compacts visible matrices, writes the instance count into an
                          indirect draw command ──► glDraw*Indirect (one call per batch)
                          LOD batches: one culler per level with adjacent distance bands
                          GL 3.3: same sphere test on the CPU, instanced draw
```

This is honest about its limits: node-level culling in `fillFrame` is a CPU frustum test; the
GPU-driven part covers the instanced content (vegetation, props, houses, scene instancing).
A GPU-consumable draw-record array built from the runtime view is the documented next step
([project roadmap](../project/roadmap.md)).

## Editor lifecycle

```
Editor input (menu, inspector, gizmo, console, shortcut)
 ↓
Command                     command::Command → CommandStack::execute (validate → execute → log)
 ↓
Scene / World               scene::Scene (nodes, components, effects)
 ↓
Renderer                    the normal frame lifecycle
```

Undo/redo, the command log and `.fasset` saving all hang off this seam: the editor never mutates
the scene except through a command. See [Editor](editor.md).

## MCP lifecycle

```
LLM / user
 ↓
MCP client                  stdio, JSON-RPC 2.0, one message per line
 ↓
fuhglgraphics_mcp_server    initialize · tools/list · tools/call  (mcp/mcp_server.hpp)
 ↓
mcp::callTool               50 tools (mcp/tool_catalog.hpp)
 ↓
Command (when the host binds a CommandStack)
 ↓
Scene / render settings / water / procedural generators / [simulation, weather, assets]
 ↓
Renderer                    when the host is a running application (the editor console)
```

What is bound depends on the host:

| Host | Scene + render settings + procedural tools | Undo/redo (`command_*`) | `water_*` | `sim_*`, `weather_*`, `asset_*` |
| --- | --- | --- | --- | --- |
| `fuhglgraphics_mcp_server` (stock) | yes | no — no command stack bound | data only | **not bound** (tools answer "no simulation in host" etc.) |
| editor console (`EditorDocument::makeToolHost`) | yes, with GL resolvers | yes | yes | not bound |
| your application (`mcp::ToolHost`) | yes | if you set `commands` | if you set `water` | if you set `simulation` / `weather` / `assets` |

See [Editor automation](../editor/automation.md) for the tools and examples.

## Limitations

- There is no single `Engine` object or fixed main loop; applications wire the systems
  themselves (the order above is a convention, shown in `tools/editor` and `examples/`).
- Node-level culling is CPU-side; only instance batches are GPU-culled.
- World generation is reachable from the stock MCP server (`procedural_worldgen`) and from the editor's
  World tab. The coupled simulation and the weather system are not: the `sim_*` / `weather_*` tools exist
  but need an application that binds them, and neither the stock server nor the editor console does.

## Related systems

[Architecture](architecture.md) · [Renderer](renderer.md) · [Scene system](scene-system.md) ·
[Procedural worlds](procedural-worlds.md) · [Simulation](simulation.md) · [Editor](editor.md)

## Source / Implementation

`src/scene/scene.cpp` (`fillFrame`), `src/render/deferred_renderer.cpp` (pass graph),
`src/world/streaming.cpp`, `src/world/sim_runtime.cpp`, `src/command/command.cpp`,
`src/mcp/mcp_server.cpp`, `tools/editor/editor_app.cpp` (`EditorApp::frame`).
