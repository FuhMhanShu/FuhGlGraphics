# Medieval props (PA-2b)

`fuhglgraphics/procedural/medieval_props.hpp` generates standalone medieval
objects on the CPU: furniture, doors, tools, containers and lighting. The
generator needs no GL context, terrain, world generator, scene graph, ECS,
prefab or editor type. A consumer (e.g. a FuhGameEngine asset/generator
catalog) uploads the meshes and attaches behavior itself.

![The first 30 kinds, one row per family (the five PA-2e kinds are not in the image yet)](../images/pa2b_medieval_lineup.png)

## Usage

```cpp
#include <fuhglgraphics/procedural/medieval_props.hpp>
namespace pg = fuhglgraphics::procedural;

pg::MedievalPropParams params;
params.kind = pg::MedievalPropKind::Chest;
params.seed = 42;
params.wood = pg::WoodTone::Walnut;
params.wear = .6f;

pg::MedievalPropData prop;
std::string error;
if (pg::generateMedievalProp(params, prop, &error)) {
    // prop.parts[i].lods[lod].slots[s]: MeshData of part i, LOD lod, material slot s
    // prop.materials[s]: PBR values (metallic, roughness, emissive) of slot s
    fuhgl::render::MeshData merged;                       // simple consumers:
    pg::bakeMedievalProp(prop, 0, merged);                // all parts, all slots, rest pose
}
```

## Kinds

| Family | Kinds (stable keys) | Moving part |
| --- | --- | --- |
| Furniture | `trestle_table`, `bench`, `stool`, `chair`, `bed`, `shelf`, `lectern`, `altar`, `cell_grille`, `chopping_block`, `bookcase`, `sarcophagus`, `statue` | — |
| Door | `plank_door`, `arched_door`, `trapdoor`, `portcullis` | `leaf` / `lid` (hinge), `grille` (slide) |
| Tool | `hammer`, `axe`, `pitchfork`, `shovel`, `anvil`, `grindstone`, `scythe`, `shackles`, `weapon_rack`, `armor_stand`, `shield_trophy`, `training_dummy` | — |
| Container | `barrel`, `chest`, `crate`, `bucket`, `sack`, `cauldron` | chest `lid` (hinge) |
| Lighting | `candlestick`, `lantern`, `wall_torch`, `brazier`, `chandelier`, `pricket_stand`, `hearth` | — |

The asset ID is `medieval/<family>/<kind>`, e.g. `medieval/container/chest`.
`MedievalPropKind` values are serializable; new kinds are only appended
(PA-2d appended `lectern`, `grindstone`, `scythe`, `cauldron` and `pricket_stand`; PA-2e appended
`altar`, `cell_grille`, `hearth`, `chopping_block` and `shackles` for chapels, prisons and kitchens).
The `altar` (stone block with cloth front; sockets `surface`, `candle_left`, `candle_right`), the `cell_grille`
(free-standing iron bar partition with a gate frame, socket `opening`), the `hearth` (wall fireplace with a log fire,
a lighting prop with a `light` socket; back at the wall) and the `chopping_block` (socket `surface`) stand on the floor
and face +Z. The `shackles` are wall-mounted (wall plane z = 0, hang them about 0.45 m above the floor).
The `shield_trophy` (shield over crossed swords) is wall-mounted as well, about 1.75 m above the floor.
Hand tools (and the scythe) lie on the ground along +X; the grindstone stands on its trestle. The wall torch is wall-mounted: the
wall plane is z = 0. The chandelier hangs from its `hang` socket.

## Detail

LOD 0 is modeled in detail rather than from bare boxes and cylinders:

- **Edges**: boxes get chamfered edges and corners; mattresses and pillows get
  soft, wide bevels.
- **Vertex shading**: wood grain and stone/iron mottling per material, plus
  contact darkening near the floor (no textures needed).
- **Turned wood**: lathe-turned legs, posts, spindles, handles and finials with
  beads and coves.
- **Ironwork**: strap hinges with curled scroll ends, studs, nails, rivets,
  ring pulls, lock plates with keyholes, corner irons, hoops and bands.
- **Stone**: ashlar courses, voussoirs with a protruding keystone, hood
  moulding, plinths, impost stones and corbels.
- **Per kind**, e.g. a rush-woven chair seat, a striped blanket, barrel staves
  with gaps and a bung/tap, a bearded axe with a bright edge, curved pitchfork
  tines, an anvil on a banded tree stump, glowing brazier coals, melted candles
  with wax drips, a diamond-lattice lantern, and a chandelier with S-scrolls
  and chains.

LOD 1 and LOD 2 keep the silhouette but drop these details (LOD 0: about 500
to 10,000 triangles per kind).

![Furniture](../images/pa2b_medieval_furniture.png)
![Doors](../images/pa2b_medieval_doors.png)
![Containers](../images/pa2b_medieval_containers.png)
![Tools](../images/pa2b_medieval_tools.png)
![Lighting with light hints](../images/pa2b_medieval_lighting.png)

## Parameters

| Parameter | Range | Effect |
| --- | --- | --- |
| `seed` | any | dimensions/proportions (scaled by `variation`), per-plank/stone color |
| `scale` | 0.25–4 | uniform around the base pivot; sockets, colliders, lights, slide limits too |
| `variation` | 0–1 | 0 = fixed silhouette, only colors vary with the seed |
| `wear` | 0–1 | darker, desaturated wood/cloth, rust on iron, verdigris on bronze, rougher iron |
| `wood` | Oak, Pine, Walnut | Wood slot color variant |
| `radialSegments` | 6–48 | round-part detail of LOD 0 |
| `lodCount` | 1–3 | number of LODs |
| `lit` | bool | lighting props: emissive flame geometry and light hints |

Invalid parameters return `false` with an error and leave the output untouched.
Equal parameters and generator version give identical meshes and the same
`contentHash` (FNV-1a over ID, materials, parts, LOD 0 meshes and sockets).
Persist `kMedievalPropGeneratorVersion` together with the parameters.

![Seeds, wood tones (middle row) and wear 0 to 1 (front row)](../images/pa2b_medieval_variants.png)

## Output

- **Materials**: only used slots, in `PropMaterial` order: wood, iron, bronze,
  stone, cloth, leather, wax, straw, horn, rope, flame. These are the
  admissible medieval materials (no glass, steel, plastic or concrete; lantern
  windows are horn). Vertex colors contain the final color, so a renderer can
  use a white albedo and apply the slot's `metallic`, `roughness` and
  `emissive` (flame, glowing horn when lit).
- **Parts**: `parts[0]` is the root (`body` or `frame`). Doors, trapdoors and the
  chest have a separate `Hinge` part, the portcullis a `Slide` part. A part's
  mesh is in its local space; the rest transform is `translate(pivot)`, an
  animated one `translate(pivot) * rotate(angle, axis)` with the angle in
  `[minLimit, maxLimit]` (radians), or `translate(pivot + axis * offset)` for a
  slide (meters). The portcullis headwall is as tall as the travel, so a raised
  grille disappears into it.
- **LODs**: LOD 1 halves round-part detail and drops small fittings (nails,
  rivets, studs, chain links, stave splits); LOD 2 is a proxy of the main
  volumes. `lods[i].screenFraction` is the projected height fraction below which
  level i+1 is used (for `LodMesh::defaultDistances`); `lods[i].triangles` is
  the triangle count.
- **Sockets**: e.g. `surface`, `seat`, `handle_front`, `hinge`, `opening`,
  `grip`, `strike`, `contents`, `lock`, `light`, `hang`, `mount`.
- **Colliders**: box or Y-axis cylinder hints per part (geometry only). Door
  frames have one box per jamb/lintel, so the opening stays free.
- **Light hints**: position, color, intensity, radius, flicker. Nothing is
  created automatically.

![LOD 0 / 1 / 2 (back to front)](../images/pa2b_medieval_lods.png)
![Opened hinge and slide parts](../images/pa2b_medieval_open.png)

## Preview and tests

```sh
fuhglgraphics_medieval_props_screenshot --mode lineup --out lineup.png
fuhglgraphics_medieval_props_screenshot --mode lineup --family tool --stack --out tools.png
fuhglgraphics_medieval_props_screenshot --mode lods --out lods.png
fuhglgraphics_medieval_props_screenshot --mode open --out open.png
fuhglgraphics_medieval_props_screenshot --mode variants --kind chest --out chests.png
```

`--family <name>` shows a single family; `--stack` places that row front to
back (tallest item at the back) instead of side by side.

`fuhglgraphics_test_medieval_props` (label `unit`) checks every kind with
several seeds: valid indexed meshes, unit normals, winding consistent with the
normals, bounds, base at y = 0, shrinking LOD chain, admissible materials,
sockets and colliders, baking, lit/unlit lighting, determinism, seed/scale/
wear/wood behavior, rejected inputs, articulated parts, and that a closed
door blocks the opening while the frame alone leaves it free. The
`fuhglgraphics_gl_smoke_medieval_lineup` / `_open` tests (label `gl_context`)
render with the GL 3.1 forward renderer and check depth readback.

## Boundaries

Shapes are stylized and inspired by the period, not archaeological
reconstructions. There are no textures yet (vertex colors + PBR scalars), no
skinned or soft parts, no physics, no interaction logic and no catalog
registration; those belong to the consumer and to PA-3. Antique and modern
equivalents are in [period props](period-props.md) (PA-2c); the shared output
types are in `prop_asset.hpp`. The existing `generateEraProp` API is unchanged.

See also [game assets](game-assets.md) and [eras](eras.md).
