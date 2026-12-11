# Overgrown ruins (PA-3c)

`fuhglgraphics/procedural/ruin_level.hpp` takes a furnished period dungeon
level ([PA-1b](dungeon-levels.md)) and leaves it to time:

- walls break down;
- floors sink and heave;
- trees grow in the rooms;
- grass and soil fill the corners;
- ivy, roots and vines take over;
- the stone is weathered.

The result is a roofless ruin in a meadow, meant for daylight. Everything is
CPU-only and deterministic.

![Overgrown medieval ruin](../images/pa3_ruin.png)

![The same ruin in autumn](../images/pa3_ruin_autumn.png)

*Seed 7 with `season = 0` and with `season = 1` (leaves, ivy and grass change
color; the layout stays the same).*

## The pipeline

The order matters: each step works on the result of the previous one.

1. **Base level**: `generateDungeonLevel(params.level)` builds the intact level.
   Ceilings are ignored.
2. **Broken walls**: walls and trim are refined, then every vertex above a
   per-wall break height is clamped down to it. Break heights come from noise
   and are quantized to the masonry courses, so walls break along their joints
   in ragged, stepped crowns. Fresh break faces get a lighter stone color.
   Triangles that collapse to zero area are dropped. `decay = 0` skips this
   step completely.
3. **Rubble**: fallen blocks lie at the foot of broken walls (boxes with random
   tilt, slightly darker than the wall).
4. **Trees**: trees from the [vegetation generator](vegetation.md) grow in the
   largest rooms (`trees` sets the share of rooms; the exit room stays free).
   The floor heaves around each trunk and opens under it.
5. **Decay of the furnishing**: doors and props disappear with a probability
   that grows with `decay`. Everything near a trunk is gone. A table top goes
   when its table goes. Door and support indices are remapped, and lights of
   lost props are removed.
6. **Meadow**: a terrain grid around the ruin, `terrainMargin` meters wide,
   with an opening where rooms and corridors are. The meadow meets the walls
   without a gap.
7. **Soil and grass**: soil patches and grass tufts in the rooms (denser in
   corners), plus grass on the meadow that gets denser toward the walls.
8. **Overgrowth**: [ivy, roots and vines](overgrowth.md). Roots start at the
   tree bases and on the wall tops.
9. **Weathering**: last, the [weathering pass](weathering.md) ages the stone
   (grime at the feet, damp streaks, moss on the crowns).

## API

```cpp
#include <fuhglgraphics/procedural/ruin_level.hpp>
namespace pg = fuhglgraphics::procedural;

pg::RuinLevelParams rp;
rp.level.seed = 7;
rp.level.era = pg::Era::Medieval;   // also Antique and Modern (a ruined office block)
rp.level.roomCount = 6;
rp.decay = .6f;                     // 0..1 collapse, missing props, rubble
rp.overgrowth = .7f;                // 0..1 ivy, roots, vines, grass
rp.trees = .5f;                     // 0..1 share of rooms with a tree
rp.weathering = .8f;                // 0..1 age of the stone
rp.season = 0;                      // 0 summer .. 1 autumn
rp.terrainMargin = 8;               // 0 = no meadow, else 2..40 m

pg::RuinLevel ruin;
std::string error;
if (pg::generateRuinLevel(rp, ruin, &error)) {
    // ruin.level.floors / walls / trim: broken architecture (world space)
    // ruin.rubble, ruin.ground, ruin.terrain, ruin.treeBark, ruin.treeLeaves
    // ruin.plants.stems / leaves / roots
    // ruin.level.props: the surviving props -> pg::generatePlacedProp()
    // ruin.minWallHeight, ruin.maxWallHeight: what is left of the walls
}
```

All meshes are world-space, indexed and vertex-colored.
`ruin.level.sockets` (entrance, exit, room centers, spawn points) stay valid:
sockets do not move, only walls and props decay.

## Tests

`fuhglgraphics_test_grown_world` checks the following:

- every mesh is valid;
- the remaining walls are lower than the intact walls (no wall is taller than
  the original, and none falls below 0.3 m);
- rubble, meadow, leaves and trees exist;
- fewer props survive than the intact level had, with valid support and door
  indices and no props near a trunk;
- the result is deterministic.

With `decay`, `overgrowth`, `trees` and `terrainMargin` at 0, the walls stay at
full height, all props survive, and no strands, trees or terrain are made.
Invalid parameters are rejected.
