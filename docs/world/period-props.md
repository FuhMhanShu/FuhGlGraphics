# Antique and modern props (PA-2c)

`fuhglgraphics/procedural/period_props.hpp` adds the antique (Greco-Roman) and
modern counterparts of the [medieval props](medieval-props.md): the same five
families with 30 kinds each. They share the output types of
`prop_asset.hpp` (`PropAsset`), the LOD chain, the articulated parts, the
sockets, and the collider and light hints. The generators are CPU only: no
GL context and no engine, ECS, prefab or editor types.

![Antique props, one row per family](../images/pa2c_antique_lineup.png)
![Modern props, one row per family](../images/pa2c_modern_lineup.png)

## Usage

```cpp
#include <fuhglgraphics/procedural/period_props.hpp>
namespace pg = fuhglgraphics::procedural;

pg::ModernPropParams params;          // or pg::AntiquePropParams
params.kind = pg::ModernPropKind::OfficeChair;
params.seed = 42;

pg::ModernPropData prop;              // derives from pg::PropAsset
std::string error;
if (pg::generateModernProp(params, prop, &error)) {
    fuhgl::render::MeshData merged;
    pg::bakeProp(prop, 0, merged);    // all parts and slots of LOD 0, rest pose
}
```

The parameters have the same meaning and ranges as `MedievalPropParams`:
seed, scale, variation, wear, wood tone, radial detail, LOD count and lit. The
generator versions are `kAntiquePropGeneratorVersion` and
`kModernPropGeneratorVersion`.

## Kinds

| Family | Antique (`antique/<family>/<kind>`) | Modern (`modern/<family>/<kind>`) |
| --- | --- | --- |
| Furniture | `klismos`, `sella_curulis`, `kline`, `tripod_table`, `throne`, `armarium`, `cartibulum`, `ara` | `desk`, `office_chair`, `sofa`, `bed`, `bookcase`, `bar_stool`, `filing_cabinet` |
| Door | `panel_door`, `temple_door`, `hatch`, `lattice_gate` | `flush_door`, `glass_door`, `sliding_door`, `floor_hatch` |
| Tool | `sickle`, `dolabra`, `hoe`, `trident`, `quern`, `libra` | `claw_hammer`, `wrench`, `screwdriver`, `cordless_drill`, `step_ladder`, `fire_extinguisher`, `wheelbarrow` |
| Container | `amphora`, `pithos`, `hydria`, `arca`, `basket`, `krater` | `wheelie_bin`, `oil_drum`, `jerrycan`, `cardboard_box`, `toolbox`, `plastic_crate` |
| Lighting | `oil_lamp`, `candelabrum`, `laterna`, `tripod_brazier`, `polycandelon`, `lamp_bracket` | `desk_lamp`, `floor_lamp`, `pendant_lamp`, `wall_sconce`, `work_light`, `street_light` |

The last five kinds of each period were added later (PA-2d): the antique
marble side table (`cartibulum`), altar (`ara`), standing balance (`libra`),
volute krater and a wall bracket with a hanging lucerna; the modern filing
cabinet, fire extinguisher, wheelbarrow, stacking crate and an LED street
light (about 5 m).

Moving parts:

- **Hinged leaves (`leaf`):** antique panel door, temple door and lattice gate;
  modern flush door and glass door.
- **Hinged lids (`lid`):** hatch and arca; floor hatch, wheelie bin and toolbox.
- **Sliding leaf:** the modern sliding door's `leaf` slides along +X on its
  track, in front of the wall.
- **Sliding drawer:** the filing cabinet's top `drawer` slides out along +Z.

Hand tools lie on the ground along +X. The cordless drill stands on its
battery, and the step ladder and the quern stand upright. The wall sconce and the
antique lamp bracket are mounted on the wall plane z = 0. The polycandelon and the pendant lamp hang
from their `hang` socket.

![Antique furniture](../images/pa2c_antique_furniture.png)
![Antique doors](../images/pa2c_antique_doors.png)
![Antique containers](../images/pa2c_antique_containers.png)
![Antique tools](../images/pa2c_antique_tools.png)
![Antique lighting](../images/pa2c_antique_lighting.png)
![Modern furniture](../images/pa2c_modern_furniture.png)
![Modern doors](../images/pa2c_modern_doors.png)
![Modern containers](../images/pa2c_modern_containers.png)
![Modern tools](../images/pa2c_modern_tools.png)
![Modern lighting](../images/pa2c_modern_lighting.png)

## Materials

`PropMaterial` gained Marble, Terracotta, Gold, Glass, Steel, Aluminum,
Plastic, Rubber, Ceramic, Cardboard and Lamp. The values are appended, so the
medieval values are unchanged. `propMaterialAllowed(era, material)` defines
which materials each period may use:

- **Medieval:** wood through flame (as before).
- **Antique:** the medieval set plus marble, terracotta and gold.
- **Modern:** no open flame, straw, horn, wax, terracotta or gold.

Plastic also stands for painted or laminated surfaces. Its color comes from
the vertex colors.

Antique lights use flickering open flames. Modern lights use electric `Lamp`
emitters: the slot is emissive only when `lit` is set, and the light hints have
`flicker = false` and a warm white color.

Detail follows the medieval set: chamfered edges, grain and mottling vertex
shading, turned parts, and per-kind fittings. Some examples:

- Ionic columns with flutes and volutes.
- Coffered bronze panels, a meander band and pediment acroteria.
- A twisted rope relief on the pithos, black-figure bands on the hydria, and a
  coiled wicker basket.
- Books on the shelves, a laptop and a mug on the desk, and casters on the
  office chair.
- A checker plate and hazard striping on the floor hatch, a spring desk lamp,
  and LED flood heads on the work light.

LOD 0 ranges from about 200 to 14,000 triangles. The temple door is the
largest.

![Opened antique parts](../images/pa2c_antique_open.png)
![Opened modern parts](../images/pa2c_modern_open.png)

## Preview and tests

```sh
fuhglgraphics_medieval_props_screenshot --era antique --mode lineup --out antique.png
fuhglgraphics_medieval_props_screenshot --era modern --mode lineup --family tool --stack --out tools.png
fuhglgraphics_medieval_props_screenshot --era modern --mode open --out open.png
fuhglgraphics_medieval_props_screenshot --era antique --mode variants --kind amphora --out amphorae.png
```

`fuhglgraphics_test_period_props` (label `unit`) runs the medieval checks for
both periods:

- Mesh validity, LOD chain, bounds and base at y = 0.
- Sockets, colliders and baking.
- Determinism, seed, scale, wear and wood behavior.
- Rejected inputs.
- Articulated parts: a closed leaf blocks the opening and the frame alone
  leaves it free.
- Period material admissibility, and the emitter and light-hint rules.

The `fuhglgraphics_gl_smoke_antique_lineup`, `_modern_lineup` and
`_modern_open` tests (label `gl_context`) render the sets.

## Boundaries

Shapes are stylized and inspired by the periods; they are not reconstructions.
Glass is opaque, because the forward preview has no transparency. There are no
textures. All three prop generators are registered in the [generator catalog](asset-catalog.md) (stable IDs, versions,
validated parameters, JSON definitions). The medieval API and its output are
unchanged: content hashes are identical, and `MedievalPropData` now derives
from `PropAsset`.

See also [medieval props](medieval-props.md), [game assets](game-assets.md)
and [eras](eras.md).
