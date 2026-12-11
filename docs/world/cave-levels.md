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

## Preview and tests

`fuhglgraphics_cave_level_screenshot [--mode level|chamber] [--era ...]
[--seed N] [--chambers N] [--chamber N] [--voxel V] [--closed]`.
Unit test `fuhglgraphics_test_cave_level` (connectivity, depths, height
steps, tunnel floor and head room by ray casts, puddles under the rim,
props on the floor, lit chambers, determinism, variants, invalid
parameters); GL smoke tests `fuhglgraphics_gl_smoke_cave_level` and
`_cave_chamber`.
