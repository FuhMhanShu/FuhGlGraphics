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

- **Styles**: `HouseStyle::Village | Town | Highrise`. Roof shapes `Gable | Shed | Hipped | Flat | Gambrel` (barn-style double pitch, town houses);
  features such as bay window, dormers, side annex, porch canopy, chimney, timber frame, balcony
  railing, solar panels, roof windows, ivy and stilts are chosen from seed and context.
- **Context rules**: `Params::context` (a `BuildingContext`: climate, biome, humidity, wealth, density,
  era …) selects the facade material (`resolveFacadeMaterial`: brick, plaster, stone, wood, adobe,
  concrete) and the roof covering (`resolveRoofMaterial`: clay tiles, slate, wood shingles, thatch, metal,
  membrane); rain gives steeper roofs and wider eaves, heat gives smaller windows.
- **Interior** (`Params::interior`, every style): a 2D BSP floorplan with room types
  (hall, living, bedroom, bath, storage, stairwell), a spanning tree of doors, rule-based windows and
  a wall shell with true openings. **Every house is walkable**: it has a front door, every room is
  reachable from the hall, and the plan works down to a single 1.9 m cabin room (below that the house is
  a closed box). Houses with two or more bedrooms get a bathroom. Slabs and frames are CSG solids from
  the core library; the furniture is built from crisp boxes.
- **Fitting out later** (slots): the plan records where every opening is (`Floorplan::doors`,
  `windows`) and where furniture stands (`Floorplan::furniture`, a `FurnitureSlot` with kind, room,
  storey, position, rotation and footprint). `Params::fitDoors`, `fitWindows` and `furnish` (all default
  true) leave the doors, windows or the rooms empty; the openings and slots stay in the plan, so an app
  or the editor can put the parts in afterwards with `HouseGenerator::buildDoor`, `buildWindow` and
  `buildFurniture` (table, chair, bed, wardrobe, tub, basin, shelf, sofa, bedside table, toilet;
  `furnitureHalfExtents` gives the footprint). Furniture is only placed where it lies inside its room and
  clears the other pieces.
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

## In the editor

`procedural_worldgen` with `attach` (editor World tab, MCP) places every house as one node (`house_N`,
`cityhouse_N`) with the children `walls`, `roof`, `details`, `glass`, `interior` and `doors`, so
roofs, windows, door leaves and rooms are all there. Civic landmarks (`landmark_N`) and city walls are
attached as well. Without texture sets the mean facade / roof colour (`facadeAverageColor`,
`roofAverageColor`) is baked into the vertex colours.

### One house, fitted out later (MCP / console)

`procedural_house` builds a single house (`seed`, `width`, `depth`, `floors`, `style`, `facade`, `wealth`,
`era` ...) and lists its slots: `doors`, `windows` and `furniture` with an `index`, position and kind. With
`fitDoors:false`, `fitWindows:false`, `furnish:false` the openings and rooms stay empty. `house_fit` then puts
one part into a slot of a house made with `attach:true`:

```
procedural_house {"seed":4,"width":8,"depth":7,"name":"hh","fitDoors":false,"fitWindows":false,"furnish":false,"attach":true}
house_fit {"house":"hh","part":"door","index":0}
house_fit {"house":"hh","part":"window","index":1,"shutters":true}
house_fit {"house":"hh","part":"furniture","index":0,"kind":"sofa"}
```

The part becomes a child node of the house (`door_N`, `window_N`, `furniture_N_kind`). The plan and slots are
the same whatever the switches are, so a bare house and a full house of the same seed match.

## Walkable landmarks

Every civic landmark (`makeCivicBuilding`, `LandmarkMesh`) has a hollow ground-floor room with an open
doorway (no door leaf): the church has nave, choir and a tower hall, the temple its cella (the colonnade
has a wide middle bay), the manor, school, basilica, shopping hall and palace a ground-floor hall, the
castle a hall in the palas and in the keep (courtyard and gate are open). Floors are in
`LandmarkMesh::interior`, which the world generator passes on as `PlacedMesh::interiorMesh`. The medieval
market hall is an open arcade and walkable as it is. The manor, the school and the palace (modern castle)
have hollow upper storeys joined by zig-zag stairs along the back wall (slabs have a stairwell opening with
head room); the temple has a real front stair and the basilica two steps up to its porch. If the plan is
too small for the stairs (very small lots), the upper storeys stay solid. `tests/test_procedural_landmarks.cpp`
checks with a 0.5 m wide, 1.8 m tall person on a 0.25 m grid (one step up at most 0.36 m) that every floor slab
and every stair step can be reached from outside. The church tower, castle keep and palas still have only
a ground hall.

## Limitations

Footprints are rectangular (L-shapes come only from the annex feature); no curved or irregular
buildings. Civic landmarks are walkable inside; stairs lead to the upper storeys only in the manor, school and palace (see above). The generator produces meshes and a spec — textures and materials are chosen by the
application (the library only tells which set fits).

## Related systems

[Cities](cities.md) · [Eras](eras.md) · [Materials](../concepts/materials.md) · [Weather](weather.md)

## Source / Implementation

`include/fuhglgraphics/procedural/house.hpp` (includes `BuildingContext`, `Floorplan`), `era.hpp`,
`building_materials.hpp`, `src/procedural/house.cpp`; test `test_procedural_house`.

In the editor the same functions are available in *World > House* (see `docs/editor/world-generation.md`).
