# Architecture

**The architecture is measured from the code, not drawn from an idealized diagram.**

```
Code → Dependency analysis (tools/check_layering.py) → Layering baseline → CI
     → a new dependency violation fails the build; the known ones are listed below with their causes
```

FuhGlGraphics is one static library (`FuhGlGraphics::fuhglgraphics`) with 20 modules under
`include/fuhglgraphics/` and `src/`, built on FuhGLCore. This page describes the layers as they
**actually exist in the code** (measured with `python3 tools/check_layering.py --report`: 73 module edges,
all in the baseline), the places where the code does not yet follow the intended layering, and the rule for
adding a system.

For *how a frame or a world flows through these modules* read the
[Engine overview](engine-overview.md); the milestone-by-milestone engineering log and the
status matrix are in [developer/architecture.md](../developer/architecture.md).

## Why does it exist?

A world engine has many subsystems that all want to talk to each other (the weather wets the
roads, the roads shape the terrain, the fire lights the fog). Without a clear direction of
dependencies this turns into one knot. The layering below is the direction in which new code
should depend; the guard in `tools/check_layering.py` keeps new violations out.

## The layers

```
FuhGLCore (separate repo)   GL loader + RAII wrappers, window/EGL, math, cameras, RenderGraph,
        │                    shadow kit, LOD, GPU culler
        ▼
Foundation                  math/ (deterministic math, seeded noise)   io/ (JSON, PNG/JPEG, glTF)
        │                    shader/ (shader library)   gpu/ (GPU resource registry, GPU assets)
        ▼
Rendering                   render/ (deferred renderer, effects)   water/ particles/ probes/ anim/
        │                    weather/ (weather state machine; the sky it drives is in render/)
        ▼
Scene / Assets              scene/ (graph, components, runtime view, serialization, picking)
        │                    assets/ (asset database, glTF/mesh packs)
        ▼
Procedural world            procedural/ (generators)   world/ (streaming, simulation)
        │                    character/ (character pipeline on procedural + anim)
        ▼
Application layer           command/ (undo/redo)   mcp/ (JSON-RPC, tool catalog, stdio server)
                             ui/ (2D UI)   editor/ (document, gizmo)   tools/ (editor, MCP server)
```

| Module | Purpose | Entry points |
| --- | --- | --- |
| `math` | deterministic transcendentals (`dmath::`), seeded CPU noise | `deterministic.hpp`, `noise.hpp` |
| `io` | JSON, DEFLATE/PNG/JPEG decoders, glTF 2.0 + GLB export, content-hash cache | `gltf.hpp`, `json.hpp`, `asset_cache.hpp` |
| `shader` | shader library (GLSL embedded at build time, `#include` resolution) | `shader_library.hpp` |
| `gpu` | GPU resource registry (VRAM accounting), GPU asset pipeline, simulation field texture | `gpu_resources.hpp`, `gpu_assets.hpp`, `sim_fields.hpp` |
| `render` | deferred renderer, 43 effects, GPU profiler, instance batches, fire, glass, decals | `deferred_renderer.hpp`, `effects.hpp`, `instance_batch.hpp` |
| `water`, `particles`, `probes`, `anim` | Gerstner/JONSWAP water, GPU particles, SH light probes, animation + skinning | one header each |
| `weather` | seeded weather state machine (sun path, clouds, rain, storms) | `weather.hpp` |
| `scene` | scene graph, components, runtime view, serialization, picking | `scene.hpp`, `runtime_view.hpp`, `serialize.hpp` |
| `assets` | asset database with stable ids, dependency graph, incremental import | `asset_database.hpp` |
| `procedural` | noise-based generators, WFC, worldgen pipeline, vegetation, roads, cities, creatures | `worldgen.hpp` |
| `world` | chunk streaming, coupled simulation, simulation runtime | `streaming.hpp`, `simulation.hpp`, `sim_runtime.hpp` |
| `character` | humanoid character pipeline (morphs, skinning, SSS shading) | `character_asset.hpp` |
| `content` | generated assets in a project: the `.fgasset` importer (definition → glb in the asset cache), glb export of catalog assets | `generated_asset.hpp` |
| `command` | undoable command stack + scene/terrain commands | `command.hpp`, `scene_editor.hpp` |
| `mcp` | JSON-RPC 2.0, 49-tool catalog, stdio server | `tool_catalog.hpp`, `mcp_server.hpp` |
| `ui`, `editor` | in-engine 2D UI; editor document/gizmo | `ui_root.hpp`, `document.hpp` |

## Measured dependencies

Module → module edges from `#include` (73 edges; `--public` restricts the scan to public headers):

| module | depends on (public headers **and** sources) |
| --- | --- |
| anim | scene *(src)* |
| assets | anim, io |
| character | anim, io *(base human: a validated view of a glTF asset)*, procedural, shader *(src)* |
| command | io, render, scene |
| content | assets, io, procedural, scene |
| editor | anim, command, io, mcp, scene, world *(owns the document's `WorldSimulation` for the `sim_*` tools)* |
| gpu | anim, assets, render *(src)*, world *(src)* |
| io | anim, math, scene |
| mcp | assets, command, io, math, procedural, render, scene, water, weather, world |
| particles | render *(src)*, shader *(src)* |
| procedural | anim, io, math, water |
| render | anim, gpu, math, particles, probes, shader, water, weather |
| scene | anim, io, particles, probes, render, water, weather |
| shader | assets *(src)* |
| ui | render, scene |
| weather | io, math, particles, procedural *(src)*, scene *(src)* |
| world | gpu, io, math, particles, procedural, render, scene, weather |
| math, probes, water | — |

### Findings

**Public headers** have exactly one module cycle: `io ↔ scene` (`io/gltf.hpp` and
`io/glb_export.hpp` work on scene nodes; `scene/serialize.hpp` uses `io::Json`).

**Implementations** add five more mutual pairs, all caused by a single `.cpp` reaching sideways:

| Pair | Cause |
| --- | --- |
| `anim ↔ scene` | `anim/animation.cpp` includes `scene/node.hpp` |
| `gpu ↔ render` | `gpu/gpu_resources.cpp` uses `render/render_graph_info.hpp` (bytes per texel, format names) |
| `gpu ↔ world` | `gpu/sim_fields.cpp` reads `world/simulation.hpp` |
| `particles ↔ render` | `particles/particle_system.cpp` uses `render/fire.hpp` |
| `scene ↔ weather` | `weather/weather.cpp` maps the weather state onto `scene/effects.hpp` (`EffectParams`) |

Intended edges added later (each one-way, no new cycle):

| Edge | Why |
| --- | --- |
| `procedural → water` | the worldgen geo import (`worldgen.hpp`, `geo_features.cpp`) traces and carves OSM rivers with `water::River`, `RiverCarver` and `buildRiverMeshes()`; `GeneratedWorld::geoRivers` holds `water::River` data. `water` does not include `procedural`. |
| `world → particles` | `world/cave_atmosphere.hpp` turns the effect data of a generated cave (`procedural::CaveLevel`: drips, fog, dust, light shafts) into `particles::EmitterConfig`s. The bridge sits in `world`, which already depends on `procedural`; `particles` and `procedural` stay free of each other, and nothing in `particles` includes `world`. |


P6/P8 avoid new edges: the vertex tags (hair / garment markers on `uv.x`) live in
`math/vertex_tags.hpp`, shared by the generators and the renderer (`render/hair_cloth.hpp`
re-exports them as `render::kHairUvTag` ...), so `procedural` and `character` do not include
`render`; and `render::uploadScanImage` takes raw RGBA8 instead of `procedural::ScanImage`, so
`render` does not include `procedural`.

Because everything is one static library there is no link-level problem, but logically eleven
modules (`anim assets gpu io particles procedural render scene shader weather world`) form one
strongly connected component. That is the honest state of the engine today.

The smells that were suspected, and what the code says:

| Suspected | Real? | Status |
| --- | --- | --- |
| `render → procedural` | **yes** — `render/sky.hpp` included `procedural/noise.hpp` for the cloud field | **fixed**: noise moved to `math/noise.hpp`; `procedural/noise.hpp` stays as a forwarding header (`procedural::Noise` still works) |
| `weather → scene` | **yes** (implementation only) — `weather.cpp` fills `scene::EffectParams` | open: weather should publish its state and let `scene` / `render` map it (`render::sky.hpp` already works that way) |
| `scene → render` | **yes, intended** — `scene::Effects` and the components hold `render::Effect`, `Decal`, `FireSource`, `GlassMaterial`. The scene *is* the renderer's input | kept; the renderer does **not** include scene headers, so there is no `render ↔ scene` cycle |
| `render → scene`, `render → world` | no | — |
| `world → render` | yes, intended — streaming builds `render::InstanceBatch`es | kept |
| `editor → engine`, `mcp → commands` | one-way, as intended | — |

### What to fix first (in order of benefit)

1. `weather → scene`: move the weather → `EffectParams` mapping into `scene/` (or a small
   `scene/weather_bridge`), leaving `weather` with `io`, `math`, `particles`.
2. `gpu → render/world`: move `bytesPerTexel`/`formatName` from `render_graph_info.hpp` to `gpu/`,
   and let `world` hand the simulation fields to `SimFieldTexture` as plain arrays.
3. `io → scene`: split glTF instantiation / GLB export (scene level) from the loaders (foundation).

## The guard

`tools/check_layering.py` compares the current module edges with `tools/layering_baseline.json`
and **fails on any new edge**; CI runs it on Linux. Removing a dependency never fails the check —
run `python3 tools/check_layering.py --update` afterwards to tighten the baseline.
`--report`, `--report --public` and `--dot` print the graph.

**Accepted edges.** `character → shader` and `particles → shader` (66 edges in total) appeared when the
particle and character GLSL moved into shader files that are loaded through the shader library. They are
intended: GLSL is shared infrastructure. `character` has no dependants, so it does not join the cycle;
`particles` was already part of it.

## How to add a system

1. Put pure data and CPU logic in the lowest module that fits (no GL where avoidable —
   `weather`, `world/simulation` and `procedural` are GL-free and unit-tested without a context).
2. Reach the renderer through data: components on a scene node → `FrameData` → renderer
   (see `WeatherComponent`, `WaterComponent`, `FireComponent`). Do not call renderer internals from
   a generator.
3. Make state changes commands (`command::Command`) so that editor, MCP and undo/redo get them
   for free.
4. If the system should be drivable by an LLM, add a tool to the MCP catalog that goes through the
   command stack.
5. Add a unit test (label `unit`) and, for GL work, a smoke test (label `gl_context`).
6. Run `python3 tools/check_layering.py`.

## Source / Implementation

`include/fuhglgraphics/`, `src/`, `CMakeLists.txt` (one target `fuhglgraphics`),
`tools/check_layering.py`, `tools/layering_baseline.json`.

## Related systems

[Engine overview](engine-overview.md) · [Scene system](scene-system.md) ·
[Renderer](renderer.md) · [Procedural worlds](procedural-worlds.md) ·
[Simulation](simulation.md) · [developer/architecture.md](../developer/architecture.md)
