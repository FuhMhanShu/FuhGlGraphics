# Showcase

Five demos show the engine as scenarios rather than as a feature list. They are existing tools —
nothing here is a separate program — mapped to one name each so that they are easy to run and to refer to.

| Demo | Pillars | Tool |
| --- | --- | --- |
| `demo_renderer` | RENDER | `fuhglgraphics_scene_screenshot` |
| `demo_water` | RENDER | `fuhglgraphics_water_screenshot` (and `fuhglgraphics_sea_state_screenshot`) |
| `demo_world` | GENERATE | `fuhglgraphics_worldgen_screenshot --mode world` |
| `demo_simulation` | SIMULATE | `fuhglgraphics_worldgen_screenshot --mode wildfire` (+ weather) |
| `demo_editor` | BUILD, CONTROL | `fuhglgraphics_editor --screenshot` |

Run all five headless into one directory:

```sh
tools/render_showcase.sh build showcase_out
```

(Linux headless needs an EGL build and Mesa: [installation](getting-started/installation.md).)

## demo_renderer — a frame through the render graph

![Scene graph demo](images/g9_scene_graph.png)

A scene graph with textured ground, a two-mesh hero node, an instanced pillar grid and three lamps; sun
with cascaded shadows, IBL, TAA, upscaling and tonemapping.

```sh
./build/examples/fuhglgraphics_scene_screenshot --out demo_renderer.png
```

Scenario: *a frame passes through the passes* — G-buffer → shadows → SSAO → lighting → post chain.
Read: [Deferred renderer](rendering/deferred-renderer.md), [Journey 1](tutorials/01-first-scene.md).

## demo_water — physical water

![Water](images/g13_water_1280x720.png)

Gerstner waves with planar reflection, refraction, foam and a sun glint. The sea-state tool derives the waves
from wind speed, fetch and depth:

```sh
./build/examples/fuhglgraphics_water_screenshot --out demo_water.png
./build/examples/fuhglgraphics_sea_state_screenshot --out sea9.png --beaufort 9
```

![Beaufort 9](images/g43_sea_beaufort9.png)

Read: [Water](rendering/water.md).

## demo_world — a seed becomes a world

![World map](images/g31_worldgen_world_map.png)

Terrain with rivers and a lake, a walled city on a leveled pad, villages, hamlets, one road network,
vegetation and clutter — all from `worldPresetParams(seed)`. The tool writes several views per run
(`<prefix>_panorama.png`, `<prefix>_world_map.png`, `_world_gate.png`, `_world_village.png`, `_world_castle.png`,
`_world_landmark.png`, `_world_meadow.png`):

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix demo_world --mode world --seed 7 --era medieval
```

| City gate | Village | Medieval era | Antique era |
| --- | --- | --- | --- |
| ![](images/g31_worldgen_world_gate.png) | ![](images/g31_worldgen_world_village.png) | ![](images/g47_medieval_world_gate.png) | ![](images/g47_antique_world_gate.png) |

Scenario: *a seed turns into a world.* Read: [World generation](world/world-generation.md),
[Journey 4](tutorials/04-generate-a-world.md).

## demo_simulation — a storm becomes a wildfire

![Wildfire](images/g46_wildfire.png)

A landscape after a dry summer: the coupled simulation lets lightning start a fire that the wind pushes
across the vegetation; burn scars and drought colours appear on the terrain (`--live-sim` samples them live
from the simulation's field atlas instead of baking them); the image is written as `<prefix>_wildfire.png`. The weather tool shows the other half — the
sky and rain that drive the simulation:

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix demo_simulation --mode wildfire --live-sim
./build/examples/fuhglgraphics_weather_screenshot --out storm.png --weather storm --tod 17
```

![Storm](images/g38_weather_storm.png)

Read: [Simulation](concepts/simulation.md), [Fire](rendering/fire.md), [Weather](world/weather.md),
[Journey 5](tutorials/05-simulate-the-world.md).

## demo_editor — build and control

```sh
./build/tools/editor/fuhglgraphics_editor --screenshot demo_editor.png --frames 30
```

The screenshot shows the editor's demo scene with the scene tree on the left and the inspector / assets /
animation tabs on the right (1600 × 900). Without
`--screenshot` it opens a window; with `FUHGL_BACKEND=surfaceless` it renders headless. The console tab
drives the same command layer as an AI client does ([Automation](editor/automation.md),
[Journey 6](tutorials/06-control-with-ai.md)). The editor screenshots used in the manual and the [editor tutorial](tutorials/07-editor.md) are in
`docs/images/editor/` (rendered with 1920 x 1080 through the real `EditorApp`, see
[user guide](editor/user-guide.md)).

## Regenerating the documentation images

The CI job `docs-screenshots` renders the reference images (`docs/images/`) with the tools above on Mesa
llvmpipe ([CI](developer/ci.md)). Image file names keep the historical G-numbers (for example
`g46_wildfire.png`, `g47_*`) so that existing links stay valid.
