# Geo import: real terrain from open elevation data

`procedural/heightmap_import.hpp` lets `generateWorld()` use a measured heightmap (open DEM data)
instead of the noise relief of the Terrain stage. Settlements, roads, vegetation and life stay
procedural and are built on the real terrain.

![Wetterstein / Zugspitze from open elevation data, procedural hamlets and paths on top](../images/geo/zugspitze_terrain.png)

<sub>Wetterstein range with the Zugspitze (bbox 10.93..11.05 E, 47.38..47.45 N, zoom 13, ~13 m per pixel,
961..2954 m). Command below. Elevation data: Terrain Tiles (AWS Open Data, Mapzen/Tilezen), see
[attribution](https://github.com/tilezen/joerd/blob/master/docs/attribution.md).</sub>

Step 1 is the elevation (this page up to "Limits"); step 2 adds rivers, lakes and roads from
OpenStreetMap ([below](#step-2-rivers-lakes-and-roads-from-openstreetmap)). Planned next: land use
and building footprints.

## 1. Get the data

`tools/geo_prep/fetch_terrarium.py` (Python standard library only) downloads the Terrarium tiles for
a bounding box, stitches and crops them, and writes a 16-bit heightmap with a JSON sidecar:

```sh
python3 tools/geo_prep/fetch_terrarium.py --bbox 10.93 47.38 11.05 47.45 --zoom 13 --out geo/zugspitze
# -> geo/zugspitze.png  (16-bit gray, north up)
#    geo/zugspitze.json {"encoding":"gray16","minMeters":961.1,"maxMeters":2954.1,"metersPerPixel":12.93,...}
```

Zoom 12 gives ~30 m per pixel, zoom 13 ~15 m, zoom 14 ~7.5 m (at 45° latitude). `--max-tiles`
(default 64) limits the download; `--cache dir` keeps the tiles.

Other sources work as well, for example the 1 m DGM of the German states or Copernicus GLO-30. Convert
them with GDAL to one of the supported formats:

| Encoding | File | Meters |
| --- | --- | --- |
| `gray16` | 16-bit gray PNG | `minMeters + s / 65535 * (maxMeters - minMeters)` |
| `gray8` | 8-bit gray PNG | same with 255 (coarse) |
| `terrarium` | RGB PNG tile | `R*256 + G + B/256 - 32768` |
| `terrainrgb` | RGB PNG (Terrain-RGB) | `-10000 + (R*65536 + G*256 + B) * 0.1` |
| `raw32` | little-endian float32 (`.r32/.f32/.raw/.bin`) | the value itself; needs `width`/`height` |

```sh
gdal_translate -of ENVI -ot Float32 dgm1.tif geo/area.r32   # then write geo/area.json:
# {"encoding":"raw32","width":2000,"height":2000,"metersPerPixel":1}
```

The sidecar `<name>.json` next to the file fills every option that is not set in code. `Auto`
picks Gray16/Gray8 for gray PNGs, Terrarium for RGB PNGs and raw32 for the raw extensions. Samples
below `noDataBelowMeters` (default -11000 m, for example -32768 fill values) get the lowest valid height.

## 2. Use it

```cpp
#include <fuhglgraphics/procedural/heightmap_import.hpp>

auto hm = std::make_shared<procedural::ImportedHeightmap>();
std::string err;
if (!procedural::loadHeightmapFile("geo/zugspitze.png", {}, *hm, &err)) fail(err);

procedural::WorldGenParams p = procedural::importedTerrainParams(hm, /*seed*/ 7);
p.worldSize = 200.f;                    // world units across the (square) crop
p.terrainGrid = 193;                    // pipeline resolution
p.importedVerticalExaggeration = 1.f;   // 1 = real proportions
p.importedWaterMeters = 0.f;            // sea level; water only where the terrain is lower
procedural::GeneratedWorld world = procedural::generateWorld(p);
```

- The pipeline grid is square, so the heightmap is **center-cropped to a square** and resampled to
  `terrainGrid`. Row 0 of the file (north) is `z = -worldSize/2`, west is `x = -worldSize/2`.
- `worldSize` world units span the crop. With `metersPerPixel` known, the height scale keeps the real
  proportions: `heightScale = (max - min) * worldSize / extentMeters * exaggeration`. Without it,
  `terrainHeight` is the height range.
- `importedTerrainParams()` turns off what would change the measured relief: hydraulic and thermal
  erosion, terracing, carved rivers and the lake basin. You can turn them back on.
- `importedTerrain` is runtime-only (not serialized). Without it, worlds and hashes are unchanged.

Preview with the screenshot tool (headless needs the EGL build, see
[installation](../getting-started/installation.md)):

```sh
FUHGL_BACKEND=surfaceless fuhglgraphics_worldgen_screenshot --mode landscape \
    --heightmap geo/zugspitze.png --prefix zug [--vertical-exaggeration 1.5] [--water-meters 0]
# writes zug_terrain.png (overview of the whole relief) plus the usual landscape shots
```

## Step 2: rivers, lakes and roads from OpenStreetMap

`procedural/geo_features.hpp` adds the OSM water and road network of the heightmap's area.
`tools/geo_prep/fetch_osm.py` (Python standard library only) reads the heightmap sidecar (bbox and
Web-Mercator georeference written by `fetch_terrarium.py`), downloads the features from the Overpass
API and writes them in **heightmap pixel coordinates**, so the engine needs no map projection:

```sh
python3 tools/geo_prep/fetch_terrarium.py --bbox 11.075 47.482 11.115 47.505 --zoom 15 --out geo/garmisch
python3 tools/geo_prep/fetch_osm.py --heightmap geo/garmisch.json --out geo/garmisch_osm
# --input saved.json  reads a saved Overpass response instead of downloading (--save-raw writes one)
```

| OSM | In the world |
| --- | --- |
| `waterway=river/stream/canal/brook/ditch/drain` | traced along the OSM course (OSM draws waterways in flow direction): the surface follows the terrain but never rises, width from `width` or the class (river 20 m, canal 10, stream 4, brook 2.5, ditch 1.5), bed carved with `water::RiverCarver`, flowing-water ribbon in `GeneratedWorld::geoRivers` |
| `natural=water`, `landuse=reservoir/basin` (ways and multipolygons) | flat surface at the measured shore level, carved basin, surface mesh in `GeneratedWorld::geoLakes` |
| `highway=*` | `RoadGenerator` fixed roads, kept as drawn; `bridge=yes` becomes a bridge deck; class from the tag (motorway..secondary = highway, tertiary..track = country road, the rest = trail). Paved streets (`surface`, else everything but track/path/bridleway, `geoRoadPaved()`) get asphalt with a crowned profile and no wheel ruts; width from `width`, else `lanes` x 3 m, else per type (residential 5.5 m, service 3.5 m, footway 2 m, `geoRoadWidthMeters()`). Tunnels, sidewalks and crossings are skipped. The procedural settlement roads merge into this network. |

Rivers and lakes mark `GeneratedWorld::waterMask` (and the flow map): biomes there are water, roads
cross only as bridges, settlements and vegetation keep off.

```cpp
auto features = std::make_shared<procedural::GeoFeatures>();
if (!procedural::loadGeoFeatures("geo/garmisch_osm.json", *features, &err)) fail(err);
procedural::WorldGenParams p = procedural::importedTerrainParams(hm, 7);
p.worldSize = hm->metersPerPixel * (std::min(hm->width, hm->height) - 1); // 1 unit = 1 m
p.terrainGrid = 513;
p.geoFeatures = features;   // p.geoRivers / geoLakes / geoRoads switch the parts
p.settlementCount = 0;      // a real town: no procedural hamlets on top
procedural::GeneratedWorld world = procedural::generateWorld(p);
// draw world.geoRivers[i].surface and world.geoLakes[i].surface with scene::FlowWaterComponent
```

Screenshot tool: `--osm geo/garmisch_osm.json --world-size real --grid 513 --settlements 0`.
`--world-size real` uses 1 world unit per meter, the scale houses, trees and roads are modeled in.

Credit the data when you publish results: (c) OpenStreetMap contributors, ODbL.

## Step 3: buildings and land use from OpenStreetMap

`fetch_osm.py` also writes the building footprints (`buildings`: tag, name, `building:levels`,
`height`, `roof:shape`, outer ring) and the land use (`landuse`: kind and rings). The kind comes from
`landuse`, `natural` and `leisure`:

| Kind | OSM tags (examples) | In the world |
| --- | --- | --- |
| `forest` | `landuse=forest`, `natural=wood` | dense trees, forest biome |
| `scrub` | `natural=scrub` | sparse trees, more bushes |
| `meadow` | `landuse=meadow/grass`, `leisure=park`, `natural=grassland/heath` | grassland, almost no trees |
| `farmland` | `landuse=farmland/orchard/vineyard` | grassland, soil splat, no trees |
| `built` | `landuse=residential/commercial/industrial/retail` | paved splat, few trees |
| `rock` | `natural=bare_rock/scree` | rock splat and biome, no trees |
| `glacier` | `natural=glacier` | snow |
| `wetland` | `natural=wetland` | wet soil, few trees |

`applyGeoLanduse()` rasterizes the areas into `GeneratedWorld::landuse` (one `GeoLanduse` per grid
cell; larger areas first, so a park inside a residential area wins). Splat, biome, tree and bush
density follow it. Cells without land use keep the procedural look.

OSM buildings come in two kinds:

- **Small detached houses** (nearly rectangular, up to 220 m², up to 3 floors, no shared wall)
  become `HouseGenerator` houses: the footprint's oriented bounding box (`computeObb`) gives
  position, rotation and an area-preserving width and depth, the door faces the nearest road, the
  style follows the size.
- **Everything else** (row and block buildings, L/U shapes, large or tall buildings) is extruded
  from its **real outline** with `buildFootprintBuilding()` (`procedural/footprint_building.hpp`):
  - walls along every edge with window rows per floor (frame and glass, 8 vertices per window), a plinth that follows
    the slope down to the lowest ground, a string course and a cornice, a front door toward the
    street and shop windows on the ground floor of commercial buildings;
  - **party walls** (an edge that runs along a neighbor's edge, found in `generateWorld`) get no
    windows and end in a vertical gable, so a block of row houses reads as one closed street front;
  - a **pitched roof** from weighted edge offsets (every free edge slopes, party edges stay
    vertical, the largest offset that still gives a simple polygon), with overhang, soffit and
    fascia; or a **flat roof** with parapet (`roof:shape=flat`, high-rises, sheds, large
    industrial and retail halls);
  - materials: painted plaster in eight colors, some clinker brick, concrete for high-rises and
    sheds, stone and steep slate roofs for churches; roofs in slate or clay tiles.

The floor count comes from `building:levels`, else `height` / 3 m, else the building type
(`geoBuildingFloors()`). Footprints under 6 m² and buildings in the water are skipped. Footprint
buildings block vegetation with their exact outline (gardens and courtyards keep their trees).
Interiors are off by default (`geoBuildingInteriors`), because a town has thousands of houses.

```cpp
p.geoBuildings = true;          // default
p.geoLanduse = true;            // default
p.geoBuildingInteriors = false; // default
p.geoFootprintBuildingsOnly = false; // true: every building from its outline
```

Screenshot tool: `--osm file --world-size real --settlements 0 --trees 4000` also writes
`<prefix>_town.png`, a close view of the densest building cluster.

![Synthetic test valley: OSM houses along fixed roads](../images/geo/synthetic_town.png)

Real example, Plauen (Vogtland), 12.115..12.155 E, 50.485..50.505 N: heightmap at zoom 15
(3 m/px) in `geo-data/plauen.png`, OSM features in `geo-data/plauen_osm.json` (5661 buildings,
3367 roads, the Weiße Elster and Mühlgraben, 1120 land-use areas; the raw Overpass response is in
`geo-data/plauen_overpass_raw.json`):

![Plauen overview](../images/geo/plauen_terrain.png)
![Plauen town close-up](../images/geo/plauen_town.png)

Terrain: AWS Terrain Tiles (Mapzen/Tilezen). Map data (c) OpenStreetMap contributors, ODbL.

## Using an imported town in a game

A real town is large: Plauen has 4942 buildings with about 150,000 windows. The pipeline is set up
so that it stays fast:

| Part | What it costs (Plauen, 2.8 × 2.2 km, grid 513) |
| --- | --- |
| `generateWorld` | ~1.4 s (all distance tests use grids; before: 10.7 s) |
| Building meshes | 2.7 M triangles, ~205 MB CPU (windows without sills: 8 vertices each) |
| Collision setup | 6 ms for the colliders, 1 ms for the grid |
| Collision queries | `resolveCircle` ~0.6 µs, 50 m `raycast` ~3 µs |

**Rendering:** stream the world with `world::WorldStreamer` and batch the buildings. Without
batching every house costs up to four draw calls (19,191 building meshes in Plauen), with
batching one per material and chunk (839):

```cpp
world::StreamParams sp;
sp.chunksPerSide = 9;           // ~300 m chunks for a 2.8 km town
sp.batchBuildings = true;       // one mesh per (part, material) and chunk
sp.instancedVegetation = true;  // with WorldGenParams::vegetationVariants > 0
sp.uploadBudgetMs = 2.f;        // spread GPU uploads, no hitches
sp.cacheBytes = 256u << 20;     // returning to a chunk skips the rebuild
```

**Collision:** `generateWorld` fills `GeneratedWorld::buildingColliders`
(`procedural/building_colliders.hpp`): one vertical prism per building, world XZ outline plus
height range. Footprint buildings keep their real outline (an L-shaped building leaves its
courtyard walkable), generator houses get their rotated bounding box. A `BuildingCollisionGrid`
answers the game's queries without touching any triangle:

```cpp
procedural::BuildingCollisionGrid grid;
grid.build(world.buildingColliders);
grid.resolveCircle(player.x, player.z, 0.4f, feetY, headY); // slide along walls
int b = grid.raycast(eye, target, &t);                       // line of sight, camera, bullets
int inside = grid.colliderAt(x, y, z);                       // -1: not in a building
```

The terrain is the heightmap (`GeneratedWorld::heightAt`). One grid per thread: queries share a
small scratch buffer. The colliders are not part of `worldHash()`.

## Limits

- **Scale:** a 7.8 km region in a 200-unit world is about 39 m per world unit. Houses and trees are
  modeled in meters, so they look huge there. For true-to-scale objects, set `worldSize` to the real
  extent (`--world-size real`); keep such areas to a few kilometers (grid cells of a few meters).
- **Resolution:** the grid is resampled to `terrainGrid` (default 129, preview 193). A finer DEM keeps
  more detail only with a larger grid.
- Snow starts at `importedSnowlineMeters` (default 2300 m). Without OSM land use, rock and biomes
  come from slope and climate noise.
- Footprint roofs are hipped or flat: `roof:shape` only chooses between them (gabled, mansard or
  dome shapes are not modeled), and windows sit on a regular grid, not where the real ones are.
- Very curved outlines (round towers) are cleaned to their corners.
- A lake polygon whose DEM area is not flat (a coarse DEM, or a reservoir drawn larger than its water)
  gets a basin with steep edges on the higher side.
- Rivers narrower than about one grid cell are widened to 1.2 cells so the grid can carve them.
