# Terrain

How the height field, water and biomes of a generated world come about, and how the terrain is
drawn. *(History: G20, G24, G31, G42.)*

![Generated landscape](../images/g31_worldgen_landscape.png)

## Why does it exist?

Everything else in a world — settlements, roads, vegetation, weather response — hangs off the terrain.
It must be believable (eroded, with rivers), reproducible, and cheap to draw at any distance.

## How it works

**Generation** (stages `Terrain`, `Hydrology`, `Climate`):

1. A normalised height field (`terrainGrid`² samples, `terrainHeight` scale) from fBm simplex noise
   (`octaves`, `noiseScale`, optional `warpStrength` domain warp, `heightExponent` contrast), optionally
   shaped by spline relief (`Spline1D` — a continentalness curve: deep ocean / coast / plains /
   mountains) and a carved lake basin (`waterLevel`, `lakeCarve`, `lakeRadius`).
2. **Hydraulic erosion** (`erosionDroplets`) and **thermal erosion** (`thermalPasses`, `talus`),
   terracing, rivers and ponds, and a **flow map** that later drives reeds, pebbles, soil moisture.
3. **Climate**: temperature and humidity maps and Whittaker biomes; the **splatmap** (R grass / G rock /
   B sand / A snow) is the terrain's albedo texture.
4. Roads later bench-cut the heightmap (embankment and cut), and settlement pads level it.

**Drawing** (`scene::TerrainComponent`, G20; streamed chunks, G42): the heightmap becomes a `LodMesh`
with several grid resolutions; the renderer picks the level from the camera distance every frame
(`SceneView::lastLodLevel`). In streaming, every chunk has `terrainLods` grid levels (step 1, 2, 4, 8 …;
default 4), switched at multiples of the chunk size (`terrainLodSteps`, default 1 / 2 / 3.5), with normals and colours from the full-resolution heightmap so there are no lighting
seams, and **skirts** hide cracks between neighbours on different LOD levels. `heightAt(x, z)` places
objects on the surface (bilinear CPU sample). Edits: MCP `terrain_brush` (raise / lower / flatten / set) is
an undoable `TerrainBrushCommand`.

**Simulation coupling**: with `MeshEntry::simTint` the terrain material samples the live simulation field
atlas for drought colours and burn scars.

## Usage

```cpp
procedural::WorldGenParams p;                 // Landscape mode
p.seed = 5;  p.worldSize = 200.f;  p.terrainGrid = 129;  p.terrainHeight = 18.f;
p.waterLevel = 0.3f;  p.erosionDroplets = 6000;
procedural::GeneratedWorld w = procedural::generateWorld(p);
```

## Example

[G20 terrain + LOD](../en/tutorials/g20_terrain_lod.md) · [G24 noise](../en/tutorials/g24_procedural_noise.md) ·
`fuhglgraphics_terrain_screenshot` · `fuhglgraphics_worldgen_screenshot --mode landscape`.

## Performance considerations

Erosion droplets dominate generation time (4000 by default). Draw cost is bounded by LOD and, in
streaming, by the load radius.

## Limitations

A 2.5D heightmap: no overhangs or caves in the world pipeline (use [marching cubes](../en/tutorials/g25_marching_cubes.md)
for local cave meshes). No terrain virtualisation beyond chunk streaming.

## Related systems

[World generation](world-generation.md) · [Roads](roads.md) · [Streaming](streaming.md) · [Simulation](../concepts/simulation.md)

## Source / Implementation

`include/fuhglgraphics/procedural/worldgen.hpp`, `src/procedural/worldgen.cpp`, `scene/component.hpp`
(`TerrainComponent`), `world/streaming.hpp`, `command/terrain_commands.hpp`.
