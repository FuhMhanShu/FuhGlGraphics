# Overgrowth: ivy, roots and vines (PA-3b)

`fuhglgraphics/procedural/overgrowth.hpp` grows plants on existing geometry.
The plants grow from the host's own surface, so they work on any mesh: dungeon
walls, ruins, houses, cave rock or props.

- **Ivy** climbs steep faces from their foot. It follows the surface around
  inside and outside corners, crosses wall tops and climbs down the other side.
  It branches into side shoots and carries lobed leaves.
- **Roots** crawl down from top edges, or from start points you give (such as
  the base of a tree). They thicken toward the start and spread over the floor.
- **Vines** hang straight down from overhangs and top edges.

![Ivy, roots and vines on a dungeon level](../images/pa3_overgrowth.png)

## How a strand grows

Each strand is a walker that moves in steps of `stepLength` (6 cm by default)
over the host triangles. Every step does the following:

1. It picks a direction in the tangent plane. The direction mixes the previous
   heading, a bias (ivy: up, roots: down then outward, vines: down) and smooth
   3D-noise wander.
2. It casts a short ray ahead. If the ray hits a face (an inside corner), the
   walker turns onto that face.
3. It snaps the candidate point to the closest host triangle. A uniform grid
   over all host triangles (`TriangleGrid`) makes the closest-point query and
   the ray cast fast.
4. If the closest surface is far away, the walker is at a convex edge. It wraps
   around the edge instead of flying off.
5. When ivy reaches a wall top, it switches from climbing to descending, so it
   drapes over the wall.

Branches start at random points along a strand (`ivyBranching` per meter) and
follow the same rules. Leaves sit along the ivy stems with a little jitter in
size and angle. Each leaf is a lobed 10-point outline and both faces are
emitted. The leaf color mixes from green (`season = 0`) to red and brown
(`season = 1`).

## API

```cpp
#include <fuhglgraphics/procedural/overgrowth.hpp>
namespace pg = fuhglgraphics::procedural;

pg::OvergrowthParams op;
op.seed = 3;
op.ivyStrands = 40;         // auto-seeded at the foot of steep faces
op.ivyLength = 5.f;         // meters per main strand
op.rootStrands = 8;         // auto-seeded on top edges
op.hangingVines = 12;
op.season = .2f;            // early autumn tint
op.rootSeeds = {treeBase};  // optional explicit start points (snapped to the surface)

pg::OvergrowthMesh plants;
std::string error;
if (pg::growOvergrowth({&level.walls, &level.floors, &level.trim}, op, plants, &error)) {
    // plants.stems, plants.leaves, plants.roots: world space, vertex colored
    // plants.strands: center lines (for wind animation or collision)
}
```

| Parameter | Range | Meaning |
| --- | --- | --- |
| `ivyStrands`, `rootStrands`, `hangingVines` | 0..400 / 0..200 / 0..400 | How many strands of each kind. |
| `ivyLength`, `rootLength`, `vineLength` | m | Maximum length of a main strand. |
| `ivyBranching` | 0..1 | Side shoots per meter. |
| `leafDensity`, `leafSize` | 0..1, .03..4 m | Leaf count and leaf size. |
| `rootThickness` | .01..4 m | Root radius at the start. |
| `season` | 0..1 | 0 = summer green, 1 = autumn red. |
| `stepLength` | .02..3 m | Growth step: smaller means more detail and more work. |
| `ivySeeds`, `rootSeeds`, `vineSeeds` | world points | Explicit start points. When a list is given, auto-seeding of that kind is skipped. |
| `regionMin`, `regionMax` | world box | Auto-seeds only inside the box. The box is ignored when min > max. |

`growOvergrowth()` returns `false` for invalid parameters or hosts without
triangles. The output is deterministic and carries a `contentHash`.

## In the grown world

- [Ruins](ruins.md): roots start at the tree bases and on wall tops, ivy climbs
  the broken walls, and vines hang from the wall crowns.
- [Villages](villages.md): ivy climbs the side and back walls of the oldest
  houses. The fronts stay clear, so doors stay free.

## Tests

`fuhglgraphics_test_grown_world` checks the following:

- the meshes are valid;
- strands stay on the host surface (wall or floor);
- ivy climbs above 1.5 m;
- vines hang down;
- roots and vines exist;
- leaves are double-sided;
- the result is deterministic and seed-dependent;
- invalid parameters and empty hosts are rejected.
