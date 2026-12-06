# FuhGlGraphics

**A procedural real-time world engine for C++17** — render, generate, simulate and edit whole
worlds from a seed. Built on top of [FuhGLCore](https://github.com/FuhMhanShu/FuhGLCore)
(OpenGL, windowing, math), Qt-free, no third-party dependencies.

![A world generated from one seed](docs/images/g31_worldgen_panorama.png)

> 🇩🇪 **Deutsche Version:** [README.de.md](README.de.md) · Deutsche Tutorials: [docs/de/tutorials/](docs/de/tutorials/README.md)

## Why FuhGlGraphics?

Most rendering libraries stop at "draw this mesh". FuhGlGraphics keeps going:

- **One seed, one world.** `procedural::generateWorld()` builds terrain, rivers, biomes, a city,
  villages, roads, bridges, vegetation, clutter and ambient life in a staged pipeline that is
  deterministic per seed and parameters, and fingerprints every stage with a world hash.
- **A real renderer, not a toy.** A deferred PBR renderer with 34 registered effects, built on a
  frame render graph with pass timing and VRAM accounting.
- **The world lives.** Weather, soil moisture, vegetation growth and fire are coupled on one
  shared grid and feed back into the picture (wet roads, burn scars, flames).
- **Everything is a command.** Editor, MCP server and code go through the same undoable command
  system — which is what makes the engine drivable by an LLM over MCP.

## Highlights

### Rendering
Deferred renderer with PBR and IBL, cascaded / point / contact shadows, SSAO and HBAO, SSR,
screen-space GI, TAA with FSR1-style upscaling, bloom, DoF, lens flare, volumetric fog and
clouds, procedural sky, Gerstner / JONSWAP water, blackbody fire with heat haze, dispersive glass,
GPU particles, GPU skinning, decals, light probes, parallax mapping, subsurface scattering,
custom post passes. GPU-culled instance batches with LOD (compute on GL ≥ 4.3, CPU fallback on 3.3).
→ [docs/rendering/](docs/rendering/deferred-renderer.md)

### Procedural World Generation
Noise, terrain with erosion and rivers, Whittaker biomes, ecophysiological vegetation, organic
road networks and bridges, WFC cities with procedural houses, medieval / antique / modern eras,
marching cubes, L-systems, Voronoi, SDF fractals, procedural creatures and humans.
→ [docs/world/world-generation.md](docs/world/world-generation.md)

### Simulation
Weather state machine (day/night, seasons, moon, storms, lightning), a coupled grid simulation
(rain → soil moisture → vegetation → fuel → fire), live upload of the simulation fields to the GPU,
bit-identical save/load of the simulation state.
→ [docs/concepts/simulation.md](docs/concepts/simulation.md)

### Engine Infrastructure
Scene graph with a flat runtime view, glTF 2.0 import (own JSON / PNG / JPEG decoders), asset
database with stable ids and incremental import, GPU resource registry, shader library, world
streaming with LOD and region cache, JSON scene serialization, GPU profiler.
→ [docs/concepts/engine-overview.md](docs/concepts/engine-overview.md)

### Editor & MCP
A Qt-free editor on the engine's own UI layer (scene tree, inspector, gizmo, asset browser,
profiler, undo/redo) and a stdio MCP server with 50 tools.
→ [docs/editor/user-guide.md](docs/editor/user-guide.md) · [tutorial: build a scene in the editor](docs/tutorials/07-editor.md) · [docs/editor/overview.md](docs/editor/overview.md) · [docs/editor/automation.md](docs/editor/automation.md)

## What can you build?

### Procedural Worlds
A reproducible landscape or a complete world with a walled city, villages and roads — from
`worldPresetParams(seed)`, in any of three eras. ([tutorial](docs/tutorials/04-generate-a-world.md))

### Real-Time Rendering
Lit, shadowed, reflective scenes with water, fire, glass, fog and weather at interactive frame
rates, with a per-pass timing view. ([tutorial](docs/tutorials/01-first-scene.md))

### World Simulation
Rain that soaks the ground, grass that grows and withers, lightning that starts a wildfire
which the wind pushes across the map. ([tutorial](docs/tutorials/05-simulate-the-world.md))

## Architecture

```
                         FuhGlGraphics
                               │
        ┌──────────────────────┼──────────────────────┐
        │                      │                      │
     RENDER                GENERATE                SIMULATE
 render/ water/ particles/  procedural/          weather/ world/simulation
 anim/ probes/ shader/      world/worldgen        gpu/sim_fields
        │                      │                      │
        └──────────────────────┼──────────────────────┘
                               │
                             BUILD
          scene/  io/  assets/  gpu/  world/streaming  command/
                               │
                      ┌────────┴────────┐
                   Editor              MCP
               tools/editor       mcp/ + tools/mcp_server
```

Details, the measured module dependency graph and the known layering exceptions:
[docs/concepts/architecture.md](docs/concepts/architecture.md).

## Quick Start

Requirements: a C++17 compiler, CMake ≥ 3.20, OpenGL ≥ 3.3 (GL 4.3 enables GPU particles, GPU
skinning and GPU culling). FuhGLCore is fetched automatically.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -L unit      # no GPU needed

# render a generated world to a PNG (headless: FUHGL_BACKEND=surfaceless)
./build/examples/fuhglgraphics_worldgen_screenshot --prefix my_world --mode world --seed 7

# open the editor
./build/tools/editor/fuhglgraphics_editor
```

Generate a world in code (pure CPU, no GL context needed):

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>
using namespace fuhglgraphics::procedural;

WorldGenParams p = worldPresetParams(/*seed=*/7);   // city + villages + hamlets + roads
GeneratedWorld world = generateWorld(p);
std::string fingerprint = worldHash(world).hex();   // same seed + params => same hash
```

Consume the installed package from CMake:

```cmake
find_package(FuhGlGraphics REQUIRED)
target_link_libraries(your_app PRIVATE FuhGlGraphics::fuhglgraphics)
```

Full instructions: [docs/getting-started/installation.md](docs/getting-started/installation.md).

## Examples

Every example is a headless tool that renders to PNG — the same images you see in the docs.
The five showcase demos and how to run them are on the [Showcase page](docs/showcase.md):
`demo_renderer`, `demo_water`, `demo_world`, `demo_simulation`, `demo_editor`.
Per-feature tools live in [`examples/`](examples/).

## Documentation

| I want to … | Read |
| --- | --- |
| install and render something | [docs/getting-started/](docs/getting-started/installation.md) |
| follow a guided path | [Journey tutorials](docs/tutorials/README.md) (6 steps, scene → world → simulation → AI) |
| understand the engine | [Engine overview](docs/concepts/engine-overview.md) · [Architecture](docs/concepts/architecture.md) |
| look up a rendering effect | [docs/rendering/](docs/rendering/deferred-renderer.md) |
| look up a world generator | [docs/world/](docs/world/world-generation.md) |
| learn one feature in detail | [Feature tutorials](docs/en/tutorials/README.md) ([G-number index](docs/project/feature-index.md)) |
| contribute | [docs/developer/](docs/developer/development.md) |
| see the plan | [Roadmap](docs/project/roadmap.md) · [Changelog](CHANGELOG.md) |

All pages: [docs/README.md](docs/README.md). API reference: Doxygen (`cd docs && doxygen Doxyfile`).

## Showcase

[docs/showcase.md](docs/showcase.md) shows the engine as scenarios — a seed turning into a world,
a frame passing through the render graph, a storm turning into a wildfire.

## Development

```sh
cmake -S . -B build -DFUHGLGRAPHICS_BUILD_TESTS=ON
ctest --test-dir build -L unit                 # pure CPU tests (no GL context)
ctest --test-dir build -L gl_context           # headless GL smoke tests (Mesa llvmpipe is enough)
python3 tools/check_layering.py                # module dependency guard
```

Options: `-DFUHGLGRAPHICS_FUHGLCORE_DIR=<path>` (local FuhGLCore checkout),
`-DFUHGLGRAPHICS_BUILD_EXAMPLES=OFF`, `-DFUHGLGRAPHICS_BUILD_TOOLS=OFF`,
`-DFUHGLGRAPHICS_ENABLE_HARDENING=OFF`. Conventions, layout, CI: [docs/developer/development.md](docs/developer/development.md).

Found a vulnerability? Report it privately — see [SECURITY.md](SECURITY.md).

## Roadmap

The plan is integration, not feature count: finish the streaming → GPU-driven rendering path, put
the special materials (water, glass, fire, terrain) on the shared material block, and expose the
simulation and world generation through the command system so that MCP can drive them.
See [docs/project/roadmap.md](docs/project/roadmap.md).

## License

MIT — see [LICENSE](LICENSE).
