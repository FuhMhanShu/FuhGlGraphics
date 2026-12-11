# Journey tutorials

Eight steps from an empty window to an AI-controlled world (step 7 is the editor tutorial: it needs no code; step 8 grows a world of villages, ruins, caves and cave dwellers). Each tutorial builds on the previous one, uses
only real API (the code is compiled against the library) and ends with what you should see.

| # | Tutorial | You build | Pillar |
| --- | --- | --- | --- |
| 1 | [Your first scene](01-first-scene.md) | a lit, shadowed scene rendered to a PNG | RENDER |
| 2 | [Load a glTF model](02-load-gltf.md) | an imported model in the scene graph | BUILD |
| 3 | [A living scene](03-living-scene.md) | weather, water, fire and fog | RENDER |
| 4 | [Generate a world](04-generate-a-world.md) | a reproducible world from a seed | GENERATE |
| 5 | [Simulate the world](05-simulate-the-world.md) | rain, drought and a spreading wildfire | SIMULATE |
| 6 | [Control the engine with AI](06-control-with-ai.md) | an MCP session that edits and generates | CONTROL |
| 7 | [Build a scene in the editor](07-editor.md) | a lit scene, saved and reopened, plus a generated world — all in the GUI | BUILD |
| 8 | [Grow a world](08-grow-a-world.md) | a grown village, an overgrown ruin, a cave with a stream and its fauna | GENERATE |

Prerequisite: [installation](../getting-started/installation.md). Steps 4–6 need no GL context for
their code (steps 1–3 and the screenshots do).

## Where the feature tutorials fit

The 36 feature tutorials ([English](../en/tutorials/README.md), [Deutsch](../de/tutorials/README.md)) go deep
on one feature each and are numbered by the historical G-numbers. Use them after the journey:

| Journey step | Deeper tutorials |
| --- | --- |
| 1 First scene | [G3 deferred renderer](../en/tutorials/g3_deferred_renderer.md), [G9 scene graph](../en/tutorials/g9_scene_graph.md), [G23 tonemap](../en/tutorials/g23_tonemap.md) |
| 2 glTF | [G4 glTF loader](../en/tutorials/g4_gltf_loader.md), [G6 animation](../en/tutorials/g6_animation.md), [G14 GPU skinning](../en/tutorials/g14_gpu_skinning.md) |
| 3 Living scene | [G13 water](../en/tutorials/g13_water.md), [G21 fog](../en/tutorials/g21_volumetric_fog.md), [G22 wetness](../en/tutorials/g22_wetness.md), [G38 weather](../en/tutorials/g38_weather.md), [G43–G45 sea, fire, glass](../en/tutorials/g43_g45_sea_fire_glass.md) |
| 4 Generate | [G24 noise](../en/tutorials/g24_procedural_noise.md), [G31 worldgen](../en/tutorials/g31_worldgen.md), [G37 vegetation](../en/tutorials/g37_vegetation.md), [G38 roads](../en/tutorials/g38_roads.md), [G39 ambient life](../en/tutorials/g39_ambient_life.md) |
| 5 Simulate | [Simulation concept](../concepts/simulation.md), [G38 weather](../en/tutorials/g38_weather.md) |
| 6 AI | [G12 editor + MCP](../en/tutorials/g12_asset_creator.md), [Automation](../editor/automation.md) |
| 7 Editor | [Editor user guide](../editor/user-guide.md), [Console cookbook](../editor/console-cookbook.md) |
| 8 Grow | [Weathering](../world/weathering.md), [overgrowth](../world/overgrowth.md), [ruins](../world/ruins.md), [cave levels](../world/cave-levels.md), [cave fauna](../world/cave-fauna.md), [villages](../world/villages.md), [G30 creatures](../en/tutorials/g30_creature.md) |

The complete mapping is the [feature index](../project/feature-index.md).
