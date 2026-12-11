# Modular game assets (PA-1 and PA-2)

The CPU-only `fuhglgraphics/procedural/game_assets.hpp` API generates meshes
and semantic placement data independently of terrain, OpenGL context and game
rules. It is suitable for action RPGs, adventure games and other genres that
need reusable indoor locations and era-specific objects.

## Dungeons

```cpp
#include <fuhglgraphics/procedural/game_assets.hpp>
namespace pg = fuhglgraphics::procedural;

pg::DungeonParams params;
params.seed = 42;
params.roomCount = 10;
params.era = pg::Era::Medieval;

pg::DungeonData dungeon;
std::string error;
if (pg::generateDungeon(params, dungeon, &error)) {
    // Upload dungeon.floors and dungeon.walls using core Mesh::setMeshData.
    // Use rooms, portals and sockets for game-side placement/navigation.
}
```

The version-1 generator grows a connected orthogonal grid graph from one room
using a seeded random engine, adds optional loop edges, then assembles floor,
corridor, wall and (optionally) ceiling geometry. Room walls receive matching
door openings with jambs and lintels instead of solid walls across passages.
The entrance is room 0 and the exit is a room at maximum graph distance.

Parameters include grid dimensions (1–24 each), room count (1–128, limited by
the grid), additional loop budget, room size, corridor length, wall dimensions,
portal width and height, ceiling switch and era. Invalid values return false
without changing the output. Meshes are indexed, vertex-colored, world-space
and Y-up; the geometry is separated by semantic part. Portal endpoints,
room IDs, bounds and named sockets are returned separately. A topology hash
identifies the versioned grid topology, not the complete mesh or material.

Persist the full parameter set and `kGameAssetGeneratorVersion` when saving
a generated level. There is no dependency on game entities or a GL context.

## Independent era objects

```cpp
pg::EraPropParams params;
params.era = pg::Era::Antique;
params.kind = pg::EraPropKind::Container;
params.seed = 123;
pg::EraPropData prop;
if (pg::generateEraProp(params, prop)) {
    // prop.mesh is local-space; apply an object transform when drawing.
}
```

| Family | Antique | Medieval | Modern |
| --- | --- | --- | --- |
| Table | Pedestal table | Timber trestle-style table | Metal-legged table |
| Container | Amphora | Reinforced chest | Metal storage case |
| Light | Oil lamp | Standing torch | Floor lamp |
| Column | Classical round column | Masonry pier | Metal/concrete pillar |

The models use distinct silhouettes and era palettes inspired by the named
periods rather than historically exact reproductions. Each has a stable
era/family key, base pivot, bounds and semantic sockets (e.g. `surface`,
`interaction`, `light`, `top`). Parameters control uniform scale, round-part
tessellation, deterministic seed tint and color-only wear. Geometry varies by
family/era; the seed does not yet change the silhouette. No object creates a
light source, collider, inventory or interaction automatically.

## Preview and verification

With examples enabled, build `fuhglgraphics_game_assets_screenshot` and run:

```sh
fuhglgraphics_game_assets_screenshot --mode dungeon --seed 42 --era medieval --out dungeon.png
fuhglgraphics_game_assets_screenshot --mode props --seed 42 --out props.png
```

The default surfaceless preview uses the existing forward renderer; the
dungeon includes illustrative corner columns, a container, and colored
entrance/exit markers. The prop lineup shows three eras and four families.

CTest target `fuhglgraphics_test_game_assets` (label `unit`) checks topology,
reproducibility, passage clearance, mesh validity, sockets and input rejection.
The `fuhglgraphics_gl_smoke_dungeon` and `fuhglgraphics_gl_smoke_era_props`
tests (label `gl_context`) exercise real draws and depth readback. A missing
GL context is reported as a skip (77), not a passing render.

## Boundaries and next steps

Version 1 uses one floor, square rooms and straight corridors; it does not
provide stairs, vaulted rooms, complex materials, authored room templates,
navigation meshes, collision bodies, loot, quests or enemy spawning. The
first four prop families use simple vertex-colored meshes without textures
or animated parts. Future work can add room templates, more prop families,
historical/fantasy/sci-fi themes, catalog metadata, editor previews and
LOD/instancing. Physics, navigation, gameplay and persistence belong in the
consumer (e.g. FuhGameEngine); FuhGLCore remains a rendering foundation.
Hardware performance on Raspberry Pi still requires runner measurements.

The PA-2b [medieval props](medieval-props.md) add 25 standalone medieval
kinds with material slots, LODs, hinged/sliding parts and light hints;
PA-2c [period props](period-props.md) add 25 antique and 25 modern kinds.
PA-1b [dungeon levels](dungeon-levels.md) (`generateDungeonLevel()`) build
furnished, period-styled levels from them: rooms of several sizes and roles,
masonry/stucco/plaster architecture, stairs, doors in the passages and prop
placements. `generateDungeon()` above is unchanged. PA-1c
[cave levels](cave-levels.md) (`generateCaveLevel()`) add grown caves with
height differences, puddles and slick stones.

PA-3, the "grown world", adds passes on top of these:

- [weathering](weathering.md) ages any mesh or prop;
- [overgrowth](overgrowth.md) grows ivy, roots and vines on any geometry;
- [ruins](ruins.md) leave a dungeon level to time;
- caves get streams, crystals and glowing fungi ([cave levels](cave-levels.md));
- [cave fauna](cave-fauna.md) adds bats, spiders, olms and cave fish;
- [villages](villages.md) grow around a square from the house generator.

The [tutorial](../tutorials/08-grow-a-world.md) combines them.

See also [eras](eras.md) and [world generation](world-generation.md).
