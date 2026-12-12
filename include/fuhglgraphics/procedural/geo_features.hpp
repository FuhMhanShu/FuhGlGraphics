#pragma once

/// @file geo_features.hpp
/// @brief Geo import, step 2: rivers, lakes and roads from OpenStreetMap on imported terrain.
///
/// `tools/geo_prep/fetch_osm.py` writes the features of a heightmap's area as JSON in
/// HEIGHTMAP PIXEL coordinates (x = column, y = row, sample centers at integers), so the
/// engine needs no map projection:
///
/// ```json
/// {"format":"fuhgl-geo-features","version":1,"coordinates":"heightmap-pixels",
///  "heightmapWidth":933,"heightmapHeight":795,"attribution":"(c) OpenStreetMap contributors, ODbL",
///  "rivers":[{"waterway":"river","name":"Loisach","width":0,"tunnel":false,"points":[[x,y],...]}],
///  "lakes":[{"name":"Riessersee","rings":[[[x,y],...]]}],
///  "roads":[{"highway":"primary","name":"","bridge":false,"tunnel":false,"layer":0,"width":0,
///            "lanes":2,"footway":"","points":[[x,y],...]}]}
/// ```
///
/// With `WorldGenParams::geoFeatures` set (and `importedTerrain`), generateWorld():
///  - **Hydrology:** traces every river along its OSM course (OSM draws waterways in flow
///    direction): the water surface follows the terrain but never rises, width from the
///    `width` tag or the waterway class; the bed is carved with water::RiverCarver and the
///    flowing-water ribbon is built (GeneratedWorld::geoRivers). Lakes get a flat surface at
///    the measured shore level, a carved basin and a surface mesh (GeneratedWorld::geoLakes).
///    Both mark GeneratedWorld::waterMask (and the flow map), which settlements, roads,
///    biomes and vegetation respect.
///  - **Settlements:** every road (except tunnels and sidewalks) becomes a RoadGenerator
///    FixedRoad: kept as drawn, OSM `bridge` ways become bridge decks, the class follows the
///    `highway` tag. Procedural roads of the settlements merge into this network.
///
/// The OSM data is (c) OpenStreetMap contributors, ODbL: credit it when you publish results.

#include "roadgen.hpp"

#include <fuhgl/math.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

struct ImportedHeightmap;
struct GeneratedWorld;

/// @brief A line feature (waterway or road) in heightmap pixels.
struct GeoLine {
    std::string type;          ///< OSM waterway / highway value ("river", "primary", ...)
    std::string name;
    std::string footway;       ///< roads: OSM footway tag ("sidewalk", "crossing", ...)
    std::string surface;       ///< roads: OSM surface tag ("asphalt", "gravel", ...; empty = unknown)
    float widthMeters = 0.f;   ///< OSM width tag (0 = unknown)
    bool bridge = false;
    bool tunnel = false;
    int layer = 0;
    int lanes = 0;
    std::vector<fuhgl::math::Vec2> points;
};

/// @brief An area feature (lake, land use) in heightmap pixels: outer rings only.
struct GeoArea {
    std::string name;
    std::string kind;          ///< land use: forest, scrub, meadow, farmland, built, rock, glacier, wetland
    std::vector<std::vector<fuhgl::math::Vec2>> rings;
};

/// @brief A building footprint in heightmap pixels.
struct GeoBuilding {
    std::string type;          ///< OSM building value ("house", "apartments", "yes", ...)
    std::string name;
    std::string roofShape;     ///< OSM roof:shape ("gabled", "hipped", "flat", ...; may be empty)
    int levels = 0;            ///< building:levels (0 = unknown)
    float heightMeters = 0.f;  ///< height (0 = unknown)
    std::vector<fuhgl::math::Vec2> ring; ///< outer ring
};

/// @brief Land-use class per terrain cell (GeneratedWorld::landuse).
enum class GeoLanduse : unsigned char { None = 0, Forest, Scrub, Meadow, Farmland, Built, Rock, Glacier, Wetland };
/// @brief Parses a land-use kind name ("forest", ...); None for unknown names.
GeoLanduse geoLanduseFromName(const std::string& kind);

/// @brief The OSM features of one heightmap.
struct GeoFeatures {
    int heightmapWidth = 0;    ///< size of the heightmap the pixels refer to (0 = unknown)
    int heightmapHeight = 0;
    std::vector<GeoLine> rivers;
    std::vector<GeoArea> lakes;
    std::vector<GeoLine> roads;
    std::vector<GeoBuilding> buildings;
    std::vector<GeoArea> landuse;
    std::string attribution;
};

/// @brief Parses the JSON text written by fetch_osm.py.
bool parseGeoFeatures(const std::string& json, GeoFeatures& out, std::string* error = nullptr);
/// @brief Reads and parses a features file.
bool loadGeoFeatures(const std::string& path, GeoFeatures& out, std::string* error = nullptr);

/// @brief Road class of an OSM highway value: motorway/trunk/primary/secondary (+ _link) ->
/// Highway, tertiary/unclassified/residential/living_street/service/track/road -> Country,
/// everything else (path, footway, cycleway, bridleway, steps, ...) -> Trail.
RoadClass roadClassOfHighway(const std::string& highway);
/// @brief True for OSM ways that are not drawn as roads: tunnels, sidewalks/crossings
/// (the carriageway already carries them), steps, and non-road highway values.
bool skipGeoRoad(const GeoLine& road);

/// @brief True if an OSM road is paved: from `surface`, else from the highway type (tracks,
/// paths and bridleways are unpaved, everything else is paved).
bool geoRoadPaved(const GeoLine& road);

/// @brief Road width in meters: OSM `width`, else `lanes` x 3 m, else a default per highway type
/// (residential 5.5 m, service 3.5 m, footway 2 m, ...). Clamped to 1..25 m.
float geoRoadWidthMeters(const GeoLine& road);
/// @brief Typical surface width in meters of an OSM waterway class (river 20, canal 10,
/// stream 4, brook 2.5, ditch/drain 1.5) when the way carries no width tag.
float defaultWaterwayWidth(const std::string& waterway);

/// @brief World XZ of a heightmap pixel for a terrain built by fitImportedTerrain() from `hm`
/// with `worldSize` (center-cropped square, x = west->east, z = north->south).
fuhgl::math::Vec2 importedPixelToWorld(const ImportedHeightmap& hm, float worldSize, fuhgl::math::Vec2 pixel);

/// @brief Splits a world polyline at the square [-half, half]^2: returns the pieces inside
/// (segments crossing the border are cut at it). `flags` (optional, aligned) are carried
/// along; the cut points take the flag of the inside point.
std::vector<std::vector<fuhgl::math::Vec2>> clipPolylineToSquare(const std::vector<fuhgl::math::Vec2>& line,
                                                                 float half,
                                                                 const std::vector<char>* flags = nullptr,
                                                                 std::vector<std::vector<char>>* outFlags = nullptr);

/// @brief Hydrology part of the geo import (called by generateWorld() after the Hydrology
/// stage's own steps): lakes (flat surface at the shore level, carved basin, surface mesh) and
/// rivers (OSM course, monotone surface, carved bed, flowing-water ribbon) into `w`
/// (heightmap, flowmap, pondMask, waterMask, geoRivers, geoLakes). `unitsPerMeter` converts
/// the meter-based widths/depths (0 = 1).
void applyGeoWater(const GeoFeatures& features, const ImportedHeightmap& hm, float unitsPerMeter,
                   GeneratedWorld& w);

/// @brief Rasterizes the land-use areas into `w.landuse` (gridW*gridH GeoLanduse codes; later
/// areas win, so small areas drawn inside large ones keep their class).
void applyGeoLanduse(const GeoFeatures& features, const ImportedHeightmap& hm, GeneratedWorld& w);

/// @brief Storeys of an OSM building: building:levels, else height / 3 m, else a default per
/// building type (house 2, apartments 4, garage/shed 1, ...). Clamped to 1..40.
int geoBuildingFloors(const GeoBuilding& b);

/// @brief The OSM roads as RoadGenerator FixedRoads in world coordinates (clipped to the
/// world square, tunnels/sidewalks skipped, bridge flags from the OSM `bridge` tag).
std::vector<FixedRoad> geoFixedRoads(const GeoFeatures& features, const ImportedHeightmap& hm, float worldSize);

} // namespace fuhglgraphics::procedural
