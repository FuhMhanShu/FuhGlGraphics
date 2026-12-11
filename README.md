# FuhGlGraphics

### A procedural real-time world engine for C++17.

**A seed becomes a living world.**
Generate terrain, rivers, cities, vegetation and life. Simulate weather, moisture and fire.
Render everything in real time. Edit the world by hand — or drive it through MCP and AI.

![Seed 1337, medieval era: a castle on its hill behind the city wall, a lake and snow-capped peaks](docs/images/showcase/hero.png)

<sub>Seed 1337 · one `generateWorld()` call · rendered headless by `fuhglgraphics_worldgen_screenshot`
(software rendering, no GPU). Qt-free, no third-party dependencies, built on
[FuhGLCore](https://github.com/FuhMhanShu/FuhGLCore). Every image in this repository is real engine output —
[how to reproduce it](docs/showcase.md#run-the-complete-showcase).</sub>

> 🇩🇪 **Deutsche Version:** [README.de.md](README.de.md) · Deutsche Tutorials: [docs/de/tutorials/](docs/de/tutorials/README.md)

**Generate it. Stream it. Simulate it. Render it. Edit it. Control it with AI.**
[Showcase](docs/showcase.md) · [30 seconds to your first world](#30-seconds-to-your-first-world) · [Documentation](docs/README.md)


**Planned content expansion:** reusable, seeded dungeon/room modules and standalone historical-era objects for independent game projects, with shared content authoring and export. See the [game-content roadmap](docs/world/procedural-game-assets.md).

---

## One Seed. One World.

A single seed and a set of world parameters generate a reproducible world with terrain, rivers, biomes,
roads, settlements, vegetation and ambient life. The pipeline is explicit — six stages, each one reading what
the earlier ones produced:

```
Seed + parameters
   ↓
Terrain        heightfield: continents, mountains, lake basin
   ↓
Hydrology      erosion, rivers and ponds, flow map
   ↓
Climate        temperature, humidity, Whittaker biomes
   ↓
Settlements    city on a levelled plate, villages, hamlets, one road network, bridges, houses
   ↓
Vegetation     trees, bushes, rocks (ecophysiological generator)
   ↓
Life           causal ground clutter, birds, fish, insects, fireflies
   ↓
GeneratedWorld   plain CPU data — the same data the renderer, streamer and simulation consume
```

![The same seed after each of the six stages](docs/images/showcase/generate.gif)

<sub>Seed 1337 after Terrain → Hydrology → Climate → Settlements → Vegetation → Life, always the same camera
(`--mode stages`). Measured on a 2-core cloud VM, the whole pipeline takes about 0.75 s on the CPU
(37 + 6 + 10 + 331 + 328 + 29 ms).</sub>

→ [World generation architecture](docs/concepts/procedural-worlds.md) · [Terrain](docs/world/terrain.md) ·
[Roads](docs/world/roads.md) · [Cities](docs/world/cities.md) · [Eras](docs/world/eras.md)

### Deterministic Worlds

```
Seed:        1337
Parameters:  worldPresetParams(1337), era = medieval
Engine:      this version
                ↓
          generateWorld()
                ↓
    terrain      99a6e5ce158ba312       every stage is fingerprinted,
    hydrology    31707412cfeffffc       so a mismatch names the stage
    climate      feb5b81b5fa47cf8       that diverged
    settlements  09f552595f7a24b4
    vegetation   9c669934ccbcd368
    life         3bbea46700bc1d72   =   worldHash(world).hex()
```

*The same seed, parameters and engine version produce the same world.* These are real values from
`fuhglgraphics_worldgen_screenshot --mode stages --seed 1337 --era medieval`; every partial run
(`stopAfter`) reproduced the same prefix of this list. The generators use a libm-free math layer and
`-ffp-contract=off`, so the hash is meant to hold across machines, not only across runs — a golden hash is
pinned in [`tests/test_worldgen_determinism.cpp`](tests/test_worldgen_determinism.cpp). Scope and limits
(creature generators and GPU output are not hashed; a generator change changes the hash on purpose):
[Determinism](docs/concepts/procedural-worlds.md#determinism).

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>
using namespace fuhglgraphics::procedural;

WorldGenParams p = worldPresetParams(1337);
p.era = Era::Medieval;
GeneratedWorld world = generateWorld(p);          // pure CPU, no GL context
std::string fingerprint = worldHash(world).hex(); // "3bbea46700bc1d72" for the line above
```

---

## The World Is Alive

Not a weather system, a fire system and a vegetation system side by side — one chain of cause and effect on
one shared grid:

```
Storm → Rain / Dryness → Soil moisture → Vegetation → Fuel → Lightning → Fire → Burn scars
```

### A Storm Becomes a Wildfire

| 1 · Spring | 2 · The strike | 3 · Ignition | 4 · Wildfire | 5 · Aftermath |
| --- | --- | --- | --- | --- |
| ![](docs/images/showcase/fire_1_spring.png) | ![](docs/images/showcase/fire_2_storm.png) | ![](docs/images/showcase/fire_3_ignition.png) | ![](docs/images/showcase/fire_4_wildfire.png) | ![](docs/images/showcase/fire_5_aftermath.png) |

Five frames from one camera, rendered from the live simulation state. Nothing is ignited by hand: a dry
thunderstorm feeds `SimInputs::lightningFlash` into `world::WorldSimulation`, which picks the strike cell
itself, ignites it if it carries dry fuel and lets wind carry the fire downhill. In this run the strike
burned 364 of 16 384 grid cells (2.2 %); burnt trees thin out, the terrain turns to ash, the flames
cast light and heat haze. ([Animated version](docs/images/showcase/wildfire.gif))

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix fire --mode firestory --seed 1337
```

The same weather moves through the world on its own:

| Dawn | Noon | Sunset | Night |
| --- | --- | --- | --- |
| ![](docs/images/showcase/day_dawn.png) | ![](docs/images/showcase/day_noon.png) | ![](docs/images/showcase/day_sunset.png) | ![](docs/images/showcase/day_night.png) |

Honest scope: weather, soil moisture, vegetation and fire are coupled; wildlife and settlements are not
simulated (ambient life is generated, wind-driven decoration), and the grid is coarse — a state field, not a
fluid simulation. → [Simulation](docs/concepts/simulation.md) · [Weather](docs/world/weather.md) ·
[Fire](docs/rendering/fire.md)

---

## One World. One Frame.

![The renderer: PBR, shadows, IBL, water](docs/images/showcase/water.png)

Every frame walks the same render graph, in this order (declared in `DeferredRenderer`, resolved and timed
by the graph):

```
Reflection → Shadows → G-buffer
     ↓
SSAO / HBAO → Lighting → GI → SSR
     ↓
Water → Particles → Fire → Heat haze → Glass
     ↓
Volumetrics → Bloom → Lens flare
     ↓
TAA → Upscale → Chromatic aberration → DoF → Tonemap
     ↓
[custom post passes] → Present
```

A complete real-time renderer — a deferred PBR pipeline with IBL, cascaded and point shadows, SSAO/HBAO, SSR,
screen-space GI, TAA with upscaling, volumetrics, water, fire, glass, particles and custom post passes. The
graph reports per-pass CPU/GPU time and VRAM, and aliases transient textures.
→ [Explore the renderer](docs/rendering/deferred-renderer.md) · [Render graph](docs/developer/render-graph.md)

**GPU-driven where it counts, honest about where it does not.** Instanced content (vegetation, props, houses)
is culled and LOD-selected on the GPU and drawn with one indirect draw per batch on GL ≥ 4.3; on GL 3.3 the
same sphere test runs on the CPU. Node-level frustum culling is a CPU pass today.

```
Streamed world → Instance batches → GPU culling → LOD → Indirect draw      (GL ≥ 4.3: compute)
                                    CPU sphere test, instanced draw         (GL 3.3)
```

### Streaming a world

```
Camera → Streaming grid → Chunk requests (queued) → Build on worker threads
       → Finished → Budgeted GPU upload → Resident (with LOD) → Unloaded (optionally into an LRU cache)
```

Terrain, vegetation, props, buildings and (opt-in) cities are streamed in chunks with LOD levels and skirts;
a chunk is attached to the scene only when complete. `WorldStreamer::stats()` reports builds, uploads, cache
hits and resident bytes. → [World streaming](docs/world/streaming.md)

---

## The Engine Can Be Driven by AI

![An editor console session: three tool calls, one red ball, the command log](docs/images/showcase/editor_console.png)

The image is the result of three console lines — the same `tools/call` requests an MCP client sends:

```text
scene_add_shape    {"shape":"sphere","name":"ball","radius":0.8,"translation":[0,0.9,2]}
scene_set_material {"name":"ball","albedo":[0.9,0.15,0.1],"metallic":0.9,"roughness":0.25}
scene_add_light    {"type":"point","name":"lamp","translation":[-2,1.8,1],"color":[0.3,0.5,1.0],"intensity":40,"range":8}
```

```
LLM / user ──► MCP client ──► fuhglgraphics_mcp_server   (JSON-RPC 2.0 over stdio, 50 tools)
                                    ↓
                              mcp::callTool
                                    ↓
                              Command (undoable, logged)
                                    ↓
                      Scene · render settings · world generation
```

The important part is not the number of tools. The important part is that the engine exposes meaningful
operations — create a node, set a material, toggle an effect, paint terrain, generate a world — through one
command and state model. `procedural_worldgen` is one of them: `{"mode":"world","seed":1337,"era":"medieval"}`
returns the settlement, building and tree counts and a `worldHash`.

What is bound depends on the host, and the docs say so: the stock server has no command stack (no undo), no
simulation and no renderer — `sim_stats` honestly answers `no simulation in host`, and there is no tool that
returns a rendered frame. The editor console binds the command stack and the GL meshes.
→ [Automation](docs/editor/automation.md) · [Tutorial 6: Control the engine with AI](docs/tutorials/06-control-with-ai.md)

### Everything is a command

```
                  WORLD STATE
                       ▲
                       │
                Command System          createNode · deleteNode · setTransform · setMaterial
                 ▲           ▲          setEffectEnabled · setEffectParam · terrainBrush · generateWorld
                 │           │
              Editor        MCP
                 ▲           ▲
                 │           │
               Human         AI
```

In the editor, menus, inspector, gizmo and console all run on one `CommandStack`, and the console calls the
same tool catalog an MCP client sees — so a human edit and an AI edit are the same kind of event: undoable,
logged, identical in effect. Not yet routed through commands: the simulation and the weather system
(`sim_*` / `weather_*` tools exist but need an application that binds them; neither shipped host does).

---

## Architecture That Checks Itself

The architecture documentation is **measured from the code, not drawn from an idealized diagram**.

```
Code → Dependency analysis → Layering baseline → CI → a new dependency violation fails the build
```

```sh
python3 tools/check_layering.py            # layering ok: 66 module edges, all in the baseline
python3 tools/check_layering.py --report   # the measured graph, including the 2-cycles that still exist
```

The known exceptions are written down with their causes instead of hidden.
→ [Architecture](docs/concepts/architecture.md) · [Engine overview](docs/concepts/engine-overview.md)

---

## What can you build?

| | |
| --- | --- |
| **Procedural worlds** | Generate a reproducible world containing terrain, rivers, roads, settlements and vegetation — in three eras. ([tutorial](docs/tutorials/04-generate-a-world.md)) |
| **Living environments** | Simulate weather, moisture, vegetation and fire on the same world state. ([tutorial](docs/tutorials/05-simulate-the-world.md)) |
| **Real-time scenes** | Render the generated world with the full deferred PBR pipeline. ([tutorial](docs/tutorials/01-first-scene.md)) |
| **Tools and editors** | Inspect and modify the world through the built-in, Qt-free editor. ([tutorial](docs/tutorials/07-editor.md)) |
| **AI-driven worlds** | Expose engine operations through MCP and drive the same systems programmatically. ([tutorial](docs/tutorials/06-control-with-ai.md)) |

---

## 30 Seconds to Your First World

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/examples/fuhglgraphics_worldgen_screenshot --prefix my_world --mode world --seed 1337 --era medieval
```

You just generated a world from a seed — `my_world_world_castle.png`, `my_world_panorama.png` and five more
views. (The build itself takes a few minutes; the render takes seconds on a GPU. Headless on Linux:
`-DFUHGL_LINUX_BACKEND=EGL` and `FUHGL_BACKEND=surfaceless`, Mesa llvmpipe is enough, about two minutes.)
Requirements: a C++17 compiler, CMake ≥ 3.20, OpenGL ≥ 3.3 (GL 4.3 enables GPU particles, skinning and
culling). FuhGLCore is fetched automatically.

**Want to understand how it works? →** [Engine overview](docs/concepts/engine-overview.md) ·
[Full installation](docs/getting-started/installation.md)

---

## Learn the Engine

| | | |
| --- | --- | --- |
| **01** [First Scene](docs/tutorials/01-first-scene.md) | A lit, shadowed scene rendered to a PNG. | RENDER |
| **02** [Load a Model](docs/tutorials/02-load-gltf.md) | An imported glTF in the scene graph. | BUILD |
| **03** [Living Scene](docs/tutorials/03-living-scene.md) | Weather, water, fire and fog. | RENDER |
| **04** [Generate a World](docs/tutorials/04-generate-a-world.md) | A reproducible world from a seed. | GENERATE |
| **05** [Simulate the World](docs/tutorials/05-simulate-the-world.md) | Rain, drought and a spreading wildfire. | SIMULATE |
| **06** [Control with AI](docs/tutorials/06-control-with-ai.md) | An MCP session that edits and generates. | CONTROL |
| **07** [Build in the Editor](docs/tutorials/07-editor.md) | A scene saved and reopened, plus a generated world. | BUILD |
| **08** [Grow a World](docs/tutorials/08-grow-a-world.md) | A grown village, an overgrown ruin, a cave with a stream and its fauna. | GENERATE |

---

## Showcase

[docs/showcase.md](docs/showcase.md) walks through the engine as one story — Generate, Simulate, Render,
Water, Edit, Control — with the exact command behind every image.

## Documentation

| I want to … | Read |
| --- | --- |
| install and render something | [Getting started](docs/getting-started/installation.md) |
| see what it makes | [Showcase](docs/showcase.md) |
| follow a guided path | [Tutorials](docs/tutorials/README.md) (7 steps, scene → world → simulation → AI → editor) |
| understand the engine | [Concepts](docs/concepts/engine-overview.md) · [Architecture](docs/concepts/architecture.md) |
| look up a rendering effect | [Rendering](docs/rendering/deferred-renderer.md) |
| look up a world generator | [World](docs/world/world-generation.md) |
| use the editor | [Editor](docs/editor/user-guide.md) |
| contribute | [Developer](docs/developer/development.md) |
| see the plan / the history | [Roadmap](docs/project/roadmap.md) · [Changelog](CHANGELOG.md) · [Feature index (historical G-numbers)](docs/project/feature-index.md) |

All pages: [docs/README.md](docs/README.md). API reference: Doxygen (`cd docs && doxygen Doxyfile`).

## Development

```sh
cmake -S . -B build -DFUHGLGRAPHICS_BUILD_TESTS=ON
ctest --test-dir build -L unit                 # pure CPU tests (no GL context)
ctest --test-dir build -L gl_context           # headless GL smoke tests (Mesa llvmpipe is enough)
python3 tools/check_layering.py                # module dependency guard
python3 tools/check_doc_links.py               # every relative link and anchor in the markdown
```

Options: `-DFUHGLGRAPHICS_FUHGLCORE_DIR=<path>` (local FuhGLCore checkout),
`-DFUHGLGRAPHICS_BUILD_EXAMPLES=OFF`, `-DFUHGLGRAPHICS_BUILD_TOOLS=OFF`,
`-DFUHGLGRAPHICS_ENABLE_HARDENING=OFF`. Consume the installed package with
`find_package(FuhGlGraphics REQUIRED)` and `FuhGlGraphics::fuhglgraphics`.
Conventions, layout, CI: [docs/developer/development.md](docs/developer/development.md).
Found a vulnerability? Report it privately — see [SECURITY.md](SECURITY.md).

## Roadmap

The plan is integration, not feature count: finish the streaming → GPU-driven rendering path, put the special
materials (water, glass, fire, terrain) on the shared material block, and expose the simulation and world
generation through the command system so that MCP can drive them. See
[docs/project/roadmap.md](docs/project/roadmap.md).

## License

MIT — see [LICENSE](LICENSE).
