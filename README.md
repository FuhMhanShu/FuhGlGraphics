# FuhGlGraphics

### A procedural real-time world engine for C++17.

**A seed becomes a living world.**
Generate terrain, rivers, cities, vegetation and life. Simulate weather, moisture and fire.
Render everything in real time. Edit the world by hand — or drive it through MCP and AI.

![Seed 1337, medieval era: a castle on its hill behind the city wall, a lake and snow-capped peaks](docs/images/showcase/hero.png)

<sub>Seed 1337 · one `generateWorld()` call · rendered headless by `fuhglgraphics_worldgen_screenshot`
(software rendering, no GPU). Qt-free, no third-party dependencies, built on
[FuhGLCore](https://github.com/FuhMhanShu/FuhGLCore). Every image in this repository is real engine output —
[how to reproduce it](docs/demos.md#keeping-this-page-true).</sub>

> 🇩🇪 **Deutsche Version:** [README.de.md](README.de.md) · Deutsche Tutorials: [docs/de/tutorials/](docs/de/tutorials/README.md)

**[What you get, and how fast](#what-you-get-and-how-fast) · [What the engine can do](#what-the-engine-can-do) ·
[First world in 30 seconds](#30-seconds-to-your-first-world) · [All tech demos](docs/demos.md) ·
[Showcase](docs/showcase.md) · [Documentation](docs/README.md)**

---

## What you get, and how fast

One command each. The times are measured wall-clock seconds for the whole run — generation, baking,
rendering every shot, writing the PNGs — **with software rendering on a 4-core cloud VM without a GPU**
(Mesa llvmpipe). A GPU makes the rendering part much faster; the CPU generation part stays the same.

| You want … | You run | Takes | You get |
| --- | --- | --- | --- |
| **a whole world as data** | `generateWorld(worldPresetParams(1337))` — pure CPU, no GL | **0.73 s** | terrain, rivers, biomes, a walled city with castle, villages, one road network, ~107 houses, trees, life — reproducible down to a [hash](#deterministic-worlds) |
| **that world rendered** | `fuhglgraphics_worldgen_screenshot --mode world --seed 1337` | 2.6 min | [map, panorama and five ground views](docs/demos.md#world) |
| **a lit PBR scene** | `fuhglgraphics_scene_screenshot` | 3.1 s | [deferred PBR, cascaded shadows, IBL, TAA](docs/demos.md#scene-graph) |
| **a storm that becomes a wildfire** | `fuhglgraphics_worldgen_screenshot --mode firestory` | 1.2 min | [five frames of a simulated fire](docs/demos.md#wildfire) |
| **a grown village** | `fuhglgraphics_grown_world_screenshot --scene village` | 1.9 s | [square, well, roads, aged houses with ivy](docs/demos.md#grown-village) |
| **a cave with a stream and fauna** | `fuhglgraphics_grown_world_screenshot --scene cave` | 3.6 s | [crystals, glowing fungi, bats, olms, fish](docs/demos.md#grown-cave) |
| **a furnished dungeon level** | `fuhglgraphics_dungeon_level_screenshot --era medieval` | 0.7 s | [rooms with roles, doors, props, lights](docs/demos.md#dungeon-levels) |
| **30 game props per era** | `fuhglgraphics_medieval_props_screenshot --mode lineup` | 0.3 s | [furniture, doors, tools, containers, lamps with LODs](docs/demos.md#props) |
| **characters and creatures** | `fuhglgraphics_creature_lineup` | 2.7 min | [humans, zombies, creatures, walk poses](docs/demos.md#lineups) |
| **rivers and waterfalls** | `fuhglgraphics_river_screenshot --shot all` | 48 s | [a river finds its way down a valley](docs/demos.md#rivers) |
| **everything in one frame** | `fuhglgraphics_apocalypse_showcase` | 1.4 min | [a burning village, 90 zombies, 60 000 grass tufts](docs/demos.md#apocalypse) |
| **an AI editing the scene** | MCP `tools/call` → `fuhglgraphics_mcp_server` / editor console | 1.2 s | [undoable, logged edits](#the-engine-can-be-driven-by-ai) |
| **every demo, from scratch** | `cmake --build build -j` then `tools/render_demos.sh` | build about 3 min, demos 20.1 min | [all 60 tech demos](docs/demos.md) |

The building blocks are just as direct: one call to `generateVillage`, `generateDungeonLevel`,
`generateCaveLevel`, `generateMedievalProp`, `VegetationGenerator`, `generateCaveCreature`, … returns plain
mesh and placement data you can render, stream, export or hand to a game engine.

### What can you build?

| | |
| --- | --- |
| **Procedural worlds** | Generate a reproducible world containing terrain, rivers, roads, settlements and vegetation — in three eras. ([tutorial](docs/tutorials/04-generate-a-world.md)) |
| **Living environments** | Simulate weather, moisture, vegetation and fire on the same world state. ([tutorial](docs/tutorials/05-simulate-the-world.md)) |
| **Real-time scenes** | Render the generated world with the full deferred PBR pipeline. ([tutorial](docs/tutorials/01-first-scene.md)) |
| **Game content** | Furnished dungeons, caves, ruins, villages and period props for your own game. ([tutorial](docs/tutorials/08-grow-a-world.md)) |
| **Tools and editors** | Inspect and modify the world through the built-in, Qt-free editor. ([tutorial](docs/tutorials/07-editor.md)) |
| **AI-driven worlds** | Expose engine operations through MCP and drive the same systems programmatically. ([tutorial](docs/tutorials/06-control-with-ai.md)) |

---

## What the engine can do

60 tech demos, one per system — click a picture for its command, systems and run time.

| | | | |
| --- | --- | --- | --- |
| [![Deferred PBR renderer](docs/images/demos/deferred.png)](docs/demos.md#deferred)<br>**Deferred PBR renderer** | [![Landscape, sky, god rays, shadow kit](docs/images/demos/landscape.png)](docs/demos.md#landscape)<br>**Landscape, sky, god rays, shadow kit** | [![Voxel cone traced GI](docs/images/demos/voxel-gi.png)](docs/demos.md#voxel-gi)<br>**Voxel cone traced GI** | [![Parallax occlusion mapping](docs/images/demos/parallax.png)](docs/demos.md#parallax)<br>**Parallax occlusion mapping** |
| [![Lens flare, anamorphic streaks, HBAO](docs/images/demos/lens-flare.png)](docs/demos.md#lens-flare)<br>**Lens flare, anamorphic streaks, HBAO** | [![Volumetric fog and clouds](docs/images/demos/volumetric-fog.png)](docs/demos.md#volumetric-fog)<br>**Volumetric fog and clouds** | [![Weather system](docs/images/demos/weather.png)](docs/demos.md#weather)<br>**Weather system** | [![Water](docs/images/demos/water.png)](docs/demos.md#water)<br>**Water** |
| [![Rivers and waterfalls](docs/images/demos/rivers.png)](docs/demos.md#rivers)<br>**Rivers and waterfalls** | [![Fire, heat haze and glass](docs/images/demos/fire-glass.png)](docs/demos.md#fire-glass)<br>**Fire, heat haze and glass** | [![Ice cave](docs/images/demos/ice-cave.png)](docs/demos.md#ice-cave)<br>**Ice cave** | [![Sunrise: every effect at once](docs/images/demos/sunrise.png)](docs/demos.md#sunrise)<br>**Sunrise: every effect at once** |
| [![2D UI layer](docs/images/demos/ui.png)](docs/demos.md#ui)<br>**2D UI layer** | [![Photogrammetry-style scan assets](docs/images/demos/scan-assets.png)](docs/demos.md#scan-assets)<br>**Photogrammetry-style scan assets** | [![SDF and fractals](docs/images/demos/mandelbulb.png)](docs/demos.md#mandelbulb)<br>**SDF and fractals** | [![Ecophysiological vegetation](docs/images/demos/vegetation.png)](docs/demos.md#vegetation)<br>**Ecophysiological vegetation** |
| [![A whole world from a seed](docs/images/demos/world.png)](docs/demos.md#world)<br>**A whole world from a seed** | [![Simulation: a storm becomes a wildfire](docs/images/demos/wildfire.png)](docs/demos.md#wildfire)<br>**Simulation: a storm becomes a wildfire** | [![Grown village](docs/images/demos/grown-village.png)](docs/demos.md#grown-village)<br>**Grown village** | [![Cave with a stream and its fauna](docs/images/demos/grown-cave.png)](docs/demos.md#grown-cave)<br>**Cave with a stream and its fauna** |
| [![Furnished dungeon levels](docs/images/demos/dungeon-levels.png)](docs/demos.md#dungeon-levels)<br>**Furnished dungeon levels** | [![Period props (medieval, antique, modern)](docs/images/demos/props.png)](docs/demos.md#props)<br>**Period props (medieval, antique, modern)** | [![Character pipeline](docs/images/demos/characters.png)](docs/demos.md#characters)<br>**Character pipeline** | [![Strand hair + simulated garments](docs/images/demos/hair-cloth.png)](docs/demos.md#hair-cloth)<br>**Strand hair + simulated garments** |
| [![Procedural creatures](docs/images/demos/creatures.png)](docs/demos.md#creatures)<br>**Procedural creatures** | [![Humans, zombies, creatures: line-ups](docs/images/demos/lineups.png)](docs/demos.md#lineups)<br>**Humans, zombies, creatures: line-ups** | [![The end of the valley](docs/images/demos/apocalypse.png)](docs/demos.md#apocalypse)<br>**The end of the valley** | [![Editor console = MCP tool calls](docs/images/demos/editor-console.png)](docs/demos.md#editor-console)<br>**Editor console = MCP tool calls** |

| Area | Systems | Demos |
| --- | --- | --- |
| **Renderer** | deferred PBR, IBL, cascaded / point / contact shadows (PCF, PCSS, VSM), SSAO / HBAO, SSR, light probes, screen-space GI, voxel cone traced GI, decals, parallax occlusion mapping, subsurface, physical atmosphere, cloud shadows, terrain layers, render graph with per-pass timing, GPU culling + indirect draw | [renderer](docs/demos.md#renderer-lighting-shadows-global-illumination) |
| **Post-processing** | bloom, lens flare, anamorphic streaks, chromatic aberration, DoF (hex bokeh), TAA, FSR1-style upscaling, 4 tonemappers, vignette / grain, custom post passes, comic look, debug HUD | [post](docs/demos.md#post-processing) |
| **Atmosphere and elements** | volumetric fog and clouds, weather state machine with day cycle and lightning, wetness and puddles, GPU particles, Gerstner water, sea state from wind / fetch / depth, rivers and waterfalls, blackbody fire, heat haze, glass | [elements](docs/demos.md#atmosphere-weather-water-fire-glass) |
| **Scene and assets** | scene graph, glTF 2.0 import, `.fasset` / JSON serialisation, picking, CPU and GPU skinning, animation clips, 2D UI layer (world-space and HUD), photogrammetry-style scan assets | [scene](docs/demos.md#scene-assets-animation-ui) |
| **Procedural building blocks** | noise, marching cubes, L-systems, wave function collapse, Voronoi, SDF / fractals, terrain + LOD, ecophysiological vegetation, impostors | [blocks](docs/demos.md#procedural-building-blocks) |
| **Worlds** | six-stage world generator (terrain → hydrology → climate → settlements → vegetation → life), three eras, roads and bridges, cities, houses, landmarks, real-terrain geo import, chunked streaming, coupled weather / moisture / fire simulation | [worlds](docs/demos.md#worlds) |
| **Game content** | modular dungeons, furnished dungeon levels, grown caves with streams, grown villages, ruins, weathering, overgrowth, 30 period props per era (medieval, antique, modern) | [content](docs/demos.md#game-content-levels-and-props) |
| **Characters** | joints-first anatomy (bones → muscles → skin → hair), DQS / PSD skinning, SSSS skin, strand hair, cloth simulation, procedural creatures, zombies, cave fauna | [characters](docs/demos.md#characters-and-creatures) |
| **Editor and AI** | Qt-free editor on one undoable command stack, 50 MCP tools over JSON-RPC, console = MCP calls | [editor](docs/demos.md#editor-and-ai-control) |

What is still open is listed honestly in the [roadmap](docs/project/roadmap.md) and the
[game-content plan](docs/world/procedural-game-assets.md#status-what-already-ships).

---

## 30 Seconds to Your First World

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/examples/fuhglgraphics_worldgen_screenshot --prefix my_world --mode world --seed 1337 --era medieval
```

You just generated a world from a seed — `my_world_world_castle.png`, `my_world_panorama.png` and five more
views. The build takes about 3 min on 4 cores; the world run takes 2.6 min with software rendering
and seconds on a GPU. Headless on Linux: `-DFUHGL_LINUX_BACKEND=EGL` and `FUHGL_BACKEND=surfaceless`, Mesa
llvmpipe is enough. Requirements: a C++17 compiler, CMake ≥ 3.20, OpenGL ≥ 3.3 (GL 4.3 enables GPU
particles, skinning and culling). FuhGLCore is fetched automatically.

**Want to understand how it works? →** [Engine overview](docs/concepts/engine-overview.md) ·
[Full installation](docs/getting-started/installation.md)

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
(`--mode stages`). Measured on a 4-core cloud VM, the whole pipeline takes about 0.73 s on one CPU thread
(39 + 6 + 9 + 366 + 283 + 27 ms).</sub>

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
    vegetation   e0ad68c3af81b1f7
    life         d2ad4f0dfc1c87cd   =   worldHash(world).hex()
```

*The same seed, parameters and engine version produce the same world.* These are real values from
`fuhglgraphics_worldgen_screenshot --mode stages --seed 1337 --era medieval`; every partial run
(`stopAfter`) reproduced the same prefix of this list. The generators use a libm-free math layer and
`-ffp-contract=off`, so the hash is meant to hold across machines, not only across runs — a golden hash is
pinned in [`tests/test_worldgen_determinism.cpp`](tests/test_worldgen_determinism.cpp). Scope and limits
(creature generators and GPU output are not hashed; a generator change changes the hash on purpose and bumps
`kWorldVersion`): [Determinism](docs/concepts/procedural-worlds.md#determinism). The parameters of a world are
saved as JSON with that version: [Saving a world](docs/concepts/procedural-worlds.md#saving-a-world).

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>
using namespace fuhglgraphics::procedural;

WorldGenParams p = worldPresetParams(1337);
p.era = Era::Medieval;
GeneratedWorld world = generateWorld(p);          // pure CPU, no GL context
std::string fingerprint = worldHash(world).hex(); // "d2ad4f0dfc1c87cd" for the line above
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
LLM / user ──► MCP client ──► fuhglgraphics_mcp_server   (JSON-RPC 2.0 over stdio, 57 tools)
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
python3 tools/check_layering.py            # layering ok: 71 module edges, all in the baseline
python3 tools/check_layering.py --report   # the measured graph, including the 2-cycles that still exist
```

The known exceptions are written down with their causes instead of hidden.
→ [Architecture](docs/concepts/architecture.md) · [Engine overview](docs/concepts/engine-overview.md)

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

## Showcase and tech demos

[docs/demos.md](docs/demos.md) shows every system with a picture, the command and its measured run time.
[docs/showcase.md](docs/showcase.md) walks through the engine as one story — Generate, Simulate, Render,
Water, Edit, Control — with the exact command behind every image.

## Documentation

| I want to … | Read |
| --- | --- |
| install and render something | [Getting started](docs/getting-started/installation.md) |
| see what it makes | [Tech demos](docs/demos.md) · [Showcase](docs/showcase.md) |
| follow a guided path | [Tutorials](docs/tutorials/README.md) (8 steps, scene → world → simulation → AI → editor → grown world) |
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

[PolyForm Noncommercial 1.0.0](LICENSE): free for private individuals, schools and other noncommercial use.
Commercial use requires a paid license. Details: [LICENSING.md](LICENSING.md).
