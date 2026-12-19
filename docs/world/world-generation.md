# World generation

`procedural::generateWorld()` builds a whole world from a seed in staged, deterministic CPU passes.
This page is the map of the generators; the concept page [Procedural worlds](../concepts/procedural-worlds.md)
covers the pipeline, modes and determinism guarantees.

![World map generated from a seed](../images/g31_worldgen_world_map.png)

## Why does it exist?

One call should give you a coherent world — terrain, climate, settlements, roads, vegetation — not
a pile of unrelated assets. Causality is what makes it coherent: terrain and climate decide where
settlements go, settlements generate roads, roads carve the terrain, vegetation keeps off the roads
and clutter collects where roads, cliffs and rivers are.

## How it works

```
Seed + WorldGenParams
 │
 ├─ Terrain      fBm / spline relief, lake basin                           [terrain.md]
 ├─ Hydrology    hydraulic + thermal erosion, terracing, rivers, flow map
 ├─ Climate      temperature + humidity maps, Whittaker biomes, splatmap
 ├─ Settlements  sites by flatness / dryness / water ──► cities, villages, hamlets
 │               A* road network (least-cost paths) ──► roads carve the terrain, bridges   [roads.md]
 │               houses on pads, road props, landmarks (era)               [buildings.md, cities.md]
 ├─ Vegetation   ecophysiological trees, bushes, rocks                     [vegetation.md]
 └─ Life         causal clutter + ambient life zones                       [ambient-life.md]
```

| Generator | Module | What it produces |
| --- | --- | --- |
| Noise (G24) | `math/noise.hpp` | seeded value / Perlin / simplex, fBm, ridged, warp |
| Marching cubes, SDF, Mandelbulb (G25, G29) | `procedural/marching_cubes.hpp`, `sdf.hpp` | caves, blobs, fractals; any SDF → mesh |
| L-systems (G26) | `lsystem.hpp` | trees, ferns, bushes, lightning bolts |
| WFC (G27) | `wfc.hpp` | dungeon and city layouts from edge-tagged tiles |
| Voronoi (G28) | `voronoi.hpp` | cells, cracked plates, district plates |
| Creatures, humans (G30, G32) | `creature*.hpp`, `humangen.hpp` | skeleton → SDF meshes, rigs, skin maps |
| World generator (G31) | `worldgen.hpp` | the pipeline above |
| Vegetation (G37) | `vegetation.hpp`, `grass.hpp` | trees/shrubs/palms by climate, grass tufts |
| Roads, bridges (G38) | `roadgen.hpp`, `bridgegen.hpp` | organic network, bridges over water/ravines |
| Clutter, life (G39) | `clutter.hpp`, `lifegen.hpp` | rockfall, litter, mushrooms, flocks, swarms |
| Eras, landmarks | `era.hpp`, `landmarks.hpp` | medieval/antique rule layer, churches, temples, walls, castles |

## Usage

```cpp
procedural::WorldGenParams p = procedural::worldPresetParams(42);
p.era = procedural::Era::Antique;
procedural::GeneratedWorld w = procedural::generateWorld(p);
// w.heightmap, w.splatmap, w.settlements, w.buildings, w.trees, … — CPU data, no GL
```

Via MCP: tool `procedural_worldgen` (modes `landscape | city | world`, `attach: true` adds terrain and
placements as scene nodes in a GL-bound host).

Save and reload the parameters (with `kWorldVersion`) as JSON with `worldGenParamsToString` /
`worldGenParamsFromString` from `procedural/worldgen_json.hpp`: [Saving a world](../concepts/procedural-worlds.md#saving-a-world).

## Example

[G31 tutorial](../en/tutorials/g31_worldgen.md) (landscape, city, village, world mode),
`fuhglgraphics_worldgen_screenshot`; [Journey 4](../tutorials/04-generate-a-world.md).

## Performance considerations

Generation is CPU-only; run it off the render thread. Only the vegetation meshes are generated in
parallel (`workerThreads`, 0 = auto, at most 8; the result does not depend on it); all other stages are sequential. For large worlds do not turn the result into GL meshes at once — stream it
([Streaming](streaming.md)).

## Limitations

Finite worlds on one heightmap; stages run once. Creature generators are outside the deterministic
world hash ([Determinism](../concepts/procedural-worlds.md#determinism)).

## Related systems

[Terrain](terrain.md) · [Roads](roads.md) · [Cities](cities.md) · [Buildings](buildings.md) ·
[Vegetation](vegetation.md) · [Weather](weather.md) · [Streaming](streaming.md)

## Source / Implementation

`include/fuhglgraphics/procedural/`, `src/procedural/`, tests `test_procedural_*`,
`test_worldgen_determinism`.
