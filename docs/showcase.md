# Showcase

**One seed, one world, from generation to AI control.** Every image on this page is real engine output:
seed 1337, era medieval, rendered headless by the example tools in this repository. Under each image is the
command that makes it.

![Seed 1337: castle behind the city wall, lake and peaks](images/showcase/hero.png)

| Chapter | What you see |
| --- | --- |
| [1 · Generate](#1--generate) | A seed becomes terrain, rivers, a city, vegetation and life — stage by stage |
| [2 · Simulate](#2--simulate) | Weather moves through the world; a dry storm becomes a wildfire |
| [3 · Render](#3--render) | The frame behind it: deferred PBR, shadows, IBL, post chain |
| [4 · Water](#4--water) | Waves derived from wind, fetch and depth |
| [5 · Edit](#5--edit) and [6 · Control with AI](#6--control-with-ai) | One command model for the editor and for MCP |
| [Run the complete showcase](#run-the-complete-showcase) | One script reproduces every image |

## 1 · Generate

![Pipeline: the same seed after each of the six stages](images/showcase/generate.gif)

`--mode stages` stops the generator after each stage (`WorldGenParams::stopAfter`) and renders the partial
world from one fixed camera. The tool also prints the stage fingerprints; these are the real values for seed
1337 / medieval:

| Stage | Hash | Time (4-core VM, CPU) |
| --- | --- | --- |
| Terrain | `99a6e5ce158ba312` | 39 ms |
| Hydrology | `31707412cfeffffc` | 6 ms |
| Climate | `feb5b81b5fa47cf8` | 9 ms |
| Settlements | `09f552595f7a24b4` | 366 ms |
| Vegetation | `e0ad68c3af81b1f7` | 283 ms |
| Life | `d2ad4f0dfc1c87cd` | 27 ms |

The last row is the hash of the finished world. Same seed, parameters and engine version → same hashes; if one
differs, the first differing row names the stage that diverged.
Details and limits: [Procedural worlds](concepts/procedural-worlds.md).

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix stages --mode stages --seed 1337 --era medieval
```

| | |
| --- | --- |
| ![Gate](images/showcase/world_gate.png) | ![Village](images/showcase/world_village.png) |

The finished world from ground level (`--mode world` writes the map, a panorama and five more views per run):

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix world --mode world --seed 1337 --era medieval
```

![Panorama](images/showcase/world_panorama.png)

Read: [Tutorial 4](tutorials/04-generate-a-world.md) · [Terrain](world/terrain.md) · [Roads](world/roads.md) ·
[Cities](world/cities.md) · [Eras](world/eras.md)

## 2 · Simulate

### A storm becomes a wildfire

![Wildfire sequence](images/showcase/wildfire.gif)

| Spring | The strike | Ignition | Wildfire | Aftermath |
| --- | --- | --- | --- | --- |
| ![](images/showcase/fire_1_spring.png) | ![](images/showcase/fire_2_storm.png) | ![](images/showcase/fire_3_ignition.png) | ![](images/showcase/fire_4_wildfire.png) | ![](images/showcase/fire_5_aftermath.png) |

The tool runs the real `world::WorldSimulation`: a wet spring, a dry summer, then a thunderstorm whose
lightning flash enters as `SimInputs::lightningFlash`. The simulation picks the strike cell itself and ignites
it only if the cell carries dry fuel; wind spreads the fire, burnt trees thin out, the terrain tints to ash.
The tool tries successive simulation seeds until a strike lands in the middle of the map (a camera
requirement, not a scripted ignition). Nothing is edited between frames except the time that passes.

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix fire --mode firestory --seed 1337
```

Scope: the fire is a localized event on a coarse grid (a few percent of the cells), not a fluid simulation.

### Weather over the same world

| Dawn | Noon | Sunset | Night |
| --- | --- | --- | --- |
| ![](images/showcase/day_dawn.png) | ![](images/showcase/day_noon.png) | ![](images/showcase/day_sunset.png) | ![](images/showcase/day_night.png) |

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix day  --mode daycycle --seed 1337 --era medieval
./build/examples/fuhglgraphics_worldgen_screenshot --prefix rain --mode rain     --seed 1337 --era medieval
```

![Rain storm over the town](images/showcase/rain_storm.png)

Read: [Simulation](concepts/simulation.md) · [Weather](world/weather.md) · [Tutorial 5](tutorials/05-simulate-the-world.md)

## 3 · Render

![Scene graph demo](images/showcase/renderer.png)

A scene graph with textured ground, an instanced pillar grid, three lamps, cascaded sun shadows, IBL, TAA,
upscaling and tonemapping — the same render graph that draws the world above.

```sh
./build/examples/fuhglgraphics_scene_screenshot --out renderer.png --width 1600 --height 900
```

Read: [Deferred renderer](rendering/deferred-renderer.md) · [Render graph](developer/render-graph.md) ·
[Tutorial 1](tutorials/01-first-scene.md)

## 4 · Water

![Water](images/showcase/water.png)

Gerstner waves with planar reflection, refraction, foam and a sun glint. The sea-state tool derives the waves
from wind speed, fetch and depth — Beaufort 9:

```sh
./build/examples/fuhglgraphics_water_screenshot     --out water.png --width 1600 --height 900
./build/examples/fuhglgraphics_sea_state_screenshot --out sea9.png  --beaufort 9 --width 1600 --height 900
```

![Beaufort 9](images/showcase/sea_beaufort9.png)

Read: [Water](rendering/water.md)

## 5 · Edit

The Qt-free editor runs on one `CommandStack`: menus, inspector, gizmo and console create the same undoable
commands. The World tab holds CSG, Generate, Weather and Life panels.

```sh
./build/tools/editor/fuhglgraphics_editor
```

Read: [Editor user guide](editor/user-guide.md) · [Tutorial 7](tutorials/07-editor.md)

## 6 · Control with AI

![Editor console session](images/showcase/editor_console.png)

The editor can run console lines headless and take a screenshot; the three lines below are the same
`tools/call` requests an MCP client sends, and `command_log` prints what the engine recorded:

```sh
./build/tools/editor/fuhglgraphics_editor --screenshot editor_console.png --width 1600 --height 900 --frames 12 --tab 5 \
  --console 'scene_add_shape {"shape":"sphere","name":"ball","radius":0.8,"translation":[0,0.9,2]}' \
  --console 'scene_set_material {"name":"ball","albedo":[0.9,0.15,0.1],"metallic":0.9,"roughness":0.25}' \
  --console 'scene_add_light {"type":"point","name":"lamp","translation":[-2,1.8,1],"color":[0.3,0.5,1.0],"intensity":40,"range":8}' \
  --console 'command_log {}'
```

What is bound depends on the host. The stock MCP server has no command stack (no undo), no simulation and no
renderer, and there is no tool that returns a frame; the editor console binds the command stack and the GL
meshes; `weather_*` / `sim_*` tools need an application that binds them, and neither shipped host does.

Read: [Automation](editor/automation.md) · [Console cookbook](editor/console-cookbook.md) ·
[Tutorial 6](tutorials/06-control-with-ai.md)

## 7 · Grow a world

![Village, ruin, cave, cave dwellers](images/pa3_hero.png)

A village grows around its well, the forest takes back a ruin, and a stream
runs through a cave full of bats, spiders, olms and blind fish. Everything
comes from seeds:

```sh
./build/examples/fuhglgraphics_grown_world_screenshot --scene village --view street --out street.png
./build/examples/fuhglgraphics_grown_world_screenshot --scene cave --out cave.png
```

Read: [Tutorial 8](tutorials/08-grow-a-world.md) · [Villages](world/villages.md) · [Cave fauna](world/cave-fauna.md)

## 8 · Rivers and waterfalls

![A river with two waterfalls running into a lake](images/water2/river_wide.png)

| Main waterfall | Rapids |
| --- | --- |
| ![](images/water2/river_falls.png) | ![](images/water2/river_rapids.png) |

The river finds its own way down the valley. Its hydraulics follow Manning's
formula, so it runs faster and foams on steep reaches. At the cliffs it falls in
ballistic curtains into plunge pools. The flow-water pass moves the ripples
downstream and reflects the banks.

```sh
./build/examples/fuhglgraphics_river_screenshot --prefix river --shot all
```

Read: [Rivers and waterfalls](world/rivers.md) · [Water](rendering/water.md)

## The end of the valley

![Apocalypse: a zombie horde overruns a burning village in a mountain valley](images/showcase/apocalypse.png)

The scene combines these systems in one frame:
- the sun in a mountain notch with volumetric light and god rays;
- a cumulus sky;
- a lake;
- seven plant species and 60 000 grass tufts;
- a burning medieval village with smoke and embers;
- 90 procedural zombies (humangen → zombify → walk pose) streaming across the
  meadow.

`--calm` shows the same valley before the end.

```sh
./build/examples/fuhglgraphics_apocalypse_showcase --out apocalypse.png --width 1920 --height 1080
```

## Run the complete showcase

```sh
tools/render_showcase.sh build showcase_out 1337          # renders everything (about 25 min with software GL)
python3 tools/make_showcase_media.py showcase_out          # picks, compresses, builds the GIFs → docs/images/showcase/
```

`render_showcase.sh` writes one log per tool into the output directory; a failing tool does not stop the rest.
`make_showcase_media.py` only copies, recompresses (`docs/compress_png.py --lossy`) and sequences real frames; the GIFs are
slideshows of the PNGs above (Pillow needed, otherwise they are skipped). Linux headless needs an EGL build
and Mesa: [installation](getting-started/installation.md). Absolute timings depend on the machine; the
stage hashes do not.

## Where the other images went

The per-feature images (SSAO on/off, bloom, probes, decals, lens flare, …) are not part of this story. Every
system has its own entry with picture, command and measured run time in the [tech-demo gallery](demos.md);
the comparison shots live next to the pages that explain the effect, for example
[post-processing](rendering/post-processing.md) and [lighting](rendering/lighting.md). The CI reference
images are rendered by the `docs-screenshots` CI job.
