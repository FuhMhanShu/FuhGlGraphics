# Furnished period dungeon levels (PA-1b)

`fuhglgraphics/procedural/dungeon_level.hpp` generates complete, furnished
dungeon levels for the three periods (medieval, antique, modern). Each level
has rooms of several sizes with roles, era architecture, stairs, doors in the
passages and placements of the standalone [period props](period-props.md)
(PA-2b/PA-2c). The API is CPU-only: no GL context, no engine, ECS, prefab or
editor types. The classic generator `generateDungeon()` in
[game assets](game-assets.md) is unchanged: same parameters, output and hashes.

![Medieval level](../images/pa1b_medieval_level.png)

```cpp
#include <fuhglgraphics/procedural/dungeon_level.hpp>
namespace pg = fuhglgraphics::procedural;

pg::DungeonLevelParams params;
params.seed = 11;
params.era = pg::Era::Antique;
params.roomCount = 9;

pg::DungeonLevel level;
std::string error;
if (pg::generateDungeonLevel(params, level, &error)) {
    // Upload level.floors / walls / trim (and ceilings) with Mesh::setMeshData.
    for (const auto& placement : level.props) {
        pg::PropAsset prop;
        pg::generatePlacedProp(placement, prop);   // or instance by assetId + seed
        // draw at translate(placement.position) * rotateY(placement.yaw)
    }
    // level.lights: point-light suggestions; level.sockets: entrance, exit,
    // room/<id>/center, room/<id>/spawn_<n>, portal/<id>.
}
```

## Pipeline

1. **Room graph.** Seeded growth on a cell grid (2–24 × 2–24 cells,
   `cellSize` pitch). New rooms take 1×1, 2×1, 1×2 or 2×2 cells
   (`largeRoomChance`, only while enough cells remain for the room budget).
   Each new room gets one portal to its parent; `loops` adds extra connections
   between neighboring rooms. Every room pair has at most one portal. The
   entrance (room 0) keeps at most two connections, so its stairs fit.
2. **Roles.** A BFS from the entrance gives each room its `depth`. The exit is
   the deepest room. Rooms of 2×2 cells become halls. Up to two 1×1 dead ends
   at depth ≥ 2 become vaults. The other rooms become halls, workshops,
   chambers or storage rooms, chosen by a hashed roll. `roomMix` can then turn
   a share of the ordinary rooms into chapels, prisons and kitchens (see
   below), and `roomTypes` replaces the role of single rooms.
3. **Doors.** A passage gets a period door prop with probability `doorChance`.
   Passages into vaults and the exit always get one. The door sits in the wall
   of the deeper room, faces the corridor, and the wall opening is cut to the
   door frame. Hinged doors sit in the wall center. Sliding doors hang on the
   room side. The portcullis and temple door are only used for halls, vaults
   and the exit, and only when the walls are high enough (for example
   `wallHeight = 6`).
4. **Stairs and columns.**
   - The entrance gets a stair flight. It runs along a wall without openings,
     or straight at a wall, and has railings.
   - The exit gets a stairwell into the floor: 13 steps, a landing, pit walls,
     a dark passage and a railing on three sides.
   - Halls of 2×2 cells get four columns. Halls of 2×1 cells get two, on the
     long axis.
5. **Architecture.** Built with the prop builder's shading: material grain,
   color variation and contact darkening.

   | Period | Floor | Walls | Trim |
   | --- | --- | --- | --- |
   | Medieval | Irregular flagstones | Ashlar masonry in staggered full-depth courses over a mortar core, with a plinth course | Quoined door frames with lintel and keystone, string course, buttresses, chamfered square pillars |
   | Antique | Red/white marble checkerboard with a terracotta border; hall emblem | Stucco with a red-ochre dado (black skirting), ochre or red fresco panels, marble moulding and a two-step cornice | Fluted marble pilasters, marble architraves, turned columns with base and capital, balustrades |
   | Modern | Ceramic tiles; concrete slabs in storage rooms, workshops and vaults | Painted plaster with a colored lower band and a wooden rail, or bare concrete | Skirting, steel/painted door casings, concrete columns with yellow guards, yellow safety lines in workshops, steel railings |

   Course and tile edges are aligned to world coordinates, so the patterns
   continue across openings, holes and corridors. Corridors (floor, walls,
   optional ceiling) span the gap between the rooms. Their walls are slightly
   higher than the opening.
6. **Furnishing.** Every room type has a recipe of prop roles: tables with
   seats, wall storage, beds, chests, bulk containers, small containers, tools,
   work pieces, table-top lights, standing lights, wall lights, hanging lights
   and floor hatches. Each role is mapped to the period's kinds.

   Placement strategies, each with a bounded candidate list:
   - Against a wall, facing the room.
   - Centered (spiral search).
   - Clustered in a corner, with a loose rotation.
   - Seats around a table, facing it.
   - On a table's `surface` socket (`support` is the table's index).
   - Wall-mounted at a fixed height.
   - Hanging under the ceiling, only with `ceilings`. Its rod goes into the
     trim mesh.

   3D occupancy boxes keep props apart and outside a lane in front of every
   opening, the stairs and the columns. Larger rooms get one extra round per
   additional cell. Every room gets at least one light. The props' light
   hints become `level.lights` in world space.
7. **Output.** Sockets, bounds, `topologyHash` (version, grid, generated room
   types and the portal graph; role overrides do not change it) and `contentHash` (topology, meshes and placements).

![Antique hall](../images/pa1b_antique_room.png)

## Parameters

| Field | Range | Meaning |
| --- | --- | --- |
| `seed`, `era` | – | Variation and period (`Era::Medieval/Antique/Modern`) |
| `gridWidth`, `gridDepth` | 2–24 | Cell grid |
| `roomCount` | 2–64, ≤ grid area | Rooms |
| `loops` | 0–64 | Extra connections |
| `largeRoomChance` | 0–1 | Chance of 2×1 / 2×2 rooms |
| `cellSize` | 6–20 m | Grid pitch |
| `corridorLength` | 1–4 m | Gap between neighboring rooms' outer walls |
| `corridorWidth` | 1.2–3 m | Clear passage width (door passages widen to the frame) |
| `wallHeight`, `wallThickness` | 3–8 m, 0.2–1 m | Walls |
| `portalHeight` | 2 m … wallHeight − 0.3 | Plain openings |
| `doorChance` | 0–1 | Share of passages with a door prop |
| `ornate` | bool | Tiles, masonry, trims (false: plain slabs, about half the triangles) |
| `furnish` | bool | Props and lights (false: architecture only) |
| `ceilings` | bool | Ceiling slabs and hanging lights |
| `grandRooms` | 0–8 | Great halls of 3×2, 2×3 or 3×3 cells, by turns a sanctuary and a refectory (default 0) |
| `decay` | 0–1 | Cobwebs, rubble, bones, moss and timber props in `DungeonLevel::decor`; nothing of it collides (default 0) |
| `crooked` | 0–1 | Bends meshes, props, lights and sockets by one slow wave: leaning walls, no right angles, passages stay open. `rooms` and `portals` stay on the grid (default 0) |
| `roomMix` | `chapel`, `prison`, `kitchen`, `armory`, `library`, `crypt`: 0–1 each | Share of the ordinary rooms that get the role (default 0 = none) |
| `maxPerType` | 1–16 | Most rooms per mixed-in role (default 2) |
| `roomTypes` | ≤ 1 per room | Role overrides `{room, type}` |

### Chapels, prisons and kitchens (generator version 2)

`roomMix` turns a share of the ordinary rooms (everything except the entrance
and the exit) into three more roles. Each value is the share of those rooms,
rounded to whole rooms and capped by `maxPerType`. With all values at 0
(the default) nothing changes. The roles are chosen in the order chapel,
prison, kitchen, and a room has one role only.

| Role | Prefers | Furnishing (medieval) |
| --- | --- | --- |
| `chapel` | rooms of 2 cells or more | `altar` against a wall with two candles on it, pews (`bench`) in two columns facing the altar (more rows in larger rooms), a `lectern`, pricket stands, wall lights |
| `prison` | deep dead ends | cell block along a wall without openings: `shackles` on the wall, bunks, a bucket, and `cell_grille` bar panels in front with a doorway of at least 1.15 m at the end; a guard table opposite. Passages into prisons always get a door |
| `kitchen` | rooms next to a hall | `hearth` against a wall with a cauldron in front, a work table with small items and tools, a `chopping_block`, shelves, barrels and crates in the corners |

| `armory` | – | `weapon_rack` and `armor_stand` along the walls, `shield_trophy` above them, `training_dummy` in the middle, anvil, chest |
| `library` | – | `bookcase` at the walls, in larger rooms also back to back in rows, a table with seats and light, lecterns |
| `crypt` | deep dead ends | `sarcophagus` in one or two rows with an aisle, `statue` at the walls |
| `refectory` | only great halls (`grandRooms`) or overrides | rows of long tables with benches, a high table at the quiet end, `hearth`, barrels |

A great sanctuary (`chapel` of 6 or more cells) has columns along the nave, an altar between candles at the end without
a passage, a pulpit, pews with an aisle and a red runner. The middle of a great hall stays free for whatever a game puts there.

The antique and modern eras use the same layouts with their own props (antique:
`ara` as the altar, `krater` as the pot); only the medieval era has the bar
panels, shackles, hearth and chopping block so far. Prison walls use the plain
wall style of storage rooms and workshops. Mixed-in roles count as generated
roles, so they are part of `topologyHash`; an override in `roomTypes` still
wins over the mix.

### Room type overrides

`roomTypes` sets the role of single rooms after the generator chose one, e.g.
`{{3, DungeonRoomType::Vault}}`. Doors, furniture, lights and trim then follow
the new role (a vault's entry passages always get a door). The room graph
stays the same, so `topologyHash` does not change; `contentHash` does, and
each room keeps its first role in `generatedType`. The entrance and the exit
are structural: they cannot be overridden, and no room can become one. An
unknown or repeated room id fails the generation with an error and leaves the
output unchanged. Room sizes come from the room graph and cannot be
overridden.

The interior of a single-cell room must be at least 4 m
(`cellSize − corridorLength − 2·wallThickness`), and the corridor must leave
0.8 m on each side. Invalid parameters return `false` and do not change the
output.

## Results

| Field | Content |
| --- | --- |
| `rooms` | id, type, cells, center, half interior size, depth, portals |
| `portals` | rooms, passage center, unit axis A→B, clear width/height, length, door prop index |
| `props` | `assetId` (`<era>/<family>/<kind>`), era, family, kind, seed, variation, position, yaw, room, portal (doors), support (table tops), world footprint |
| `lights` | position, color, intensity, radius, flicker (open flames), room |
| `floors`, `walls`, `trim`, `ceilings` | World-space, indexed, vertex-colored meshes (Y up, floor top y = 0, stairwell below) |
| `sockets`, `bounds` | Named sockets; architecture bounds |

A typical 9-room level (seed 11) has about 180–200 props. Its architecture
has about 115k triangles (medieval), 82k (antique) or 39k (modern) with
`ornate`. Generation takes some tens of milliseconds, most of it prop
generation for the footprints.

## Tests and preview

- `fuhglgraphics_test_dungeon_level` (unit) generates 36 levels (three
  periods × 12 seeds), plus option and extreme cases (24×24 with 64 rooms, a
  full 4×4 grid, 2×2). It checks:
  - Determinism and unique hashes.
  - The era changes only the look: the topology is equal for the same seed.
  - Unique grid cells, roles, connectivity and the exit at maximum depth.
  - Portal geometry and door alignment.
  - Valid meshes inside the bounds.
  - Clear passages: rays through every passage hit no wall or trim.
  - Props inside their room, apart from each other and off the opening lanes.
  - Valid supports, a light in every room, spawn points off the props.
  - Stairs in at least 80 % of levels, and rejection of invalid parameters.
- The preview `fuhglgraphics_dungeon_level_screenshot`:
  - Options: `--mode level|room`, `--era`, `--seed`, `--rooms`, `--room N`,
    `--ceilings`, `--plain`, `--empty`, `--width`, `--height`, `--out`.
  - It also runs as the GL smoke tests `fuhglgraphics_gl_smoke_dungeon_level`
    and `_dungeon_room`.
  - It draws every prop at LOD 0 and up to 60 point lights.

| | Level | Room |
| --- | --- | --- |
| Medieval | ![](../images/pa1b_medieval_level.png) | ![](../images/pa1b_medieval_room.png) |
| Antique | ![](../images/pa1b_antique_level.png) | ![](../images/pa1b_antique_room.png) |
| Modern | ![](../images/pa1b_modern_level.png) | ![](../images/pa1b_modern_room.png) |

## Boundaries

- One floor. The stairs are entrance and exit markers, not a second storey.
- Rectangular rooms on a grid only: no caves, curved corridors or authored
  room templates.
- No navigation mesh, no collision bodies (the props' collider hints are
  available), no loot, enemies or game rules. Sockets are data.
- Door leaves are not opened. Their hinge/slide parts and limits come from
  the prop.
- The preview does not draw ceilings (they would hide the interior).
- Persist `kDungeonLevelGeneratorVersion` with the parameters. Props are
  reproducible from `(era, kind, seed, variation)` and the prop generator
  versions.

The [generator catalog](asset-catalog.md) lists this generator as `level.dungeon` (validated parameters,
version, JSON definition).
