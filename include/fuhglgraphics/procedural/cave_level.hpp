#pragma once

/// @file cave_level.hpp
/// @brief PA-1c: natural cave levels. Chambers on different floor levels, joined
/// by winding ramp tunnels, are carved from one signed distance field (smooth
/// unions, 3D noise, terraces, floor hollows, grown rock pillars) and meshed with
/// marching cubes, so the rock looks grown rather than built. On top: wet, slick
/// floors, puddles in the hollows (pools in pool chambers), glossy boulders and
/// pebbles, stalagmites (stalactites with a closed ceiling), period light props
/// and a few containers. CPU only, no GL, no engine/ECS types.
///
/// PA-3d (optional): an underground stream carved into the floor, fed by a
/// waterfall at a spring and falling in cascades through the tunnels into an end
/// pool; crystal grottos and glowing fungi (with colored lights); drip spots and
/// fog banks as data for particle / volumetric effects.
///
/// Atmosphere (optional, generator version 3): skylight shafts through holes in a closed
/// ceiling, dust and spore clouds, caustic patches on walls near water, extra
/// dripstone columns and scree heaps. One dial (`atmosphere`) raises all of them
/// at once; every part can also be set alone. The data is turned into particle
/// emitters and fog settings by `world::caveAtmosphere()`.
///
/// Mines (optional, generator version 4): a share of the tunnels (`mineShare`) becomes
/// a mine gallery with a rectangular cross section and a flat floor, wooden support
/// frames, rails with sleepers, mine carts, storage niches in the walls and a few
/// cave-ins. The wood and iron are two extra meshes (`timber`, `iron`).
///
/// Conventions: meters, Y up. All meshes are world-space, indexed and
/// vertex-colored (strata, damp streaks, moss, wet darkening and crevice
/// occlusion are baked into the colors). Suggested PBR values per mesh are in
/// CaveLevel::materials. Props are placements (see dungeon_level.hpp).

#include "dungeon_level.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

inline constexpr unsigned kCaveLevelGeneratorVersion = 5;

/// Stable order; append only.
enum class CaveChamberType { Entrance = 0, Exit, Grotto, Hall, Pool };
inline constexpr int kCaveChamberTypeCount = 5;
/// "entrance", "exit", "grotto", "hall", "pool".
const char* caveChamberTypeName(CaveChamberType type);

struct CaveLevelParams {
    unsigned seed = 7;
    Era era = Era::Medieval;           ///< period of the light props and containers
    int chamberCount = 8;              ///< 2..32
    int loops = 2;                     ///< 0..16 extra tunnels between near chambers
    float spacing = 17.f;              ///< 10..40, typical distance between chamber centers
    float minRadius = 4.f;             ///< 2.5..12, chamber half size range
    float maxRadius = 7.5f;            ///< minRadius..14
    float heightVariation = 2.5f;      ///< 0..6, max floor step between connected chambers
    float terraceChance = .6f;         ///< 0..1, chambers with a raised ledge
    float wetness = .6f;               ///< 0..1, puddle density and dampness
    float stoneDensity = 1.f;          ///< 0..2, boulders and pebbles
    bool formations = true;            ///< stalagmites, rock pillars (stalactites with a ceiling)
    bool furnish = true;               ///< period light props and containers
    float cutawayHeight = 2.8f;        ///< 0 = closed ceiling, else 2..10 m above the floor (open view)
    float voxelSize = .3f;             ///< .15..1, marching cubes resolution
    float shellThickness = 1.8f;       ///< .8..4, rock thickness around the voids
    // PA-3d additions (defaults keep the PA-1c look)
    bool river = false;                ///< underground stream: spring waterfall, channel, cascades, end pool
    float crystals = 0;                ///< 0..1 share of chambers that become crystal grottos
    float mushrooms = 0;               ///< 0..1 share of chambers with glowing fungi
    float drips = .5f;                 ///< 0..1 drip spots (data for particle effects)
    float fog = .4f;                   ///< 0..1 low fog banks over water (data for volumetric fog)
    // Atmosphere additions (all off by default, so older seeds stay the same)
    float atmosphere = 0;              ///< 0..1 master dial: raises lightShafts, dust, caustics, drips, fog and detail together
    float lightShafts = 0;             ///< 0..1 share of chambers with a skylight hole in the ceiling (closed ceiling only)
    float dust = 0;                    ///< 0..1 dust in the light shafts and spores around fungi (data)
    float caustics = 0;                ///< 0..1 moving light patches on walls near water (data)
    float detail = 0;                  ///< 0..1 extra dripstone columns and scree heaps
    // Mine additions (generator version 4; mineShare = 0 keeps a plain cave, the rest only matters with mines)
    float mineShare = 0;               ///< 0..1 share of the tunnels that become mine galleries
    float timberSpacing = 2.4f;        ///< 1.5..4 m between the wooden support frames
    bool rails = true;                 ///< rails and sleepers in the galleries
    float carts = .3f;                 ///< 0..1 mine carts on the rails
    float mineStorage = .3f;           ///< 0..1 storage niches in the gallery walls
    float collapse = .15f;             ///< 0..1 cave-ins (rubble heaps and fallen beams)
    // Water additions (generator version 5; all off by default)
    int streamCount = 0;               ///< 0..4 underground streams (river = true means at least 1); as many as the layout has free chamber runs
    float lakes = 0;                   ///< 0..1 share of the bigger chambers that get a lake with a shallow shore
    float lakeSize = 1.f;              ///< .5..2 lake radius factor (radius = lakeSize * .5 * chamber radius, 2.2..6 m, never more than the chamber leaves free next to its lanes)
    float flooded = 0;                 ///< 0..1 share of the mine galleries with a flooded stretch (needs mineShare)
    float bridges = 0;                 ///< 0..1 footbridges over streams, jetties into lakes and boardwalks over flooded galleries
    // Great halls (off by default)
    /// 0..4 vast halls among the chambers, `greatRadius` * .85..1.1 wide, with groups of rock pillars. With `lakes` > 0 every
    /// other one, starting with the first, holds a lake of up to 12 m radius. They count towards
    /// chamberCount; the tunnels to them are longer than `spacing`.
    int greatHalls = 0;
    float greatRadius = 17.f;          ///< 14..24 m
    /// 0..1 rugged rock: walls break into blocks, ledges and clefts of one to two metres instead of flowing softly. They
    /// mostly cut into the rock, so passages stay as wide as before. Mine galleries keep their straight walls.
    float rugged = 0;
};

struct CaveChamber {
    unsigned id = 0;
    CaveChamberType type = CaveChamberType::Grotto;
    fuhgl::math::Vec3 center{};        ///< on the floor surface at the chamber center
    float radius = 0;                  ///< nominal half size (the outline is irregular)
    float floorHeight = 0;             ///< base floor level (before bumps, ledge and hollows)
    int depth = 0;                     ///< tunnels from the entrance
    std::vector<unsigned> tunnels;
};

struct CaveTunnel {
    unsigned id = 0, chamberA = 0, chamberB = 0;
    std::vector<fuhgl::math::Vec3> path; ///< floor-level polyline from A's center to B's center
    float width = 0;                   ///< nominal clear width
    float grade = 0;                   ///< max ramp slope (rise / run) between the chambers
    bool mine = false;                 ///< a mine gallery (box cross section, flat floor, support frames)
};

struct CavePuddle {
    fuhgl::math::Vec3 center{};        ///< water surface center
    float radius = 0;                  ///< hollow radius (the visible shore is irregular)
    float depth = 0;                   ///< water depth at the center
    unsigned chamber = 0;
    bool lake = false;                 ///< a lake (from `lakes`), not a puddle
};

struct CaveMaterial {
    std::string name;                  ///< "rock", "wet_floor", "slick_stone", "formation", "water", "flow", "crystal", "fungus", "timber", "iron"
    float metallic = 0, roughness = .9f;
    fuhgl::math::Vec3 emissive{};      ///< glow added to the lit color (crystals, fungi)
};

/// Underground stream (river == true). Water runs from a waterfall at the spring
/// down through tunnels into an end pool; the water level never rises downstream.
struct CaveStream {
    std::vector<fuhgl::math::Vec3> path;  ///< water surface center line, upstream -> downstream
    std::vector<float> width;             ///< water width per path point
    std::vector<unsigned> chambers;       ///< chambers the stream passes, in order
    fuhgl::math::Vec3 springTop{};        ///< where the waterfall leaves the rock
    fuhgl::math::Vec3 springFoot{};       ///< plunge pool surface center
    fuhgl::math::Vec3 mouth{};            ///< end pool surface center
    float fallHeight = 0;
};

/// A drip spot: drops fall from `source` to `impact` every `interval` seconds.
struct CaveDrip {
    fuhgl::math::Vec3 source{}, impact{};
    float interval = 1.5f;
    bool intoWater = false;               ///< impact on a water surface (ripple rings)
    unsigned chamber = 0;
};

/// Low fog bank (e.g. for a volumetric fog pass or particles).
struct CaveFog {
    fuhgl::math::Vec3 center{};           ///< base center (on the water / floor)
    float radius = 2.f, height = .8f, density = .3f;
};

/// Skylight through a hole in the ceiling (only with a closed ceiling, `cutawayHeight == 0`).
/// A beam falls straight down from `top` to `foot`.
struct CaveLightShaft {
    fuhgl::math::Vec3 top{};              ///< center of the opening on the outer side of the rock
    fuhgl::math::Vec3 foot{};             ///< where the beam reaches the floor
    fuhgl::math::Vec3 direction{0, -1, 0};///< beam direction (normalized)
    float ceilingY = 0;                   ///< height of the cave ceiling under the opening
    float radius = .8f;                   ///< radius of the opening
    float intensity = 1.f;                ///< 0..1 brightness of the beam
    unsigned chamber = 0;
};

/// A cloud of floating particles: dust (in beams and halls) or glowing spores (fungal chambers).
struct CaveDust {
    fuhgl::math::Vec3 center{};           ///< base center (on the floor or at the beam foot)
    float radius = 1.f, height = 2.f, density = .3f;
    bool spores = false;                  ///< true: glowing spores (fungal chamber), false: grey dust
    unsigned chamber = 0;
};

/// A patch of moving, rippling light on a wall near water.
struct CaveCaustic {
    fuhgl::math::Vec3 position{};         ///< on the rock surface
    fuhgl::math::Vec3 normal{0, 1, 0};    ///< points into the cave
    float radius = 1.f;                   ///< patch radius
    float intensity = .5f;                ///< 0..1
    unsigned chamber = 0;
};

/// Rails of a mine gallery: the center line on the floor (gauge 0.6 m).
struct CaveRail {
    unsigned tunnel = 0;
    std::vector<fuhgl::math::Vec3> path;  ///< center line, from chamber A to chamber B
    float gauge = .6f;
};

/// A wooden support frame (two posts and a cap beam) across a gallery.
struct CaveTimberFrame {
    fuhgl::math::Vec3 position{};         ///< on the floor at the middle of the frame
    float yaw = 0;                        ///< direction of the beam across the gallery, radians about +Y
    unsigned tunnel = 0;
};

/// A mine cart standing on the rails.
struct CaveMineCart {
    fuhgl::math::Vec3 position{};         ///< on the rails
    float yaw = 0;                        ///< direction of travel
    unsigned tunnel = 0;
};

/// A storage niche cut into the wall of a gallery.
struct CaveStorageNiche {
    fuhgl::math::Vec3 center{};           ///< on the floor at the middle of the niche
    fuhgl::math::Vec3 mouth{};            ///< on the floor where it opens into the gallery
    float yaw = 0;                        ///< direction along the wall
    unsigned tunnel = 0;
};

/// A cave-in: a rubble heap and fallen beams beside the walkway.
struct CaveCollapse {
    fuhgl::math::Vec3 center{};
    float radius = 1;
    unsigned tunnel = 0;
};

/// A flooded stretch of a mine gallery: the floor is lowered and a water strip covers it.
struct CaveFlood {
    unsigned tunnel = 0;
    float s0 = 0, s1 = 0;                 ///< arc length range along the tunnel
    float depth = 0;                      ///< how far the floor is lowered
    std::vector<fuhgl::math::Vec3> path;  ///< water surface center line
    float width = 0;
};

enum class CaveBridgeKind { Footbridge, Jetty, Boardwalk };

/// A wooden walkway over water: plank deck from `start` to `end` (world positions of the deck center line ends).
struct CaveBridge {
    CaveBridgeKind kind = CaveBridgeKind::Footbridge;
    fuhgl::math::Vec3 start{}, end{};
    float width = 1.f;
    unsigned chamber = 0;                 ///< chamber (footbridge, jetty) or tunnel (boardwalk) it belongs to
};

struct CaveLevel {
    std::vector<CaveChamber> chambers;
    std::vector<CaveTunnel> tunnels;
    std::vector<CavePuddle> puddles;
    std::vector<DungeonPropPlacement> props;
    std::vector<DungeonLevelLight> lights;
    unsigned entrance = 0, exit = 0;
    fuhgl::render::MeshData rock;      ///< walls, ceilings, outer shell and cut tops
    fuhgl::render::MeshData floor;     ///< walkable (upward) cave surfaces, wet
    fuhgl::render::MeshData stones;    ///< boulders and pebbles, slick
    fuhgl::render::MeshData formations;///< stalagmites / stalactites
    fuhgl::render::MeshData water;     ///< puddle and pool surfaces
    fuhgl::render::MeshData flow;      ///< stream ribbon and waterfall sheet (v = distance downstream, for scrolling)
    fuhgl::render::MeshData crystals;  ///< crystal clusters (bright vertex colors)
    fuhgl::render::MeshData fungi;     ///< mushrooms (glowing caps)
    fuhgl::render::MeshData timber;    ///< mine: support frames, sleepers, cart bodies, fallen beams
    fuhgl::render::MeshData iron;      ///< mine: rails and cart wheels
    std::vector<CaveMaterial> materials; ///< same order as the ten meshes above
    std::vector<CaveStream> streams;
    std::vector<CaveDrip> drips;
    std::vector<CaveFog> fog;
    std::vector<CaveLightShaft> shafts;
    std::vector<CaveDust> dust;
    std::vector<CaveCaustic> caustics;
    std::vector<CaveRail> rails;
    std::vector<CaveTimberFrame> frames;
    std::vector<CaveMineCart> carts;
    std::vector<CaveStorageNiche> niches;
    std::vector<CaveCollapse> collapses;
    std::vector<CaveFlood> floods;
    std::vector<CaveBridge> bridges;
    std::vector<AssetSocket> sockets;  ///< entrance, exit, chamber/<id>/center, chamber/<id>/spawn_<n>, tunnel/<id>, spring, river_mouth
    std::vector<unsigned> crystalChambers, fungalChambers;
    AssetBounds bounds;                ///< all cave meshes
    std::uint64_t topologyHash = 0;    ///< version + chamber graph + floor levels
    std::uint64_t contentHash = 0;     ///< topology + meshes + placements
};

/// Generates a cave. Invalid parameters (or a volume above 16M voxels) return
/// false and leave `out` untouched. Deterministic for equal parameters.
bool generateCaveLevel(const CaveLevelParams& params, CaveLevel& out, std::string* error = nullptr);

} // namespace fuhglgraphics::procedural
