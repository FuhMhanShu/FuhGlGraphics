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

`materials` now has eight entries in mesh order: rock, wet_floor,
slick_stone, formation, water, flow, crystal, fungus. `CaveMaterial` gained
`emissive`.

The [cave fauna](cave-fauna.md) (PA-3e) populates these caves:

- bats under the ceilings;
- spiders on the dry floor;
- olms in the pools;
- blind fish in the stream.

![A fungal grotto with its fauna, perspective](../images/pa3_cave.png)

## Preview and tests

`fuhglgraphics_cave_level_screenshot [--mode level|chamber] [--era ...]
[--seed N] [--chambers N] [--chamber N] [--voxel V] [--closed]
[--river] [--crystals F] [--mushrooms F] [--fauna F]`.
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
