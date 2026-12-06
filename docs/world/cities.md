# Cities

A pipeline city: terrain and zones → road graph → blocks and lots → buildings. Pure CPU, no GL,
deterministic per seed. *(History: G31 city mode, G38 roads.)*

![Generated city](../images/g31_worldgen_city.png)

## Why does it exist?

A city is more than scattered houses. Streets, blocks and lots give it structure, and zones (dense
centre, wealthy or poor quarters) decide which building goes where.

## How it works

`procedural::generateCityWorld(CityGenParams)` runs four stages and returns a `CityWorld`:

1. **Terrain and zones** — an fBm height field with a flattened city plateau (`cityRadius`) and a lake
   below `waterLevel`; two extra noise layers give `density` (high near the centre → highrises) and
   `wealth`.
2. **Road network** — a warped street grid (`roadGrid` intersections per axis) stored as a planar
   graph (`RoadGraph`: nodes = intersections, edges = street segments). Nodes and edges under water or
   outside the plateau are dropped. The meshes (`roadMesh`, `sidewalkMesh`) use the chosen
   `RoadSurface` (asphalt, cobble, …), edge jitter (`roadIrregularity`) and potholes (`roadDamage`).
3. **Blocks and lots** — each surviving grid cell is a block polygon; blocks are split recursively by
   oriented bounding box (half-plane cut along the longest axis) until lots are smaller than
   `lotMaxSize`; lots smaller than `lotMinSize` are merged away. Lots touching the block boundary
   have road access; interior lots become parks.
4. **Buildings** — one house per accessible lot from the [house generator](buildings.md); the style
   follows the density zone (village / town / highrise). Lots are ear-clip triangulated into ground
   slabs (`lotMesh`).

In the full world pipeline ([World generation](world-generation.md)) the city *mode* of
`generateWorld()` and the settlement stage use the same ideas with an organic A* road network
([Roads](roads.md)) instead of this regular grid; era rules ([Eras](eras.md)) add landmarks and
walls.

## Usage

```cpp
procedural::CityGenParams p;
p.seed = 7;  p.worldSize = 240.f;  p.roadGrid = 9;
p.roadSurface = procedural::RoadSurface::Asphalt;
procedural::CityWorld city = procedural::generateCityWorld(p);
// city.roads, city.lots, city.houses (PlacedMesh per lot), city.heightAt(x, z)
```

## Example

[G31 tutorial](../en/tutorials/g31_worldgen.md) · `fuhglgraphics_worldgen_screenshot --mode city`
([street view](../images/g31_worldgen_city_street.png), [cobble city](../images/g31_cobble_city.png)).

## Performance considerations

Generation is CPU-only. The cost is dominated by the houses (one full house generation per lot);
`lotMaxSize` therefore controls generation time and mesh count directly.

## Limitations

The grid city has no hierarchy of streets (no avenues versus alleys) and no vehicles or pedestrians
(ambient life exists as a separate zone system, [Ambient life](ambient-life.md)). Parks are flat
slabs; there is no landscaping.

## Related systems

[Buildings](buildings.md) · [Roads](roads.md) · [Eras](eras.md) · [Streaming](streaming.md)

## Source / Implementation

`include/fuhglgraphics/procedural/citygen.hpp`, `src/procedural/citygen.cpp`; tests
`test_procedural_citygen`.
