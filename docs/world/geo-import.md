# Geo import: real terrain from open elevation data

`procedural/heightmap_import.hpp` lets `generateWorld()` use a measured heightmap (open DEM data)
instead of the noise relief of the Terrain stage. Settlements, roads, vegetation and life stay
procedural and are built on the real terrain.

![Wetterstein / Zugspitze from open elevation data, procedural hamlets and paths on top](../images/geo/zugspitze_terrain.png)

<sub>Wetterstein range with the Zugspitze (bbox 10.93..11.05 E, 47.38..47.45 N, zoom 13, ~13 m per pixel,
961..2954 m). Command below. Elevation data: Terrain Tiles (AWS Open Data, Mapzen/Tilezen), see
[attribution](https://github.com/tilezen/joerd/blob/master/docs/attribution.md).</sub>

This is step 1 of the geo import (elevation only). Planned next steps: rivers, lakes, roads,
land use and building footprints from OpenStreetMap.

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

## Limits

- **Scale:** a 7.8 km region in a 200-unit world is about 39 m per world unit. Houses and trees are
  modeled in meters, so they look huge there. For true-to-scale objects, set `worldSize` close to the
  real extent and use the streamer for large areas.
- **Resolution:** the grid is resampled to `terrainGrid` (default 129, preview 193). A finer DEM keeps
  more detail only with a larger grid.
- Snow, rock and biomes are still derived from the normalized height and slope, not from the real
  altitude or land use.
