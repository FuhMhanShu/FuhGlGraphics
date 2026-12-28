# World eras: Medieval, Antique (+ civic buildings)

`WorldGenParams::era` (`procedural/era.hpp`: `Modern`, `Medieval`, `Antique`) turns the world
generator into a historical scenario. The era is a **rule layer** on top of the existing
climate / resource / wealth rules of every module — it never replaces them.

```sh
fuhglgraphics_worldgen_screenshot --mode world --era medieval --prefix out/medieval
fuhglgraphics_worldgen_screenshot --mode world --era antique  --prefix out/antique
```

## Rules per module

| Module | Medieval | Antique |
|---|---|---|
| Houses (`house.cpp`) | no high-rises, ≤ 3 storeys (rich 4); half-timbering on all walls (posts ~1 m, breast + lintel rails, K-braces in the corner panels, all around the real window/door openings), lime-cream plaster; clay walls outside hot dry land become framed plaster; brick only for the rich; roofs thatch / shingles / slate / tiles | no high-rises, ≤ 2 storeys (rich 3); whitewash / pale ochre / terracotta plaster, stone for the rich, adobe only in hot dry land; low-pitch (~20°) hipped clay-tile roofs |
| Modern installations | none: no glass shop fronts, garages, solar panels, roof windows, gutters, AC units, satellite dishes | same |
| City layout | narrower houses with yards / alleys (≤ 0.5–0.6 cell wide), ≥ 20 % green lots | — |
| Roads (`roadgen.cpp`) | cobbled highways, no lane markings, torch posts instead of street lamps | Roman paved highways (large pale slabs), no lane markings, torch posts |
| City streets | Asphalt → Cobble | Asphalt → Paving |
| Bridges (`bridgegen.cpp`) | wood beam or stone arch only (no truss / suspension) | stone arch only |
| City wall (`landmarks.cpp`) | crenellated masonry wall: individual irregular stones in staggered courses, mortar joints, uneven merlons, towers every ~24 m, gate towers at the road gates | plain Roman wall in pale stone, square towers |

## Civic buildings (`landmarks.hpp`, `WorldGenParams::civicBuildings`, default on)

Placed on interior city lots ordered by distance to the centre (≥ 2 cells apart), the main
one at the centre; `PlacedMesh::roofType` carries the `CivicKind`.

| Era | City buildings | Near the main settlement |
|---|---|---|
| Medieval | church (nave, choir, buttresses with pinnacles, lancet windows with tracery, bell tower with string courses, belfry, clock, spire with corner pinnacles, stepped portal, rose window), market hall (stone arcade, half-timbered upper hall, ridge turret), 2 manor houses | castle (Burg): masonry curtain wall, round corner towers with cones, keep with merlons, palas, gatehouse |
| Antique | temple (podium + front stair, fluted columns with base / echinus / abacus, antae, bronze-studded door, architrave, triglyph frieze with painted metopes, cornice with dentils, pediment with relief figures, acroteria), basilica (colonnade, clerestory), villa, second temple | Roman fort (square towers) |
| Modern | school (ribbon windows, stair tower with clock), shopping hall (glass curtain wall, signage, canopy), church | palace (Schloss: U-shaped wings, hipped roofs, dome) |

The castle site: highest gentle ground 40–110 m from the most important settlement, clear of
roads, water and houses, leveled like a house pad.

Modern worlds keep their era rules unchanged, but now also get civic buildings and a palace
(`civicBuildings = false` restores the previous worlds exactly).

## Tests

`testEraRules` (houses), `testRoadEras` (bridges + lane paint), `testWorldEras` (world hash,
materials), `tests/test_procedural_landmarks.cpp` (church / temple / wall geometry, gate
openings, civic buildings of every kind and era, city integration).

## Screenshots (seed 777, `--mode world`)

| | |
|---|---|
| ![medieval gate](../images/g47_medieval_world_gate.png) medieval city wall + gate towers | ![medieval centre](../images/g47_medieval_world_landmark.png) church, manor, half-timbered houses |
| ![castle](../images/g47_medieval_world_castle.png) medieval castle on its hill | ![antique](../images/g47_antique_world_landmark.png) antique temples + basilica |
| ![antique gate](../images/g47_antique_world_gate.png) Roman wall | ![palace](../images/g47_modern_world_castle.png) modern palace |
| ![night water](../images/g47_night_water.png) night: the lake mirrors the dark sky | |

## Standalone era assets

The era rule layer above remains intact. Era-specific objects independent of world generation now ship
as their own generators: [medieval props](medieval-props.md) (PA-2b) and
[antique and modern props](period-props.md) (PA-2c/PA-2d, 30 kinds per era), plus furnished
[dungeon levels](dungeon-levels.md) and [cave levels](cave-levels.md) per era. The remaining plan
(catalog, editor integration, export) is in the [game-content track](procedural-game-assets.md).

## Medieval houses on real footprints

`buildHalfTimberedHouse()` (`procedural/half_timbered.hpp`) knows four faces, and the world generator deals them out
house by house: bare timber frame, boarded upper storeys or gables (`boardsFrom`, `boardTint`), masonry
(`stoneFloors`), each with tiles in four shades, shingles or thatch. Thatch and a part of the others get a half-hipped
roof (`halfHip`). Thatch is common on free-standing houses and rare in a row, because towns feared the fire.

A building outline may therefore become several `PlacedMesh` entries: each holds one facade and one covering, the first
one also beams and panes. Tests: `test_geo_features.cpp` (`testHouseVariety`).
