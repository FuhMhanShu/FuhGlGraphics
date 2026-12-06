# Buildings

`HouseGenerator` builds a complete house — shell, roof, glass, doors, interior — from a footprint, a
seed and an environment. *(History: G31; eras: see [Eras](eras.md).)*

![Generated houses](../images/g31_houses.png)

## Why does it exist?

Cities and villages need thousands of different yet plausible houses. Instead of a model library,
the generator derives the architecture from its surroundings: climate, local materials, wealth,
density and era.

## How it works

`HouseGenerator::generate(Params)` returns a `HouseMesh` in local space (base at y = 0, front door
towards +z):

- **Styles**: `HouseStyle::Village | Town | Highrise`. Roof shapes `Gable | Shed | Hipped | Flat`;
  features such as bay window, dormers, side annex, porch canopy, chimney, timber frame, balcony
  railing, solar panels, roof windows, ivy and stilts are chosen from seed and context.
- **Context rules**: `Params::context` (a `BuildingContext`: climate, biome, humidity, wealth, density,
  era …) selects the facade material (`resolveFacadeMaterial`: brick, plaster, stone, wood, adobe,
  concrete) and the roof covering (`resolveRoofMaterial`: clay tiles, slate, wood shingles, thatch, metal,
  membrane); rain gives steeper roofs and wider eaves, heat gives smaller windows.
- **Interior** (`Params::interior`, village/town): a 2D BSP floorplan with room types
  (hall, living, bedroom, bath, storage, stairwell), a spanning tree of doors, rule-based windows and
  a wall shell with true openings. Slabs, frames, door leaves and furniture are CSG solids from the
  core library. Highrises keep a window-grid facade and ignore the interior.
- **Mesh parts** so the app can give each its own material: `walls` (facade POM set), `details`,
  `roof`, `glass` (reflective), `interior`, `doors` (separate so they can animate). `HouseSpec`
  reports what was built (rooms, doors, windows, furniture, roof height …). Walls and roof carry
  metric UVs, so textures keep their real size.
- `randomParams(style, cellSize, seed[, ctx])` derives deterministic parameters for a lot.

## Usage

```cpp
procedural::HouseGenerator gen;
auto p = procedural::HouseGenerator::randomParams(procedural::HouseStyle::Town, 12.f, /*seed*/ 3);
procedural::HouseMesh house = gen.generate(p);
// house.walls / roof / glass / interior / doors  → fuhgl::render::MeshData → Mesh::upload
// house.spec.roomCount, house.floorplan
```

## Example

[G31 tutorial](../en/tutorials/g31_worldgen.md) · `fuhglgraphics_parallax_house_screenshot`;
images: [facade](../images/g31_house_facade.png), [timber](../images/g31_house_timber.png).

## Performance considerations

A house with interior is the most expensive single generator step (CSG for every opening). Highrises
and `interior = false` are much cheaper. For large settlements generate houses lazily per streamed
chunk ([Streaming](streaming.md)).

## Limitations

Footprints are rectangular (L-shapes come only from the annex feature); no curved or irregular
buildings. The generator produces meshes and a spec — textures and materials are chosen by the
application (the library only tells which set fits).

## Related systems

[Cities](cities.md) · [Eras](eras.md) · [Materials](../concepts/materials.md) · [Weather](weather.md)

## Source / Implementation

`include/fuhglgraphics/procedural/house.hpp` (includes `BuildingContext`, `Floorplan`), `era.hpp`,
`building_materials.hpp`, `src/procedural/house.cpp`; test `test_procedural_house`.
