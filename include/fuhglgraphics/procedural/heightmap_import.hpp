#pragma once

/// @file heightmap_import.hpp
/// @brief Geo import, step 1: real elevation data (open DEMs) as the terrain of generateWorld().
///
/// Instead of the noise relief of the Terrain stage, the world uses a heightmap in METERS
/// loaded from open data:
///  - **Gray16**: 16-bit grayscale PNG, sample 0 -> minMeters, 65535 -> maxMeters (the format
///    `tools/geo_prep/fetch_terrarium.py` writes, with a `.json` sidecar holding the range).
///  - **Gray8**: 8-bit grayscale PNG, same mapping (coarse, 256 steps).
///  - **Terrarium**: RGB PNG tiles (AWS / Mapzen terrain tiles): m = R*256 + G + B/256 - 32768.
///  - **TerrainRgb**: RGB PNG (Mapbox Terrain-RGB encoding): m = -10000 + (R*65536 + G*256 + B) * 0.1.
///  - **RawFloat32**: little-endian float32 meters, row-major, `rawWidth * rawHeight` samples
///    (e.g. `gdal_translate -of ENVI -ot Float32`).
///
/// Usage:
/// ```cpp
/// auto hm = std::make_shared<procedural::ImportedHeightmap>();
/// if (!procedural::loadHeightmapFile("zugspitze.png", {}, *hm, &err)) fail(err);
/// procedural::WorldGenParams p = procedural::importedTerrainParams(hm, seed);
/// procedural::GeneratedWorld world = procedural::generateWorld(p);
/// ```
///
/// The pipeline works on a square grid, so a non-square heightmap is center-cropped to a
/// square. Horizontal scale: `WorldGenParams::worldSize` world units span the cropped
/// extent; with `metersPerPixel` known the height scale keeps the real proportions
/// (times `importedVerticalExaggeration`), otherwise `terrainHeight` is the height range.
/// Pure CPU, no GL context, no exceptions.

#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

struct WorldGenParams;

/// @brief How the samples of a heightmap file encode meters.
enum class HeightEncoding { Auto, Gray16, Gray8, Terrarium, TerrainRgb, RawFloat32 };

/// @brief Parses "auto|gray16|gray8|terrarium|terrainrgb|raw32" (false for unknown names).
bool heightEncodingFromName(const std::string& name, HeightEncoding& out);
const char* heightEncodingName(HeightEncoding e);

/// @brief Options of decodeHeightmap()/loadHeightmapFile(). loadHeightmapFile() fills unset
/// values (encoding Auto, range 0/0, metersPerPixel 0, raw size 0) from a sidecar JSON
/// `<file without extension>.json` when one exists:
/// `{"encoding":"gray16","minMeters":712.5,"maxMeters":2962,"metersPerPixel":29.9,
///   "width":0,"height":0,"attribution":"..."}`.
struct HeightmapImportOptions {
    HeightEncoding encoding = HeightEncoding::Auto; ///< Auto: gray PNG -> Gray16/Gray8, RGB PNG -> Terrarium
    float minMeters = 0.f;      ///< Gray16/Gray8: meters of sample 0
    float maxMeters = 0.f;      ///< Gray16/Gray8: meters of the largest sample (min == max: 1 m per step)
    int rawWidth = 0;           ///< RawFloat32: samples per row
    int rawHeight = 0;          ///< RawFloat32: rows
    float metersPerPixel = 0.f; ///< horizontal sample spacing in meters (0 = unknown)
    /// Samples below this are "no data" (voids, -32768 fill values) and get the lowest valid height.
    float noDataBelowMeters = -11000.f;
};

/// @brief A decoded elevation grid in meters.
struct ImportedHeightmap {
    int width = 0;
    int height = 0;
    std::vector<float> meters;  ///< width*height samples, row-major (index = x + width*y), north up
    float metersPerPixel = 0.f; ///< horizontal sample spacing (0 = unknown)
    float minMeters = 0.f;      ///< lowest valid sample
    float maxMeters = 0.f;      ///< highest valid sample
    std::string attribution;    ///< data source / license note from the sidecar (may be empty)

    bool valid() const {
        return width >= 2 && height >= 2 &&
               meters.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    }
    /// @brief Bilinear sample at normalized (u, v) in [0,1] (clamped); u = west->east, v = north->south.
    float sample(float u, float v) const;
};

/// @brief Decodes heightmap bytes (PNG for the image encodings, raw bytes for RawFloat32).
bool decodeHeightmap(const unsigned char* bytes, std::size_t size, const HeightmapImportOptions& options,
                     ImportedHeightmap& out, std::string* error = nullptr);

/// @brief Reads `path` (+ its optional sidecar JSON, see HeightmapImportOptions) and decodes it.
/// A `.r32`/`.f32`/`.raw`/`.bin` file defaults to RawFloat32.
bool loadHeightmapFile(const std::string& path, HeightmapImportOptions options, ImportedHeightmap& out,
                       std::string* error = nullptr);

/// @brief The imported heightmap fitted to the square terrain grid of the pipeline.
struct ImportedTerrainFit {
    int grid = 0;                   ///< grid x grid samples
    std::vector<float> normalized;  ///< grid*grid heights in [0,1], row-major (x + grid*z), z = north->south
    float heightScale = 1.f;        ///< world units of normalized height 1
    float waterLevel = 0.f;         ///< normalized water level (0 = no water)
    float minMeters = 0.f;          ///< meters of normalized 0 (lowest sample of the crop)
    float maxMeters = 0.f;          ///< meters of normalized 1
    float unitsPerMeter = 0.f;      ///< horizontal world units per meter (0 = unknown spacing)
};

/// @brief Center-crops `hm` to a square, resamples it to `grid` x `grid` and normalizes it.
/// `waterMeters`: water surface (sea level) in meters, only used when the crop reaches below it.
/// `fallbackHeight`: height scale when `hm.metersPerPixel` is unknown.
ImportedTerrainFit fitImportedTerrain(const ImportedHeightmap& hm, int grid, float worldSize,
                                      float verticalExaggeration, float waterMeters, float fallbackHeight);

/// @brief Landscape parameters for a world on imported terrain: sets `importedTerrain` and
/// turns off what would reshape the real relief (hydraulic/thermal erosion, terracing,
/// carved rivers, lake basin). Settlements, roads, vegetation and life stay procedural.
WorldGenParams importedTerrainParams(std::shared_ptr<const ImportedHeightmap> heightmap, unsigned seed);

} // namespace fuhglgraphics::procedural
