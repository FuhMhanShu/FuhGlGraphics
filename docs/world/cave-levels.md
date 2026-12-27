# Grown cave levels (PA-1c)

`fuhglgraphics/procedural/cave_level.hpp` generates natural cave dungeons:
irregular chambers joined by winding tunnels, with floor height differences,
raised ledges, wet floors, puddles and pools, slick stones and dripstone
formations. The rock is one signed distance field meshed with marching
cubes, so chambers and tunnels flow into each other and look grown rather
than built. The API is CPU-only: no GL context, no engine, ECS, prefab or
editor types. It reuses the [period props](period-props.md) for lights and
furnishing, like the [dungeon levels](dungeon-levels.md).

![Medieval cave](../images/pa1c_medieval_level.png)

```cpp
#include <fuhglgraphics/procedural/cave_level.hpp>
namespace pg = fuhglgraphics::procedural;

pg::CaveLevelParams params;
params.seed = 11;
params.era = pg::Era::Medieval;
params.wetness = .8f;             // more puddles, darker and glossier floors

pg::CaveLevel cave;
std::string error;
if (pg::generateCaveLevel(params, cave, &error)) {
    // Upload cave.rock / floor / stones / formations / water;
    // cave.materials[i] gives metallic/roughness for mesh i (same order).
    for (const auto& placement : cave.props) {
        pg::PropAsset prop;
        pg::generatePlacedProp(placement, prop);
    }
}
```

## Layout

- **Chambers** are scattered around a random parent at about `spacing`
  apart, radius `minRadius..maxRadius`, with a noisy, stretched outline and a
  domed ceiling. Roles: entrance, exit (the deepest chamber by tunnel count),
  hall (large, with 1–3 fused rock pillars), pool (a deep water basin) and
  grotto.
- **Height differences**: every chamber floor steps up or down from its
  parent by up to `heightVariation` (quantized to 0.25 m). Tunnels ramp
  smoothly between the two floors (`CaveTunnel::grade` ≤ 0.45). With
  `terraceChance`, a chamber gets a raised ledge (0.8–1.6 m) with a ragged
  edge, facing away from the tunnel mouths.
- **Tunnels** are bent three-point paths, 2.6–3.6 m wide, plus `loops`
  extra tunnels between near chambers, so the graph has cycles.

## Surfaces

| Mesh | Material | Content |
|---|---|---|
| `rock` | rock (roughness 0.92) | walls, ceilings, outer shell, cut tops |
| `floor` | wet_floor (0.38) | upward cave surfaces |
| `stones` | slick_stone (0.16) | half-buried boulders, pebbles |
| `formations` | formation (0.45) | stalagmites (stalactites when closed) |
| `water` | water (0.04) | puddle and pool surfaces |

Vertex colors carry limestone strata, iron tint, crevice occlusion, damp
streaks, dark wet floors and moss/algae around the water. Hollows flatten the
floor noise so they hold water; the water level stays below the lowest rim
point.

![Pool chamber](../images/pa1c_pool_chamber.png)
![Antique hall](../images/pa1c_hall_chamber.png)

## Furnishing and outputs

With `furnish`, each chamber gets 1–2 period floor lights (medieval brazier
or lantern, antique tripod brazier or candelabrum, modern work light), plus
containers and tools on flat, dry floor with head room. `lights` holds the
point lights; the era changes only the props, not the rock
(`topologyHash` stays equal).

Sockets: `entrance`, `exit`, `chamber/<id>/center`, `chamber/<id>/spawn_<n>`
and `tunnel/<id>`. `contentHash` covers meshes and placements.

`cutawayHeight` (default 2.8 m) cuts the rock above the floor for a top-down
view; `0` keeps closed ceilings. `voxelSize` trades detail against time
(about 1.2 s and 200k triangles for 8 chambers at 0.3 m).

![Modern cave](../images/pa1c_modern_level.png)
![Antique cave](../images/pa1c_antique_level.png)

## Streams, waterfalls, crystals and fungi (PA-3d)

Generator version 2 adds optional features. With the defaults (`river = false`,
`crystals = 0`, `mushrooms = 0`), the caves are the same as in version 1,
apart from the drip and fog data.

![Cave with a stream, crystal grottos and glowing fungi](../images/pa3_cave_river.png)

**Underground stream (`river = true`)**

1. The generator picks a chain of chambers that runs downhill.
2. A **spring** breaks out of the rock wall of the first chamber, away from the
   outgoing tunnel. Its waterfall falls into a plunge pool.
3. A U-shaped channel is carved into the SDF (smooth union) along the chain. It
   runs through the tunnels with a lateral offset, so a walkway stays free, and
   meanders inside the chambers.
4. Where the tunnels drop, the channel falls in **cascades**.
5. At the end of the chain the stream fills an **end pool**.

The bed never rises downstream, and the water surface lies 0.24 m above the
bed. Pillars and puddles that would sit in the channel are removed. The floor
next to the stream is wet.

The water comes in two meshes:

- `flow` holds the stream ribbon and the double-sided waterfall sheet. `v`
  grows downstream, so a shader can scroll the texture. The ribbon carries
  foam on steep stretches and at the falls.
- `water` holds the plunge pool and the end pool. Foam rings sit at the impact
  point and where the stream enters the end pool.

`CaveLevel::streams` describes each stream: `path`, `width`, `chambers`,
`springTop`, `springFoot`, `mouth` and `fallHeight`. There are two new
sockets, `spring` and `river_mouth`.

**Crystal grottos (`crystals`, 0..1)** turn that share of the chambers into
grottos with clusters of hexagonal prisms in one of several palettes. Each
grotto gets colored point lights, and the `crystal` material is emissive.
`crystalChambers` lists the grottos.

**Glowing fungi (`mushrooms`, 0..1)** fill that share of the chambers with
clusters of 4–11 mushrooms with glowing caps. Large chambers also get giant
mushrooms of 1.1–2 m. The chambers get cyan or green lights, and the `fungus`
material is emissive. `fungalChambers` lists them.

**Drips (`drips`, 0..1)** are data for particle effects. Each `CaveDrip` has a
`source` on the ceiling, an `impact` point, an `interval`, and `intoWater`
(ripple rings when the drop falls into water).

**Fog (`fog`, 0..1)** is data for volumetric fog. Each `CaveFog` is a low bank
(`center`, `radius`, `height`, `density`) over pools and along the stream.

## Atmosphere: light shafts, dust, caustics (generator version 3)

Version 3 adds settings that stage a cave. All default to 0, so with the defaults the caves are the same as in version 2
(only the hashes change). The master dial **`atmosphere`** (0..1) raises the single settings together: shafts to at least 0.6x,
dust and caustics to 1x, drips to 0.8x, fog to 0.7x and detail to 0.5x of its value. It never lowers a setting you made yourself.

| Parameter | Effect |
|---|---|
| `lightShafts` | share of chambers with a round skylight hole (radius 0.6–1.1 m) through the ceiling. Only with a closed ceiling (`cutawayHeight = 0`); an open cut-away cave has no use for holes and gets none. Each hole is in `shafts` (`top`, `foot`, `ceilingY`, `radius`, `intensity`) and adds a cool daylight light at the beam foot. |
| `dust` | clouds in `dust`: grey dust inside every beam and in halls, glowing spores (`spores = true`) in fungal chambers. |
| `caustics` | patches of moving light in `caustics` (`position` on the rock, `normal` into the cave, `radius`, `intensity`) on the walls around pools and along the stream. |
| `detail` | extra dripstone columns (stalagmite and stalactite grown together) and scree heaps of small stones against the walls. |

The generator only produces **data and geometry**. `world::caveAtmosphere(cave, options)` (`world/cave_atmosphere.hpp`,
pure CPU) turns it into emitters:

- **drip** and **splash**: a drop that falls from each drip spot, and a small splash where it lands (at most `maxDrips` spots,
  evenly spread);
- **fog**: slow soft sprites over the largest fog banks (`maxFog`);
- **dust** and **spores**: tiny drifting motes in each cloud (`maxDust`);
- **shaft_haze**: a soft glow inside each beam, so the beam shows even without a volumetric pass.

The result also has a `look` (fog color and density, volumetric strength and a forward-scattering value that is higher when
there are beams). Create one `ParticleSystem` per emitter with `CaveEmitter::maxParticles`, or attach the configs as
`ParticleEmitterComponent`s. Known limits: drops fade out at the end of their life, which is randomised by the particle system
(lifetime x 0.5..1.5), so some vanish before they land; there are no ripple rings on the water yet; the caustic patches are
data for a decal or light-cookie pass that is not part of this change.

```cpp
pg::CaveLevelParams p;
p.cutawayHeight = 0;       // closed ceiling: skylight holes
p.river = true;
p.atmosphere = .8f;
pg::CaveLevel cave;
pg::generateCaveLevel(p, cave);
const auto fx = fuhglgraphics::world::caveAtmosphere(cave);
for (const auto& e : fx.emitters) { /* ParticleSystem::create(e.maxParticles, e.config) */ }
```

`materials` now has ten entries in mesh order: rock, wet_floor,
slick_stone, formation, water, flow, crystal, fungus, timber, iron.
`CaveMaterial` gained `emissive`.

The [cave fauna](cave-fauna.md) (PA-3e) populates these caves:

- bats under the ceilings;
- spiders on the dry floor;
- olms in the pools;
- blind fish in the stream.

![A fungal grotto with its fauna, perspective](../images/pa3_cave.png)

## Mines: galleries with rails, carts and storage (generator version 4)

Version 4 turns tunnels into **mine galleries**. All settings default to "off" (`mineShare = 0`), so with the defaults the caves
are the same as in version 3 (only the hashes change).

| Parameter | Effect |
|---|---|
| `mineShare` | share of the tunnels that become galleries (0..1). From 0.3 up, the longest tunnel is always one. A gallery has a flat floor and a box cross section (2.5–2.8 m high) instead of the round cave profile. |
| `timberSpacing` | distance between the wooden support frames (1.5–4 m, default 2.4): two posts and a cap beam. Every third frame carries a warm, flickering lamp. |
| `rails` | rails and sleepers along the gallery floor (`CaveLevel::rails`, `iron` and `timber` meshes). |
| `carts` | mine carts on the rails (`carts`, up to 3 per gallery), with lumps of ore. |
| `mineStorage` | storage niches in the gallery wall (`niches`, up to 3 per gallery) with a frame at the mouth, crates, barrels and tools inside (with `furnish`). |
| `collapse` | cave-ins (`collapses`): a heap of rubble and fallen beams next to the walkway; there are no frames at the spot. |

A cave-in never blocks the walkway: the rubble lies beside the center line, so the connectivity and head-room checks still hold.
Mines and the stream (`river`) can be combined. The data is in `CaveLevel::tunnels[i].mine`, `rails`, `frames`, `carts`, `niches`
and `collapses`; the new meshes are `timber` and `iron`.

```cpp
pg::CaveLevelParams p;
p.mineShare = 1.f;      // all tunnels become galleries
p.timberSpacing = 2.f;
p.carts = .8f;
p.collapse = .3f;
pg::CaveLevel cave;
pg::generateCaveLevel(p, cave);
```

Known limits: the rails stop at the chamber edge only by the tunnel length (they continue a little into the chamber), carts
stand still (no movement or tipping), and there is no ore vein in the rock yet.

## Water: more streams, lakes, flooded galleries, bridges (generator version 5)

All settings default to "off", so with the defaults the caves are the same as in version 4 (only the hashes change).

| Parameter | Effect |
|---|---|
| `streamCount` | 0..4 underground streams. `river = true` still gives one stream; `streamCount` raises it. Each stream runs through its own free run of chambers, so there are only as many streams as the layout has (a stream needs at least two chambers). Extra streams add sockets `spring_<n>` and `river_mouth_<n>`. |
| `lakes` | share of the bigger chambers (half size from 4.5 m) that get a lake: a wide, deep hollow with a shallow shore. It lies beside the lanes through the chamber center, so the walkway stays open. A stream ends in a lake when there is one in its last chamber. Lakes are entries of `puddles` with `lake = true`. |
| `lakeSize` | .5..2, lake radius factor (radius = `lakeSize` * .5 * chamber radius, 2.2..6 m, and never more than the chamber leaves free). |
| `greatHalls`, `greatRadius` | 0..4 vast halls of 14..24 m radius (less than `chamberCount`) with groups of rock pillars. With `lakes` > 0 every other one, starting with the first, holds a lake of up to 12 m radius beside the walkway. Wide halls need a coarser `voxelSize` (about .4). |
| `rugged` | 0..1, walls broken into blocks, ledges and clefts of one to two metres that cut into the rock; passages keep their width and mine galleries their straight walls. |
| `flooded` | share of the mine galleries with a flooded stretch (`mineShare` needed): the floor is lowered by 0.35–0.5 m (wading depth) and a water strip covers it (`floods`, `water` mesh). Frames, rails and the walkway stay; carts and cave-ins keep away from the water. |
| `bridges` | wooden walkways (`bridges`, `timber` mesh): a footbridge over a stream inside a chamber, a jetty from the shore into a lake, a boardwalk over a flooded gallery. |

```cpp
pg::CaveLevelParams p;
p.streamCount = 2;
p.lakes = .6f;
p.mineShare = 1.f;
p.flooded = .5f;
p.bridges = 1.f;
pg::CaveLevel cave;
pg::generateCaveLevel(p, cave);
```

Known limits: water is still flat discs and strips (no flow in lakes, no ripples; the `flow` ribbon is only for streams), lakes and
flooded galleries have no shore decals or foam, a stream never crosses a tunnel (so a footbridge appears only inside chambers), and
the bridges are plain plank decks without gates or ladders.

## Preview and tests

`fuhglgraphics_cave_level_screenshot [--mode level|chamber|mine] [--era ...]
[--seed N] [--chambers N] [--chamber N] [--voxel V] [--closed]
[--river] [--crystals F] [--mushrooms F] [--atmosphere F] [--shafts F] [--dust F] [--caustics F] [--detail F] [--mines F] [--timber M] [--no-rails] [--carts F] [--storage F] [--collapse F] [--streams N] [--lakes F] [--lake-size F] [--flooded F] [--bridges F] [--fauna F]`.
`--mode mine` shows a close-up of one gallery (`--chamber N` picks which).
`fuhglgraphics_grown_world_screenshot --scene cave` renders a perspective view
of a stream and fungus chamber with its fauna.
Unit test `fuhglgraphics_test_cave_level` (connectivity, depths, height
steps, tunnel floor and head room by ray casts, puddles under the rim,
props on the floor, lit chambers, determinism, variants, invalid
parameters; PA-3d: the stream bed falls monotonically and lies below the
water, the waterfall is higher than 1.5 m, both pools exist, props stay out of
the stream, crystals and fungi exist with emissive materials, drips and fog
are valid, and the defaults produce none of them). GL smoke tests:
`fuhglgraphics_gl_smoke_cave_level`, `_cave_chamber` and `_cave_river`.

The [generator catalog](asset-catalog.md) lists this generator as `level.cave` (validated parameters,
version, JSON definition).
