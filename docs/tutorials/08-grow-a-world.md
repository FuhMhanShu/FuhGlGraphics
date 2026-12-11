# 8 — Grow a world

**Goal:** grow a small world from one seed. A village has grown around its
well. Outside the village stands a ruin that the forest is taking back. Under
the ruin a cave opens, with a stream, a waterfall, crystals and glowing fungi.
The cave is full of bats, spiders, olms and blind fish. Every piece is
generated, nothing is modeled by hand, and the same seed always gives the same
world. This step needs **no GL context**: all of it is CPU work. The images
come from the preview program at the end.

![The grown world: village, ruin, cave, cave dwellers](../images/pa3_hero.png)

## What you need to know

The PA-3 generators share four ideas:

1. **Grown, not built.** Nothing is placed on a grid.
   - The village starts at its square, and its roads find their own way over
     the terrain.
   - Houses settle in order of their age.
   - Ivy walks over walls step by step.
   - Water runs downhill through the cave.

   The shapes come from the process.
2. **Passes stack.** Each generator is a pass over the result of another:
   - the ruin is a [dungeon level](../world/dungeon-levels.md) plus decay;
   - [weathering](../world/weathering.md) and [overgrowth](../world/overgrowth.md)
     run on top of anything;
   - the fauna is placed by reading the cave.

   You can use every pass on your own meshes too.
3. **Joints first.** The [cave fauna](../world/cave-fauna.md) is built like the
   characters: joints set the proportions, the anatomy SDF puts bones, muscles
   and skin on them, and color comes last.
4. **Seeds and hashes.** Every output has a `contentHash`. Equal parameters
   give equal hashes on every machine, so tests and caches can rely on them.

Background pages: [weathering](../world/weathering.md),
[overgrowth](../world/overgrowth.md), [ruins](../world/ruins.md),
[cave levels](../world/cave-levels.md), [cave fauna](../world/cave-fauna.md),
[villages](../world/villages.md).

## Step 1 — A village grows around its well

```cpp
pg::VillageParams vp;
vp.seed = 7;
vp.era = pg::Era::Medieval;   // Antique and Modern work the same way
vp.age = .6f;                 // the founding houses are old and mossy
pg::Village village;
pg::generateVillage(vp, village, &error);
```

`generateVillage()` does the following:

1. It levels a founding square and sets a well in its middle.
2. It sends 3–5 roads out over the meadow. Each road walks in 2 m steps,
   prefers the gentlest slope and wanders a little.
3. Lanes branch off the main roads.
4. It offers plots on both sides of every road and around the square.
5. It accepts the plots oldest first: the square, then by distance along the
   road. A plot is taken only if its house (from the existing
   `HouseGenerator`, with the era rules) fits between the roads and the
   neighbors with its door toward the road.
6. Each house gets a leveled pad.
7. The outskirts get paddocks, trees and grass. The square gets braziers and
   benches, and the doors get barrels and sacks.

![The village from above](../images/pa3_village.png)

![Walking in along the main road](../images/pa3_village_street.png)

The order is the age: `village.houses.front()` is the founding house
(`age = 1`) and the last one is the newest (`age = 0`). Age drives the next
two passes. The old houses are weathered harder, and only they get ivy. Read
a picture of the village from the outside in and you see it grow.

## Step 2 — Time leaves marks: weathering

Weathering is a pass of its own. Here it runs on a single prop:

```cpp
pg::MedievalPropData barrel;
pg::generateMedievalProp(mp, barrel);
pg::WeatheringParams wp;
wp.age = 1;          // centuries
wp.refine = .06f;    // split big faces so the patterns show
pg::weatherProp(barrel, wp);
```

![Clean (back) and weathered (front)](../images/pa3_weathering.png)

The pass reads the shape:

- convex edges wear;
- crevices and the foot of a wall collect grime;
- faces that point up grow moss;
- steep faces get damp streaks;
- iron rusts;
- wood turns silver;
- whatever stands above a flame turns black with soot.

Only the vertex colors change, so LODs and colliders stay valid. The village
ran exactly this pass on every house, with each house's own age.

## Step 3 — The forest takes a ruin back

```cpp
pg::RuinLevelParams rp;
rp.level.seed = 7;
rp.level.roomCount = 6;
rp.decay = .6f;        // walls break down along their courses, props disappear
rp.overgrowth = .7f;   // ivy, roots, vines, grass
pg::RuinLevel ruin;
pg::generateRuinLevel(rp, ruin, &error);
```

The ruin starts as a furnished dungeon level and then goes through these
steps:

1. The walls break down to ragged, stepped crowns.
2. Fallen blocks pile up at the wall feet.
3. Trees grow in the largest rooms and lift the floor.
4. Doors and furniture go missing.
5. Grass and soil fill the corners.
6. The overgrowth pass walks ivy up the walls, roots from the trees and vines
   over the edges.
7. Weathering ages the stone.

`season = 1` turns the same ruin to autumn.

![The overgrown ruin](../images/pa3_ruin.png)

![The same ruin in autumn](../images/pa3_ruin_autumn.png)

## Step 4 — Underground: a cave with a stream

```cpp
pg::CaveLevelParams cp;
cp.seed = 21;
cp.river = true;       // spring, waterfall, channel, cascades, end pool
cp.crystals = .45f;    // share of crystal grottos
cp.mushrooms = .6f;    // share of chambers with glowing fungi
pg::CaveLevel cave;
pg::generateCaveLevel(cp, cave, &error);
```

The cave is one signed distance field. The stream is carved into it as a
channel:

1. It starts at a spring high on a chamber wall.
2. It falls as a waterfall into a plunge pool.
3. It runs downhill through the tunnels and falls in cascades where they drop.
4. It ends in a pool.

The water surfaces have foam where the water falls. The `flow` mesh carries a
downstream `v` coordinate, so a shader can scroll it. Crystal grottos and
fungal chambers bring their own colored light. Drips and fog banks are data
for your particle and fog systems.

![The cave from above](../images/pa3_cave_river.png)

## Step 5 — Who lives here: cave fauna

```cpp
pg::CaveFaunaParams fp;
fp.density = 1;
fp.scale = 2.5f;                       // larger than life, for readability
std::vector<pg::CaveCreaturePlacement> fauna;
pg::populateCave(cave, fp, fauna, &error);
for (const auto& f : fauna) {
    pg::CaveCreature c;
    pg::generatePlacedCreature(f, 72, c);  // draw c.mesh at translate(f.position) * rotate(f.yaw, {0, 1, 0})
}
```

`populateCave()` reads the cave to decide where each animal goes:

- **bats** hang under ceilings, or fly where the level is cut open;
- **spiders** sit on dry floor near the walls;
- **olms** lie in the pools;
- **blind fish** face upstream in the stream.

Every animal is built joints first: a rig with every proportion, then bones,
muscles and skin from the layered anatomy SDF, then color. Bat wings are skin
membranes spanned between the finger joints.

![Bat, spider, olm and cave fish](../images/pa3_fauna.png)

![Close-ups](../images/pa3_fauna_closeups.png)

![A fungal grotto with its inhabitants](../images/pa3_cave.png)

## The whole program

```cpp
#include <fuhglgraphics/procedural/cave_fauna.hpp>
#include <fuhglgraphics/procedural/cave_level.hpp>
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/ruin_level.hpp>
#include <fuhglgraphics/procedural/village.hpp>
#include <fuhglgraphics/procedural/weathering.hpp>
#include <chrono>
#include <cstdio>
namespace pg = fuhglgraphics::procedural;

static double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

int main() {
    const unsigned seed = 7;
    std::string error;

    // 1. The village: square, well, roads, houses by age.
    auto t0 = std::chrono::steady_clock::now();
    pg::VillageParams vp;
    vp.seed = seed;
    vp.era = pg::Era::Medieval;
    vp.age = .6f;                                   // the founding houses are old
    pg::Village village;
    if (!pg::generateVillage(vp, village, &error)) { std::printf("village: %s\n", error.c_str()); return 1; }
    std::printf("1 village: %zu roads, %zu houses (oldest age %.2f), %zu props, %zu ivy leaves  [%.0f ms]\n",
                village.roads.size(), village.houses.size(), village.houses.front().age, village.props.size(),
                village.ivy.leafCount, msSince(t0));

    // 2. Weathering on its own: an old barrel.
    t0 = std::chrono::steady_clock::now();
    pg::MedievalPropParams mp;
    mp.kind = pg::MedievalPropKind::Barrel;
    mp.seed = seed;
    pg::MedievalPropData barrel;
    pg::generateMedievalProp(mp, barrel);
    pg::WeatheringParams wp;
    wp.seed = seed;
    wp.age = 1;
    wp.refine = .06f;
    pg::WeatheringStats stats;
    pg::weatherProp(barrel, wp, {}, &stats);
    std::printf("2 weathering: %zu vertices, %zu worn, %zu grimy, %zu mossy, %zu damp, %zu rusty  [%.0f ms]\n",
                stats.vertices, stats.worn, stats.grimy, stats.mossy, stats.damp, stats.rusty, msSince(t0));

    // 3. The ruin outside the village: a dungeon level left to time.
    t0 = std::chrono::steady_clock::now();
    pg::RuinLevelParams rp;
    rp.level.seed = seed;
    rp.level.roomCount = 6;
    rp.decay = .6f;
    rp.overgrowth = .7f;
    pg::RuinLevel ruin;
    if (!pg::generateRuinLevel(rp, ruin, &error)) { std::printf("ruin: %s\n", error.c_str()); return 1; }
    std::printf("3 ruin: walls %.1f..%.1f m, %zu trees, %zu props left, %zu plant strands  [%.0f ms]\n",
                ruin.minWallHeight, ruin.maxWallHeight, ruin.trees.size(), ruin.level.props.size(),
                ruin.plants.strands.size(), msSince(t0));

    // 4. The cave under the ruin: stream, waterfall, crystals, glowing fungi.
    t0 = std::chrono::steady_clock::now();
    pg::CaveLevelParams cp;
    cp.seed = 21;
    cp.river = true;
    cp.crystals = .45f;
    cp.mushrooms = .6f;
    cp.chamberCount = 7;
    pg::CaveLevel cave;
    if (!pg::generateCaveLevel(cp, cave, &error)) { std::printf("cave: %s\n", error.c_str()); return 1; }
    const auto& stream = cave.streams.front();
    std::printf("4 cave: %zu chambers, stream through %zu chambers with a %.1f m waterfall, %zu crystal and %zu fungal "
                "chambers, %zu drips, %zu fog banks  [%.0f ms]\n",
                cave.chambers.size(), stream.chambers.size(), stream.fallHeight, cave.crystalChambers.size(),
                cave.fungalChambers.size(), cave.drips.size(), cave.fog.size(), msSince(t0));

    // 5. Its inhabitants: placed by the cave, built joints-first.
    t0 = std::chrono::steady_clock::now();
    pg::CaveFaunaParams fp;
    fp.seed = 21;
    fp.density = 1;
    fp.scale = 2.5f;
    std::vector<pg::CaveCreaturePlacement> fauna;
    pg::populateCave(cave, fp, fauna, &error);
    int count[pg::kCaveCreatureKindCount] = {};
    std::size_t triangles = 0;
    for (const auto& f : fauna) {
        ++count[static_cast<int>(f.kind)];
        pg::CaveCreature c;
        pg::generatePlacedCreature(f, 72, c);
        triangles += c.mesh.indices.size() / 3;
    }
    std::printf("5 fauna: %d bats, %d spiders, %d olms, %d cave fish, %zu triangles  [%.0f ms]\n", count[0], count[1],
                count[2], count[3], triangles, msSince(t0));

    // Everything is reproducible: same seed, same world.
    pg::Village again;
    pg::generateVillage(vp, again);
    std::printf("reproducible: %s\n", again.contentHash == village.contentHash ? "yes" : "NO");
}
```

Link with `FuhGlGraphics::fuhglgraphics` and build with `-ffp-contract=off`
(the library's CMake target sets it).

## Result

This is the output of the program. Timings vary per machine.

```
1 village: 7 roads, 12 houses (oldest age 1.00), 20 props, 2260 ivy leaves  [1162 ms]
2 weathering: 60326 vertices, 12279 worn, 28094 grimy, 8830 mossy, 30193 damp, 15000 rusty  [24 ms]
3 ruin: walls 0.4..3.6 m, 2 trees, 83 props left, 832 plant strands  [1332 ms]
4 cave: 7 chambers, stream through 4 chambers with a 2.5 m waterfall, 3 crystal and 1 fungal chambers, 18 drips, 15 fog banks  [958 ms]
5 fauna: 7 bats, 9 spiders, 4 olms, 12 cave fish, 114448 triangles  [939 ms]
reproducible: yes
```

Some notes on the numbers:

- **Village:** it asked for 14 houses and got 12. The roads ran out of room
  inside the radius. That is the growth rule at work, not an error.
- **Barrel:** its iron hoops rust while the oak staves turn grey. One call
  applies the rules for each material slot.
- **Ruin:** the wall crowns range from 0.4 m to the full 3.6 m wall height.
  Some wall pieces stood the centuries intact, others are stumps.

## See it

The preview programs render every image of this page (with a GL context, or
headless with `xvfb-run`):

```bash
grown=build/examples/fuhglgraphics_grown_world_screenshot
$grown --scene village --out village.png                  # overview
$grown --scene village --view street --out street.png     # eye level on the main road
$grown --scene weathering --out weathering.png
$grown --scene ruin --season 1 --out autumn.png
$grown --scene cave --out cave.png                        # perspective: stream, fungi, fauna
$grown --scene fauna --creature bat --out bat.png         # bat, spider, olm, cave_fish
build/examples/fuhglgraphics_cave_level_screenshot --seed 21 --river --crystals .45 --mushrooms .6 --out cave_top.png
```

Common options are `--seed N`, `--era medieval|antique|modern`, `--decay D`
(ruin decay and village age) and `--season S`. Without `--out`, the program
only renders and checks the depth buffer; CI does this.

## Make it yours

| Try | What changes |
| --- | --- |
| `vp.era = pg::Era::Antique` | Roman paving slabs, whitewashed houses with clay tiles, tripod braziers, amphorae at the doors. |
| `vp.era = pg::Era::Modern` | Asphalt roads with center dashes, modern houses, work lights, wheelie bins. |
| `vp.age = 1`, `vp.season = 1` | An old village in autumn: heavy moss and ivy, brown grass, red leaves. |
| `vp.hilliness = 1`, `vp.radius = 60`, `vp.houses = 30` | A larger village on hills. Its roads wind along the slopes. |
| `rp.decay = 1`, `rp.trees = 1` | Only stumps of walls remain, and there is a tree in almost every room. |
| `cp.cutawayHeight = 0` | A closed ceiling. Bats now roost in colonies instead of flying. |
| `fp.bats = 2`, `fp.fish = 0` | A bat cave without fish. |
| Run `weatherMesh()` and `growOvergrowth()` on your own meshes | Any wall, statue or ship ages and gets overgrown. |

## Where next

- The reference pages:
  [weathering](../world/weathering.md),
  [overgrowth](../world/overgrowth.md),
  [ruins](../world/ruins.md),
  [cave levels](../world/cave-levels.md),
  [cave fauna](../world/cave-fauna.md) and
  [villages](../world/villages.md).
- [Generate a world](04-generate-a-world.md) builds the large-scale world:
  terrain, cities and road networks.
- [Creatures](../world/creatures.md) and
  [characters](../world/characters.md) explain the joints-first anatomy
  pipeline that the fauna uses.
- In German: [Eine Welt wachsen lassen](../de/tutorials/pa3_gewachsene_welt.md).
