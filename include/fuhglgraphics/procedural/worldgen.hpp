#pragma once

/// @file worldgen.hpp
/// @brief World generator helper: one parameter struct (WorldGenParams) + one function
/// (generateWorld) that procedurally builds a whole WORLD in one go (Mode::World: landscape +
/// settlement hierarchy city / villages / hamlets on flattened pads, all connected by one G38
/// road network that enters the city through a street gate — see worldPresetParams()), or
/// only a LANDSCAPE (G24 noise heightmap with
/// optional lake basin + rivers, Whittaker climate/biome maps, G38 settlements + organic
/// road network that carves the terrain, scattered G37 eco-driven VegetationGenerator trees
/// that keep off the roads) or a CITY (G27 WFC street/building layout over a ground plate,
/// optional G28 voronoi district plates). Pure CPU, deterministic per seed, no GL: the
/// result is plain data (heightmap, placements, MeshData) that the app attaches to a
/// scene::Scene (upload via Mesh::setMeshData, place via node transforms — see
/// examples/wfc_screenshot for the scene side).

#include "clutter.hpp"
#include "house.hpp"
#include "lifegen.hpp"
#include "lsystem.hpp"
#include "noise.hpp"
#include "era.hpp"
#include "roadgen.hpp"
#include "voronoi.hpp"
#include "wfc.hpp"

#include <fuhglgraphics/water/river.hpp>

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief Version of the world-generation result. A world is identified by (kWorldVersion,
/// WorldGenParams): the same params give the same world only under the same version. Bump it in
/// the SAME change that deliberately re-pins the golden hash in tests/test_worldgen_determinism.cpp
/// (any generator change that alters the world of existing params). Saved params
/// (worldgen_json.hpp) record the version they were written with, so a loader can tell that a
/// stored seed no longer reproduces the world it was made for.
inline constexpr int kWorldVersion = 5; // 2: bridge decks follow both shores, 3: box furniture + bedside table/sofa/toilet, cabins down to 1.9 m walkable, 4: walkable landmarks (hollow rooms + doorways; medieval/antique worlds changed), 5: stairs and upper storeys in manor/school/palace, climbable temple/basilica steps (2026-12-20)

/// @brief Street surface material — selects slab color + uv scale in the generator; the app
/// attaches the matching texture set (asphalt / cobblestone with POM parallax / paving stones /
/// dirt-mud). Wet roads (WorldGenParams::wetRoads) are rendered dark + reflective app-side.
enum class RoadSurface { Asphalt = 0, Cobble = 1, Paving = 2, Dirt = 3 };

/// @brief Parameters of generateWorld(). `mode` switches between Landscape and City;
/// all other members are plain knobs with sensible defaults.
struct GeneratedWorld;
struct ImportedHeightmap;
struct GeoFeatures;

/// @brief Phase 11: the stages of the world-generation pipeline, in execution order. Every
/// stage reads and writes the shared GeneratedWorld; later stages consume what earlier ones
/// produced (climate reads the eroded terrain, settlements read terrain + climate, roads are
/// carved into the terrain, vegetation avoids roads/buildings, life reads everything).
enum class WorldStage {
    Terrain,     ///< heightmap shaping (continents, mountains, lake bed)
    Hydrology,   ///< hydraulic/thermal erosion, terracing, rivers + ponds, flow map
    Climate,     ///< splatmap, temperature/humidity, Whittaker biomes
    Settlements, ///< settlements, cities, organic road network, houses, road props
    Vegetation,  ///< trees, bushes (G37 ecophysiology / C3b prototypes), rocks
    Life,        ///< ground clutter + ambient life zones
    City,        ///< Mode::City: the whole WFC city in one stage
    Done,        ///< sentinel: run every stage
};
const char* worldStageName(WorldStage s);

/// @brief A hook runs right after its stage with the shared world data (read or modify — e.g.
/// add a lake after Hydrology, mark a quarry before Vegetation). Modifications are visible to
/// all later stages; note that stages are not re-run (a heightmap edit after Climate does not
/// recompute the splatmap).
using WorldStageHook = std::function<void(WorldStage stage, GeneratedWorld& world)>;

/// @brief Per-stage timing + cumulative world hash (WorldHash::quantized after the stage):
/// comparing two reports names the first stage where two runs diverged.
struct WorldStageRecord {
    WorldStage stage = WorldStage::Done;
    double ms = 0.0;
    std::uint64_t hash = 0;
};
struct WorldGenReport {
    std::vector<WorldStageRecord> stages;
    double totalMs = 0.0;
    bool cancelled = false; ///< PI-5: stopped by WorldGenParams::cancel before all stages ran
    /// @brief First stage whose hash differs from `other` (Done when equal throughout).
    WorldStage firstDivergence(const WorldGenReport& other) const;
};

/// Every value member is saved by worldgen_json.hpp (worldGenParamsToJson); a NEW value member
/// must be added to the field lists in src/procedural/worldgen_json.cpp, or it silently drops
/// out of saved worlds. Runtime-only members (progress, cancel, stageHooks, importedTerrain,
/// geoFeatures) are not saved.
struct WorldGenParams {
    /// Landscape: terrain + hamlets + roads + vegetation. City: a WFC city on a ground plate.
    /// World: "aus einem Guss" — the landscape pipeline with a settlement hierarchy (cities as
    /// WFC street grids on leveled pads with a street gate, villages and hamlets with
    /// road-facing houses on house pads), one road network over all of them, vegetation and
    /// clutter that keep off every footprint. Start from worldPresetParams(seed).
    enum class Mode { Landscape, City, World };

    Mode mode = Mode::Landscape;  ///< what generateWorld() builds
    unsigned seed = 1;            ///< same seed -> identical world on every platform
    /// Historical scenario (era.hpp): Medieval / Antique apply era rules to every house
    /// (no high-rises, period materials, no modern installations), the road network
    /// (cobbled / Roman paved highways, no lane markings; Asphalt city streets become Cobble
    /// / Paving) and the bridges (no steel). Modern = the default rules, unchanged worlds.
    Era era = Era::Modern;
    bool flatBeams = false; ///< medieval houses: see HalfTimberedParams::flatBeams
    /// Cities get the era's civic buildings (landmarks.hpp eraCivicBuildings: medieval church,
    /// market hall, manors; antique temples, basilica, villa; modern school, shopping hall,
    /// church) on lots near the centre, plus (era != Modern) a city wall; landscape worlds get
    /// a castle (Burg / fort / Schloss) on a hill near the main settlement.
    bool civicBuildings = true;

    // --- shared ---
    float worldSize = 200.f;      ///< X/Z extent of the world in world units (centered at origin)

    // --- landscape (mode == Landscape) ---
    int terrainGrid = 129;        ///< heightmap resolution (grid x grid samples)
    float terrainHeight = 18.f;   ///< height scale in world units (heightmap is stored in [0,1])
    int octaves = 6;              ///< fBm octaves of the height field
    float noiseScale = 0.045f;    ///< noise-space scale per world unit
    float warpStrength = 0.f;     ///< domain-warp strength (0 = off)
    float heightExponent = 0.8f;  ///< contrast shaping of the height field (pow(h, exponent); <1 raises peaks)
    float waterLevel = 0.f;       ///< normalized [0,1] water level; >0 carves a lake basin below it
    float lakeCarve = 0.18f;      ///< basin depth factor for samples below waterLevel
    float lakeRadius = 0.f;       ///< >0: carve a round lake basin of this radius (world units) around the center
    int erosionDroplets = 4000;   ///< hydraulic erosion droplets on the heightmap (0 = off)
    int thermalPasses = 4;        ///< thermal erosion passes (talus-angle relaxation) (0 = off)
    float talus = 0.09f;          ///< thermal talus threshold (normalized height drop per cell; ~35° world slope at default grid/height)
    int treeCount = 120;          ///< scattered G37 vegetation trees (climate-map driven), poisson-disk sampled (0 = off)
    int bushCount = 160;          ///< scattered L-system bushes (0 = off)
    /// C3b: vegetation prototype pools (0 = every tree/bush is a unique mesh, the default).
    /// > 0: trees and bushes share meshes per ecology bucket (temperature x humidity x stand
    /// density / shade) x `vegetationVariants` seed variants — same placement, a fraction of the
    /// memory and generation time, and instanceable. PlacedMesh::prototype indexes
    /// GeneratedWorld::vegetationPrototypes; use GeneratedWorld::meshOf().
    int vegetationVariants = 0;
    /// @brief Share of the trees that are conifers whatever the climate maps say (0 = the climate decides alone).
    float coniferShare = 0.f;
    bool smoothLimbs = false;           ///< see VegetationParams::smoothLimbs
    /// C5: city house pools (0 = every house is a unique mesh, the default; hashes unchanged).
    /// > 0: city houses with the same quantized (style, floors, footprint, climate/wealth bucket)
    /// share one mesh set across up to `cityHouseVariants` seed variants — a fraction of the
    /// memory and generation time. PlacedMesh::housePrototype indexes
    /// GeneratedWorld::housePrototypes; use GeneratedWorld::houseOf(). Per-house variety comes
    /// from a small deterministic tint.
    int cityHouseVariants = 0;
    /// Phase 11b: threads for the parallel parts (vegetation meshes); 0 = auto (<= 8),
    /// 1 = sequential. The result does not depend on it (each job owns its output slot).
    int workerThreads = 0;
    /// Phase 11: stop after this stage (fast previews: terrain only, terrain + climate, ...).
    WorldStage stopAfter = WorldStage::Done;
    /// PI-5: loading bar. Called after each stage with the finished stage and the approximate share
    /// [0,1] of the whole generation that is done (fixed weights per stage, measured on the preset
    /// world with bench_worldgen — a progress estimate, not a time prediction). Runtime-only.
    std::function<void(WorldStage stage, float fraction)> progress;
    /// PI-5: cooperative cancel. Checked between stages: when it reads true after a stage, the
    /// pipeline stops there (like stopAfter), GeneratedWorld::cancelled / WorldGenReport::cancelled
    /// are set. A stage that is running is NOT interrupted. Runtime-only, not serialized.
    const std::atomic<bool>* cancel = nullptr;
    /// Phase 11: hooks called after each stage (runtime-only, not serialized).
    std::vector<WorldStageHook> stageHooks;
    /// Geo import (heightmap_import.hpp): real elevation data instead of the noise relief of
    /// the Terrain stage (Landscape / World mode). The heightmap is center-cropped to a square
    /// and resampled to terrainGrid; worldSize spans the crop. Null = procedural terrain (the
    /// default; worlds and hashes unchanged). Runtime-only, not serialized. Start from
    /// importedTerrainParams() to also switch off erosion / terracing / carved rivers.
    std::shared_ptr<const ImportedHeightmap> importedTerrain;
    /// Height exaggeration of the imported relief (1 = real proportions when metersPerPixel is known).
    float importedVerticalExaggeration = 1.f;
    /// Water surface of the imported terrain in meters (sea level 0); water only where the terrain is lower.
    float importedWaterMeters = 0.f;
    /// Imported terrain: snow starts at this altitude in meters (full snow ~400 m higher) instead
    /// of the relative snowline of the procedural terrain.
    float importedSnowlineMeters = 2300.f;
    /// Geo import step 2 (geo_features.hpp): OpenStreetMap rivers, lakes and roads in the
    /// pixels of `importedTerrain` (ignored without it). Runtime-only, not serialized.
    std::shared_ptr<const GeoFeatures> geoFeatures;
    bool geoRivers = true;        ///< trace + carve the OSM rivers (GeneratedWorld::geoRivers)
    bool geoLakes = true;         ///< flat lake surfaces + basins (GeneratedWorld::geoLakes)
    bool geoRoads = true;         ///< OSM roads as fixed roads of the road network
    /// OSM buildings: small detached houses as HouseGenerator houses, all others extruded from
    /// their real outline (procedural/footprint_building.hpp)
    bool geoBuildings = true;
    /// every OSM building from its real outline (no HouseGenerator houses)
    bool geoFootprintBuildingsOnly = false;
    bool geoLanduse = true;       ///< OSM land use: ground cover, biomes, vegetation density
    /// OSM houses get a real floorplan (interior mesh) — off by default: a town has thousands.
    bool geoBuildingInteriors = false;
    int rockCount = 40;           ///< scattered rocks on steep/rocky splatmask areas (0 = off)
    int grassBlades = 4000;       ///< hint for the app: instanced grass blades over the terrain (scene-side)
    float treeMinDist = 6.f;      ///< min distance between scatter points (poisson disk)
    float season = 0.f;           ///< [0,1] 0 = summer .. 1 = late autumn (G37 leaf colors of trees/shrubs)

    // --- landscape shape shaping: spline-mapped noise layers + terracing ---
    float contOcean = 0.40f;      ///< continentalness spline knot: below = deep ocean (h -> 0)
    float contCoast = 0.45f;      ///< knot: coast band up to here (low h)
    float contPlains = 0.70f;     ///< knot: plains up to here, above rises steeply to mountains
    float erosionScale = 0.011f;  ///< noise scale of the erosion map (high value = smooth: meadows/lakes)
    float pvScale = 0.06f;        ///< noise scale of the peaks&valleys detail layer
    float pvWeight = 0.16f;       ///< weight of the peaks&valleys layer (normalized height)
    int terraceSteps = 0;         ///< >0: terrace (quantize) high terrain into steps (0 = off)
    float terraceStrength = 0.65f; ///< terracing blend strength on high terrain

    // --- hydrology: rivers carved by gradient descent from mountain sources ---
    int riverCount = 10;          ///< number of rivers (0 = off); sources at h >= riverSourceMinH
    float riverSourceMinH = 0.55f; ///< min normalized height of a river source cell
    float riverDepth = 0.05f;     ///< riverbed carve depth (normalized) at the channel center
    float riverWidth = 1.6f;      ///< riverbed half-width in grid cells

    // --- climate / biomes (Whittaker lookup over temperature + humidity) ---
    bool climateMaps = true;      ///< compute temperature/humidity/biome maps (landscape)
    float tempNoiseScale = 0.008f;    ///< noise scale of the temperature variation layer
    float humidityNoiseScale = 0.013f; ///< noise scale of the humidity layer
    float lapseRate = 0.5f;       ///< temperature drop per normalized altitude (mountains are cold)
    float humidityRiverBoost = 0.5f;  ///< humidity boost along flow channels (rivers)

    // --- settlements & road network (landscape; the closed world loop: terrain+climate pick
    //     the settlement sites, the sites generate the G38 road network, the roads carve the
    //     terrain and the vegetation avoids them) ---
    int settlementCount = 3;      ///< hamlets placed by terrain+climate suitability (0 = off)
    int housesPerSettlement = 7;  ///< houses per settlement (land in GeneratedWorld::buildings)
    float settlementMinDist = 26.f; ///< min distance between settlement centers (world units)
    RoadGenParams roads;          ///< G38 road network: A* costs, hierarchy, widths, carving, props

    // --- world composition (mode == World): settlement hierarchy on one terrain. Cities reuse
    //     the city knobs below (cityGrid, cellSize, houseStyle, roadSurface, ...); villages and
    //     hamlets (settlementCount) use the HouseGenerator village/town styles ---
    int cityCount = 1;            ///< WFC cities on leveled pads (0 = none); placed on flat land near water
    int villageCount = 3;         ///< villages (larger than hamlets, highway hubs, partly town houses)
    int housesPerVillage = 14;    ///< houses per village (road-facing, on their own leveled pads)
    float cityPadBlend = 14.f;    ///< soft blend ring (world units) between the city plateau and the terrain
    float citySiteMargin = 10.f;  ///< min distance (world units) of the city pad blend ring to the world border

    // --- ambient life (landscape): causal clutter scatter + life zones + shared wind ---
    int clutterCount = 1200;      ///< max G39a clutter items, causally scattered (0 = off)
    ClutterGenParams clutterParams; ///< nested G39a knobs (per-kind budgets, cluster mask)
    bool lifeZones = true;        ///< derive G39b LifeZone descriptors (birds/fish/insects/...)
    WindFieldParams wind;         ///< shared 3D wind field — echoed in the result; the app mirrors
                                  ///< the same formula in the vertex shader (grass/trees sway)

    // --- city (mode == City) ---
    int cityGrid = 12;            ///< WFC cells per side
    float cellSize = 8.f;         ///< world size of one city cell
    float buildingHeight = 6.f;   ///< base wall height of placed houses (scaled per houseStyle, jittered per block)
    float houseFootprint = 0.62f; ///< house footprint as a fraction of the cell
    HouseStyle houseStyle = HouseStyle::Town; ///< architectural style of the houses
    int blocksPerDistrict = 0;    ///< >0: extrude this many voronoi district plates under the city
    float parkFraction = 0.12f;   ///< fraction of interior block cells turned into parks (lawn + bushes)
    int parkBushesPerPlaza = 3;   ///< bushes scattered on each park cell
    int maxBacktracks = 20000;    ///< WFC solver backtrack budget
    RoadSurface roadSurface = RoadSurface::Asphalt; ///< street slab material (texture app-side)
    float roadIrregularity = 0.06f; ///< edge jitter of the road slabs in world units (0 = straight)
    float roadDamage = 0.35f;     ///< probability of a pothole (dark patch) per street cell
    bool wetRoads = false;        ///< wet streets: render with low roughness + reflections
    bool allowPathCuts = false;   ///< false (default): plaza tiles are dropped and road fragments
                                  ///< outside the largest connected component become blocks, so
                                  ///< paths/parks never interrupt the streets; true: any valid WFC
                                  ///< solve is accepted (plaza tiles allowed, roads may fragment)
};

/// @brief Landscape biome from the Whittaker-style 2D lookup over (temperature, humidity)
/// with shore / slope / altitude overrides. Stored per cell in GeneratedWorld::biome.
enum class Biome : unsigned char {
    Ocean = 0, Shore, Desert, Grassland, Forest, Jungle, Taiga, Tundra, Rock, Snow
};

/// @brief Whittaker-style biome lookup over (temperature, humidity) only (no terrain
/// overrides). Shared by the landscape climate maps and the city generators, which feed the
/// Biome cast into BuildingContext::biome for the HouseGenerator material rules.
Biome biomeFromClimate(float temperature, float humidity);

/// @brief Rank of a settlement in the world hierarchy (Mode::World; landscape mode only
/// produces hamlets).
enum class SettlementKind : unsigned char { Hamlet = 0, Village = 1, City = 2 };

/// @brief One settlement placed in the landscape by terrain+climate suitability.
/// Hamlet/village houses are a contiguous range in GeneratedWorld::buildings; a city's
/// layout + houses live in GeneratedWorld::cities[city]. The center (city: the street gate)
/// is a road hub of the network.
struct Settlement {
    fuhgl::math::Vec2 center{0.f, 0.f}; ///< world XZ of the village center (road hub)
    float radius = 8.f;                 ///< house scatter radius around the center (city: half diagonal)
    float importance = 0.5f;            ///< [0,1] — drives the road class (highway hub or not)
    int biome = -1;                     ///< Biome cast at the center
    std::size_t firstHouse = 0;         ///< house range [firstHouse, firstHouse+houseCount)
    std::size_t houseCount = 0;         ///< into GeneratedWorld::buildings
    SettlementKind kind = SettlementKind::Hamlet; ///< hierarchy rank
    int city = -1;                      ///< kind == City: index into GeneratedWorld::cities
    fuhgl::math::Vec2 roadHub{0.f, 0.f}; ///< where the road network ends (center; city: outside the gate)
};


/// @brief One placed mesh: local-space MeshData + a world placement (position / rotY / scale)
/// + a tint. Attach as a scene node (translation/rotation/scale) with the mesh uploaded.
struct PlacedMesh {
    fuhgl::render::MeshData mesh;          ///< local-space triangle data (11 floats/vertex)
    fuhgl::render::MeshData roofMesh;      ///< optional roof part (city houses) — own MeshEntry, e.g. shingle texture
    fuhgl::render::MeshData detailMesh;    ///< optional details (city houses: door/window frames, shutters, chimney, bay) — own MeshEntry, plain vertex colors
    fuhgl::render::MeshData glassMesh;     ///< optional window glass (city houses) — own MeshEntry with a reflective material
    fuhgl::render::MeshData interiorMesh;  ///< optional interior of houses with a real floorplan (inner walls, slabs, stairs, furniture) — own MeshEntry
    fuhgl::render::MeshData doorMesh;      ///< optional hinged door leaves (houses with a real floorplan) — own MeshEntry so the app can animate them
    int roofType = 0;                      ///< city houses: cast of procedural::RoofType (0 gable, 1 lean-to, 2 hipped, 3 flat, 4 gambrel)
    int facade = 0;                        ///< houses: cast of procedural::FacadeMaterial (0 brick, 1 plaster, 2 stone, 3 wood, 4 adobe, 5 concrete) — texture choice app-side
    int roofMaterial = 0;                  ///< houses: cast of procedural::RoofMaterial (0 clay tiles, 1 slate, 2 wood shingles, 3 thatch, 4 metal, 5 membrane)
    fuhgl::math::Vec3 position{0.f, 0.f, 0.f}; ///< world position
    float rotY = 0.f;                      ///< rotation around +Y in radians
    float scale = 1.f;
    int housePrototype = -1; ///< C5: index into GeneratedWorld::housePrototypes (all six house meshes then empty), -1 = own meshes
    int prototype = -1; ///< C3b: index into GeneratedWorld::vegetationPrototypes (mesh then empty), -1 = own mesh
    fuhgl::math::Vec3 tint{1.f, 1.f, 1.f}; ///< multiplies the vertex colors
};

/// @brief A WFC city embedded in a Mode::World landscape. All meshes and placements are in
/// CITY-LOCAL coordinates (centered at the origin, ground top at y = 0) — attach them under
/// one parent node translated to `origin`, exactly like a Mode::City result. The terrain
/// under the city is leveled to origin.y (plus a soft blend ring), so the plate sits flush.
struct PlacedCity {
    fuhgl::math::Vec3 origin{0.f, 0.f, 0.f}; ///< world position of the city-local origin (plateau top)
    float halfExtent = 0.f;                  ///< half side of the square city plate (world units)
    int grid = 0;                            ///< WFC cells per side
    float cellSize = 0.f;                    ///< world size of one cell
    std::vector<WfcCell> cells;              ///< grid*grid placements incl. the opened gate streets
    std::vector<WfcTile> tiles;              ///< tile set (cells[].tile indexes into it)
    std::vector<int> gateCells;              ///< border cells whose street leaves the city (road gate)
    std::vector<fuhgl::math::Vec2> gates;    ///< world XZ where the G38 road meets each gate
    fuhgl::render::MeshData ground;          ///< base plate (top at y = 0)
    fuhgl::render::MeshData roads;           ///< street slabs incl. the gate aprons (textured mesh)
    fuhgl::render::MeshData pavements;       ///< sidewalks, lots, park lawns
    fuhgl::render::MeshData districts;       ///< voronoi district plates (blocksPerDistrict > 0)
    std::vector<PlacedMesh> buildings;       ///< city houses (street-facing), city-local
    std::vector<PlacedMesh> bushes;          ///< park greenery, city-local
    std::vector<PlacedMesh> landmarks;       ///< era landmark (church / temple; mesh = masonry, roofMesh, detailMesh), city-local
    fuhgl::render::MeshData walls;           ///< era city wall + towers (vertex colors), city-local
    int parkCellCount = 0;
    RoadSurface roadSurface = RoadSurface::Asphalt;
    bool wetRoads = false;
};

/// @brief A lake of the geo import: flat water surface over a carved basin.
struct GeoLakeSurface {
    std::string name;
    float level = 0.f;                       ///< water surface (world y)
    std::vector<fuhgl::math::Vec2> ring;     ///< shoreline (world XZ, CCW, clipped to the world)
    /// Surface triangles (MeshData layout of the flowing-water pass: color = flow velocity 0,
    /// uv.x = foam 0, uv.y = water depth) — draw with a water::FlowWaterItem / FlowWaterComponent.
    fuhgl::render::MeshData surface;
};

/// @brief Result of generateWorld(): plain CPU data, no GL objects.
struct GeneratedWorld {
    WorldGenParams::Mode mode = WorldGenParams::Mode::Landscape;
    unsigned seed = 0;
    bool cancelled = false; ///< PI-5: generation stopped early by WorldGenParams::cancel (not part of worldHash)

    // --- landscape terrain (mode == Landscape) ---
    std::vector<float> heightmap;          ///< gridW*gridH samples, row-major (index = x + gridW*z), [0,1]
    int gridW = 0, gridH = 0;              ///< heightmap resolution
    float sizeX = 0.f, sizeZ = 0.f;        ///< world extent (terrain centered at the origin)
    float heightScale = 1.f;               ///< world-unit height = sample * heightScale
    float waterLevelWorld = 0.f;           ///< waterLevel * heightScale (0 = no lake)

    /// @brief World-space terrain height at (x, z): bilinear heightmap sample * heightScale,
    /// clamped to the terrain rect. Matches scene::TerrainComponent::heightAt semantics.
    float heightAt(float x, float z) const;

    // --- city layout (mode == City) ---
    std::vector<WfcCell> cells;            ///< cityW*cityH WFC placements, row-major (x + cityW*z)
    std::vector<WfcTile> tiles;            ///< tile set used (WfcCell::tile indexes into this)
    int cityW = 0, cityH = 0;              ///< WFC grid size
    float cityCellSize = 0.f;              ///< world size of one cell
    fuhgl::render::MeshData cityGround;    ///< base plate under the whole city (top at y = 0)
    fuhgl::render::MeshData roads;         ///< street slabs only (irregular edges, chosen surface,
                                           ///< pothole patches) — the textured mesh, app attaches the
                                           ///< road texture set (cobble gets POM) + wet material here
    fuhgl::render::MeshData pavements;     ///< sidewalk underlay + lot plates + park lawn slabs (plain vertex colors)
    fuhgl::render::MeshData districts;     ///< voronoi district plates (empty when blocksPerDistrict == 0)
    RoadSurface roadSurface = RoadSurface::Asphalt; ///< echo of WorldGenParams::roadSurface (texture choice)
    bool wetRoads = false;                 ///< echo of WorldGenParams::wetRoads
    Era era = Era::Modern;                 ///< echo of WorldGenParams::era (terrainAlbedoAt tints the ground by it)

    // --- placed objects ---
    std::vector<PlacedMesh> trees;         ///< landscape: G37 vegetation trees (branches+leaves merged; species/crown from the site environment)
    std::vector<PlacedMesh> bushes;        ///< G37 multi-stem shrubs (landscape: grassland, forest edges, understory, road rims; city: parks)
    std::vector<fuhgl::render::MeshData> vegetationPrototypes; ///< C3b shared tree/bush meshes (WorldGenParams::vegetationVariants)
    std::vector<std::uint8_t> vegetationNeedles; ///< per prototype: 1 = bears needles
    /// @brief The local-space mesh of a placed mesh (its own, or its shared prototype).
    const fuhgl::render::MeshData& meshOf(const PlacedMesh& pm) const {
        return pm.prototype >= 0 && pm.prototype < static_cast<int>(vegetationPrototypes.size())
                   ? vegetationPrototypes[static_cast<std::size_t>(pm.prototype)]
                   : pm.mesh;
    }
    /// @brief C5 shared house mesh sets (WorldGenParams::cityHouseVariants); city houses of all
    /// cities of this world index into it (position/rotation/tint stay per house).
    std::vector<PlacedMesh> housePrototypes;
    /// @brief The mesh set of a placed house: its own, or its shared prototype (C5). Use this
    /// for `mesh/roofMesh/detailMesh/glassMesh/interiorMesh/doorMesh`; placement stays on `pm`.
    const PlacedMesh& houseOf(const PlacedMesh& pm) const {
        return pm.housePrototype >= 0 && pm.housePrototype < static_cast<int>(housePrototypes.size())
                   ? housePrototypes[static_cast<std::size_t>(pm.housePrototype)]
                   : pm;
    }
    std::vector<PlacedMesh> rocks;         ///< landscape: scattered rocks (splatmap rock/slope)
    std::vector<PlacedMesh> buildings;     ///< city: one procedural house per non-park "block" cell (mesh = walls+door+windows, roofMesh = gabled roof)
    /// @brief City mode: the civic buildings (WorldGenParams::civicBuildings; church / temple /
    /// market hall / manor / school, PlacedMesh::roofType = CivicKind) on lots near the centre
    /// (mesh = masonry, roofMesh = roof, detailMesh = ornaments/windows/doors; vertex colors).
    std::vector<PlacedMesh> landmarks;
    /// @brief City mode, era != Modern: city wall with towers and gate towers (vertex colors).
    fuhgl::render::MeshData cityWalls;
    int parkCellCount = 0;                 ///< city: number of cells turned into parks (plaza + converted blocks)

    // --- landscape splatmap (mode == Landscape) ---
    /// @brief gridW*gridH RGBA weights per cell: R = grass, G = rock (slope band relative to the
    /// steepest slope in the terrain), B = sand (shore + flow channels from the hydraulic
    /// erosion), A = snow (altitude). Upload as a texture and use as the terrain albedo/splat map.
    std::vector<unsigned char> splatmap;
    /// @brief Flow accumulation of the hydraulic erosion + carved rivers (normalized [0,1]) —
    /// riverbeds/wet areas.
    std::vector<float> flowmap;
    /// @brief gridW*gridH temperature in [0,1]: latitude (equator at the center) + low-freq
    /// noise - altitude * WorldGenParams::lapseRate. Landscape only.
    std::vector<float> temperature;
    /// @brief gridW*gridH humidity in [0,1]: low-freq noise + boost near water + along rivers.
    /// Landscape only.
    std::vector<float> humidity;
    /// @brief gridW*gridH Biome cast per cell (Whittaker lookup over temperature/humidity with
    /// shore/slope/altitude overrides). Landscape only.
    std::vector<unsigned char> biome;
    /// @brief gridW*gridH pond mask: 1 = mountain-lake cell (a river sink filled to its spill
    /// point). Render as wet mud / place small water discs app-side. Landscape only.
    std::vector<unsigned char> pondMask;
    /// @brief Geo import: gridW*gridH, 1 = river or lake water of the OSM features (above the
    /// global water level). Empty without geo features.
    std::vector<unsigned char> waterMask;
    /// @brief Geo import: the OSM rivers (course, hydraulics, flowing-water ribbon `surface`).
    std::vector<fuhglgraphics::water::River> geoRivers;
    /// @brief Geo import: the OSM lakes.
    std::vector<GeoLakeSurface> geoLakes;
    /// @brief Geo import: gridW*gridH GeoLanduse codes (geo_features.hpp) from the OSM land
    /// use; drives splatmap, biomes and the vegetation density. Empty without land-use data.
    std::vector<unsigned char> landuse;

    // --- landscape settlements & roads (mode == Landscape, settlementCount > 0) ---
    std::vector<Settlement> settlements; ///< placed settlements (hamlet/village houses are in `buildings`)
    std::vector<PlacedCity> cities;      ///< Mode::World: WFC cities on leveled pads (city-local meshes)
    /// @brief Landscape road surface ribbons (G38 extruded profiles; `roads` is shared with
    /// the city street slabs — in landscape mode it holds only the organic road meshes).
    fuhgl::render::MeshData bridges;      ///< bridge decks + posts over water (empty when no bridge)
    std::vector<PlacedMesh> roadProps;    ///< milestones, lanterns, way signs, guard walls
    /// @brief gridW*gridH [0,1] road mask with noise-frayed edges — terrain-shader edge
    /// blending + scatter suppression (vegetation keeps off the road, weeds at the rim).
    std::vector<float> roadMask;
    /// @brief gridW*gridH [0,1] wheel-rut mask (country roads/trails) — the shader darkens
    /// these and lowers roughness so puddles form in the ruts after rain.
    std::vector<float> rutMask;
    /// @brief gridW*gridH bridge-over-water cells (place a water-crossing marker app-side).
    std::vector<unsigned char> bridgeMask;
    /// @brief Road mask value from which a cell counts as carriageway: the vegetation and
    /// rock scatter then refuses it outright (not just a reduced density), so no tree or
    /// rock ever sits on the road. The vegetation tests assert exactly this limit.
    static constexpr float kVegetationRoadMaskLimit = 0.7f;
    /// @brief gridW*gridH world-unit distance to the nearest road centerline — creatures
    /// use it as fast routes through rough terrain (see roadDistanceAt).
    std::vector<float> roadDistance;

    /// @brief World-unit distance to the nearest road at (x, z) (bilinear sample of
    /// roadDistance); ~1e9 when the world has no roads. Landscape only.
    float roadDistanceAt(float x, float z) const;

    // --- ambient life (mode == Landscape) ---
    /// @brief G39a causal clutter: kind + local mesh + placement (rockfall at cliff feet,
    /// riverbed pebbles/driftwood/reeds, litter under trees, building/road-edge clutter).
    std::vector<ClutterItem> clutter;
    /// @brief G39b life zones derived from the world data (bird flock over the lake, fish
    /// school in the strongest river, insect swarm over meadow/forest, fireflies in wet
    /// forest, ambient particles per dominant biome) — the app spawns GPU particles /
    /// instanced critters here and drives them with the G39b CPU sims + the wind field.
    std::vector<LifeZone> lifeZones;
    WindFieldParams windParams;   ///< echo of WorldGenParams::wind (app-side vertex-shader wind)
};

/// @brief City tile set for the WFC solver: edge tags "r" = road, "s" = lot/sidewalk edge
/// (also the border tag, so the city ring is closed by blocks), "p" = plaza. Names:
/// "block" (building lot), "plaza", "streetH"/"streetV", "cross", "tE" (T junction, road
/// to E/S/W), "endE" (dead end to E) and "cornerES" (L-bend E<->S) — rotations cover the
/// symmetric variants.
std::vector<WfcTile> makeCityTiles();

/// @brief True when all road tiles (tags containing "r") of a solved WFC grid form at most one
/// connected component through shared "r" edges — i.e. no path/park interrupts the streets.
bool wfcRoadsConnected(const std::vector<WfcCell>& cells, const std::vector<WfcTile>& tiles,
                       int gridW, int gridH);

/// @brief Slab color + uv scale per road surface; wet roads are darker (the app renders them
/// with low roughness + reflections).
void roadSurfaceStyle(RoadSurface s, bool wet, fuhgl::math::Vec3& color, float& uvScale);

/// @brief Generates a whole world from `params` (landscape, city or the composed world, see
/// WorldGenParams::mode). Deterministic per seed; pure CPU, no GL.
GeneratedWorld generateWorld(const WorldGenParams& params);
/// @brief Same, and fills `report` with per-stage timing + hashes (the hashing costs extra time).
GeneratedWorld generateWorld(const WorldGenParams& params, WorldGenReport* report);

/// @brief Determinism fingerprint of a generated world (phase 17: same seed + params => same
/// hash). `exact` hashes the bit patterns (same binary/platform), `quantized` rounds every float
/// to `quantum` first (tolerates last-bit libm/compiler differences, still catches any real
/// divergence such as a moved tree or another road). `parts` gives one hash per pipeline stage,
/// so a mismatch names the stage that diverged.
struct WorldHash {
    std::uint64_t exact = 0;
    std::uint64_t quantized = 0;
    std::vector<std::pair<std::string, std::uint64_t>> parts; ///< stage -> quantized hash
    std::string hex() const; ///< 16 hex chars of `quantized`
};
WorldHash worldHash(const GeneratedWorld& world, float quantum = 1e-3f);

/// @brief Ready-made Mode::World parameters for an ad-hoc world "aus einem Guss": a 380 m
/// terrain with lake + rivers, one city (8x8 WFC cells), three villages, four hamlets, one
/// road network, lush vegetation and clutter. Tweak any member afterwards.
WorldGenParams worldPresetParams(unsigned seed = 1);

/// @brief Opens a street gate in a solved city grid: from the border cell at index `along`
/// (0..grid-1, nearest feasible position is used) on `side` (0 = +x, 1 = +z, 2 = -x, 3 = -z)
/// the block cells up to the first road cell become a straight street, and that road cell is
/// upgraded to the tile with the extra "r" edge (end -> street, street -> T, T -> cross,
/// end -> corner). Returns the gate border cell index (x + grid*z) or -1 when no position
/// on that side can be connected. The gate edge is the only "r" edge facing the border.
int openCityGate(std::vector<WfcCell>& cells, const std::vector<WfcTile>& tiles, int grid,
                 int side, int along);

} // namespace fuhglgraphics::procedural
