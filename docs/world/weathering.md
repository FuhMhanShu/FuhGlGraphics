# Weathering (PA-3a)

`fuhglgraphics/procedural/weathering.hpp` ages any vertex-colored mesh in a
separate pass. It is the first stage of the "grown world" (PA-3): the same pass
weathers props, ruin walls, village houses and anything else you hand it. The
pass is CPU-only and deterministic. It needs no GL context and no engine, ECS
or editor types.

![Clean back row, weathered front row](../images/pa3_weathering.png)

*Back row: the medieval props as generated. Front row: the same props after
`weatherProp()` with `age = 1`, `refine = .06` and soot sources at the flames.*

## What it does

| Effect | Where it appears | Parameter |
| --- | --- | --- |
| Edge wear | Convex edges are chipped, rubbed bare or rounded. Wood edges turn lighter, metal edges turn bright. | `edgeWear` |
| Grime | Dirt collects in crevices (concave curvature), at the foot of walls (close to `groundY`) and on undersides. | `grime` |
| Moss and lichen | Green on sheltered faces that point up and on damp lower parts, broken up by noise. | `moss`, `mossTint` |
| Damp streaks | Dark vertical runs down steep faces, starting under ledges. | `damp` |
| Rust | Orange-brown patches and runs on `Metal` surfaces only. | `rust` |
| Silvering | Old wood bleaches toward silver-grey. | `age` |
| Soot | Surfaces above a `SootSource` (flame, torch, brazier) turn black, fading with height and distance. | `soot` |

`age` scales everything: `age = 0` changes nothing and `age = 1` is a ruin
that has stood for centuries.

### Rules per surface

`WeatherSurface` selects the rule set: `Generic`, `Stone`, `Wood`, `Metal` or
`Plaster`. `weatherSurfaceOf(PropMaterial)` maps prop materials to a rule set,
for example Iron, Steel and Bronze become `Metal`, and Marble and Terracotta
become `Stone`. Plaster gets more damp and grime than stone. Wood silvers and
loses color on its edges. Only metal rusts.

### Curvature on welded surfaces

Props are often flat-shaded: every hard edge has split vertices with
different normals. The pass welds vertices that lie within 1 mm of each other
before it measures curvature. Edges and crevices are therefore found even on
meshes whose triangles do not share vertices.

### Topology and `refine`

By default only the vertex colors change. Positions, normals, UVs and indices
stay the same, so LODs, colliders and animation stay valid.

Vertex colors are only as fine as the mesh. A wall made of two large triangles
can only show one gradient. `refine` (in meters, at least `.02`) first splits
triangles until no edge is longer than that value. The shape stays the same;
new vertices on shared edges lie exactly on the old edge, so no cracks open.
Use `.05`–`.1` for props and `.25`–`.4` for house walls.

## API

```cpp
#include <fuhglgraphics/procedural/weathering.hpp>
namespace pg = fuhglgraphics::procedural;

pg::WeatheringParams wp;
wp.seed = 7;
wp.age = .8f;                 // 0..1
wp.moss = .7f;                // a damp climate
wp.groundY = 0;               // rising damp and splash dirt start here
wp.refine = .3f;              // split large faces so the patterns show
wp.soot.push_back({{2.f, 1.2f, 0.f}, 1.6f});   // a torch at (2, 1.2, 0)

// Any mesh: `toWorld` places it, so neighboring pieces age consistently.
pg::WeatheringStats stats;
pg::weatherMesh(wallMesh, wp, pg::WeatherSurface::Stone, wallToWorld, &stats);

// A whole prop: every part, LOD and material slot, with rules per slot.
// Flames, lamp glass and other emissive slots stay clean.
pg::weatherProp(barrel, wp, barrelPlacement);
```

`weatherMesh()` and `weatherProp()` return `false` and change nothing when a
parameter is out of range. `WeatheringStats` counts the vertices that each
effect reached; the tests use it.

Noise, ground height and soot are evaluated in **world space**. Two wall
pieces that touch therefore get continuous moss and streaks. The same prop
placed twice ages differently in each place.

`weatherProp()` updates the prop's `contentHash`, so caches see the change.

## In the grown world

- [Overgrown ruins](ruins.md) weather their stone as the last step, after
  decay and overgrowth.
- [Villages](villages.md) weather every house by its age: the founding houses
  at the square are mossy and stained, the newest houses at the edge are
  almost clean.
- The [tutorial](../tutorials/08-grow-a-world.md) shows the pass on its own.

## Tests

`fuhglgraphics_test_grown_world` checks the following:

- the surface names and the prop material mapping;
- only colors change: indices and positions stay the same;
- on a stone wall, edge wear, moss, soot, damp and grime all fire, and rust
  does not;
- soot is darker above the fire than beside it;
- the result is deterministic;
- `age = 0` changes nothing;
- metal rusts and grows no moss;
- `refine` adds triangles and keeps the mesh valid;
- invalid parameters change nothing;
- `weatherProp()` changes the content hash and keeps the brazier's emissive
  slots clean.
