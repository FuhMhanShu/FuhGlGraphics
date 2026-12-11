# Grown villages (PA-3f)

`fuhglgraphics/procedural/village.hpp` grows a village the way real villages
grew. It is not a grid plan:

1. It starts with a founding square and a well.
2. A few main roads wind out of the square over the rolling meadow.
3. Lanes branch off the main roads.
4. Houses settle along the roads in the order of their age: the oldest at the
   square, the newest at the edge.

The terrain is leveled under houses, roads and the square. Old houses are
weathered and carry ivy. The outskirts get paddock fences, trees and grass.
The square and the doors get period props and lights. CPU-only and
deterministic.

![A grown medieval village](../images/pa3_village.png)

![Eye level on the main road](../images/pa3_village_street.png)

![Medieval, antique and modern](../images/pa3_village_eras.png)

*The same seed in the three eras: dirt roads with wheel ruts, Roman paving
slabs, or asphalt with center dashes; the houses follow the era rules of the
house generator.*

## How it grows

1. **Terrain.** Two octaves of noise (`hilliness`) form a gentle meadow. The
   square sits at the natural height of its center.
2. **Roads.** There are 3–5 main roads (more in larger villages), evenly spread
   around the square with some jitter. Each road walks out in 2 m steps. At
   every step it tests five headings and prefers the one with the smallest
   climb, then adds a smooth noise wander. Roads therefore follow the terrain
   and curve naturally. Lanes branch off about three of four main roads at 30–55 % of
   their length. The height along each road is the smoothed natural terrain,
   so a road does not follow every bump, and it meets the square level.
3. **House candidates.** A ring of plots faces the square, and plots on both
   sides of every road face the road. Each candidate gets an order: the
   square first, then the distance along the roads (lanes count as farther),
   plus some noise.
4. **Houses, oldest first.** For each candidate in order:
   - `HouseGenerator` builds a Village-style house for the era, with
     varying wealth (`randomParams` with a `BuildingContext`).
   - The house is turned so that its door (+z) faces the road.
   - It is pushed back until its front yard clears the road.
   - It is accepted only when its oriented footprint, including annex and
     garden fence, stays clear of the roads, the square and every earlier
     house.

   The rank becomes the house's `age`: 1 for the founding house, 0 for the
   newest.
5. **Leveling.** Every house gets a pad at the highest natural point under its
   footprint, so no wall is buried. The pad blends into the meadow over 3.5 m.
   The roads and the square level the terrain around them.
6. **Paddocks.** Rectangular fields with post-and-rail fences and a gate sit
   on the outskirts. Posts lean a little and follow the terrain. The wood
   silvers with `age`.
7. **Meshes.** The terrain grid gets grass color with dry patches, trampled
   verges along the roads, packed earth around the square and soil around the
   houses. The roads are ribbons in the era's surface. The square is paved in
   rings of setts or slabs. The well has a stone ring, dark water, posts, a
   crossbeam, a gable roof and a bucket.
8. **Props and lights.** The square gets era lights (braziers or work lights)
   and furniture (benches, tables, stools). The doors get containers (barrels,
   crates, sacks, amphorae, wheelie bins...). Lights come from the props'
   light hints.
9. **Trees and grass.** Trees from the [vegetation generator](vegetation.md)
   stand on the outskirts and between the gardens, never on roads, plots,
   paddocks or props. Grass tufts grow in clumps on the free meadow.
10. **Age.** Every house is [weathered](weathering.md) by `house.age * age`:
    walls by their facade material, timber and frames as wood, roofs with
    moss. On houses older than about half the village, [ivy](overgrowth.md)
    climbs the side and back walls.

## Painted houses

`HouseGenerator` writes a light tint that an app multiplies with facade and
roof texture sets. With `paintHouses = true` (the default) the village
multiplies base colors into the vertex colors instead, so it renders without
textures:

- facades: brick red, stone grey, timber brown, adobe or pastel plaster;
- roofs: clay tiles, slate, shingles or thatch, with tile rows from the
  metric UVs;
- dark timber and frames, wooden doors and dark glass.

Set `paintHouses = false` when your app binds the facade and roof texture sets.

## API

```cpp
#include <fuhglgraphics/procedural/village.hpp>
namespace pg = fuhglgraphics::procedural;

pg::VillageParams vp;
vp.seed = 7;
vp.era = pg::Era::Medieval;   // Antique, Modern
vp.houses = 14;               // 3..48 (fewer if the roads run out of room)
vp.radius = 34;               // 16..90 m built area
vp.terrainMargin = 22;        // 0 = no terrain, else 6..80 m of meadow
vp.hilliness = .4f;
vp.wealth = .5f;
vp.age = .6f;                 // how old the founding houses look
vp.trees = .5f;
vp.fences = .6f;
vp.props = 1;
vp.season = 0;                // 0 summer .. 1 autumn
vp.interiors = false;         // true: real floorplans (much heavier)

pg::Village village;
std::string error;
if (pg::generateVillage(vp, village, &error)) {
    for (const auto& h : village.houses) {
        const auto model = pg::villageHouseTransform(h);   // translate * rotate about +Y
        // draw h.mesh.walls / details / roof / doors / glass with `model`
    }
    // world space: village.terrain, roadSurface, square, well, fences, ground,
    //              treeBark, treeLeaves, ivy.stems, ivy.leaves
    // village.props -> pg::generatePlacedProp(); village.lights
    // village.roads[i].path: center lines (navigation, carts, NPC routes)
    // village.sockets: "square", "well", "house/<i>/door", "road/<i>/end"
}
```

### Using the output

- **Navigation:** the road center lines and the door sockets form a ready
  graph. Connect each door to the nearest road point, and each road to the
  square.
- **Era switch:** the same seed in another era keeps the course of the roads.
  The houses, the road surfaces and the props change.
- **Streaming:** `village.bounds` covers everything, including the houses in
  world space.

## Performance

The default village (14 houses, radius 34, 22 m margin) takes about 1 s and
about 2.5 M triangles. The triangles come mostly from trees and leaves; house
meshes take about 70 ms. Set `trees` lower or reuse instances for large maps.

## Tests

`fuhglgraphics_test_grown_world` checks the following:

- roads start at the square and follow the terrain without jumps;
- houses are ordered by age;
- houses lie outside the square and inside the radius;
- no house overlaps a road or another house;
- every door faces its road;
- there is one door socket per house;
- old houses carry ivy;
- the result is deterministic and seed-dependent;
- all three eras work;
- without terrain, trees and age the village has no grass, trees or ivy;
- invalid parameters are rejected.
