#pragma once

/// @file house.hpp
/// @brief HouseGenerator: a class-based, highly variadic procedural house generator.
/// One call `generate(params)` builds a complete house as mesh parts (walls / details / roof /
/// glass / interior / doors) plus a spec describing what was built. With `Params::interior`
/// (default, Village/Town) the house gets a real 2D floorplan (BSP rooms + room types + adjacency
/// graph), spanning-tree doors, rule-based windows and a wall shell with true openings (segmented
/// extrusion, inside/outside materials) — slabs, frames, door leaves and furniture are CSG solids
/// from FuhGLCore (render/solid.hpp). Variants per style (Village / Town / Highrise):
/// roof types gable (Satteldach), lean-to (Schleppdach), hipped (Walmdach) and flat; features
/// bay window (Erker), dormers (Dachgauben), side annex (Anbau), porch canopy (Vordach),
/// chimney, timber framing (Fachwerk) and highrise window grids with setbacks. Pure CPU,
/// deterministic per seed, no GL.

#include "era.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief Architectural style of a generated house (also used by WorldGenParams::houseStyle).
enum class HouseStyle { Village, Town, Highrise };

// Era (historical rule layer): see era.hpp

/// @brief Roof shape of a generated house. Gambrel = barn-style double-pitch roof (steep lower, shallow upper slope).
enum class RoofType { Gable = 0, Shed = 1, Hipped = 2, Flat = 3, Gambrel = 4 };

/// @brief Facade material — selects the geometry detail level and tells the app which
/// texture/POM set to attach to the walls (brick = Backstein POM, plaster = Rauhputz,
/// stone = Naturstein with relief courses, wood = timber-frame plaster, adobe = Lehmputz,
/// concrete = Beton/Glas).
enum class FacadeMaterial { Brick = 0, Plaster = 1, Stone = 2, Wood = 3, Adobe = 4, Concrete = 5 };

/// @brief Roof covering — chosen from the facade material + climate (clay tiles on brick,
/// slate on stone, wood shingles on wood, thatch in hot humid "paradise" climates, standing-
/// seam metal on concrete/poor houses, membrane/gravel on flat roofs). The app picks the
/// matching texture set (procedural/building_materials.hpp: makeRoofTextures).
enum class RoofMaterial { ClayTiles = 0, Slate = 1, WoodShingles = 2, Thatch = 3, Metal = 4, Membrane = 5 };

/// @brief Real-world size (meters) of one texture tile per material. The generator writes
/// METRIC planar UVs (u = along the face / tile.x, v = up the face / tile.y) into the walls and
/// roof meshes, so bricks/planks/tiles keep their real size on every wall piece and POM
/// (parallax occlusion mapping) sees a continuous, undistorted height field.
fuhgl::math::Vec2 facadeTileMeters(FacadeMaterial m);
fuhgl::math::Vec2 roofTileMeters(RoofMaterial m);

/// @brief Locally available building resource ("build with what is around"). `Auto` resolves
/// from BuildingContext::biome (worldgen Biome cast: 2 desert, 3 grassland, 4 forest,
/// 5 jungle, 6 taiga, 7 tundra, 8 rock, 9 snow, 1 shore); high-density wealthy zones override
/// to Concrete (metropole decouples from natural resources).
enum class LocalMaterial { Auto = 0, Wood, Stone, Brick, Adobe, Concrete };

/// @brief Room function assigned by the floorplan graph rules: the street-side room becomes the
/// hall (Flur), large rooms with much exterior wall become living/bedrooms, small inner rooms
/// become bath/storage; one room per house (multi-storey) is reserved as the stairwell.
enum class RoomType { Hall = 0, Living, Bedroom, Bath, Storage, Stairwell };

/// @brief One room of the 2D floorplan: axis-aligned rect in local footprint coords.
struct PlanRoom {
    float x0 = 0.f, z0 = 0.f, x1 = 0.f, z1 = 0.f; ///< rect (inside the wall shell)
    RoomType type = RoomType::Hall;
    int id = -1;
};

/// @brief One door opening in a wall. The exterior door sits on the street-facing (+z) wall of
/// the hall; interior doors connect two rooms on their shared wall (spanning tree over the room
/// adjacency graph, so every room stays reachable). `floor0..floor1` = floor range (0-based).
struct PlanDoor {
    bool exterior = false;
    int roomA = -1, roomB = -1;   ///< interior door: the two rooms sharing the wall
    int axis = 0;                 ///< 0 = wall runs along X (door varies in x), 1 = along Z
    float fixed = 0.f;            ///< wall center coordinate (z for axis 0, x for axis 1)
    float center = 0.f;           ///< door center along the wall
    float width = 0.9f, height = 2.05f;
    int floor0 = 0, floor1 = 0;
};

/// @brief One window opening — only ever on an exterior wall (an edge without a neighbor room),
/// placed per room rules (living: large regular windows; hall/bath: small high windows;
/// storage: none) with minimum distances to building corners and doors. Sill/top are relative
/// to the floor level.
struct PlanWindow {
    int room = -1;
    int axis = 0;                 ///< 0 = front/back wall (runs along X), 1 = side wall
    float fixed = 0.f;            ///< wall center coordinate
    float center = 0.f;           ///< window center along the wall
    float width = 1.1f, sill = 0.8f, height = 1.3f;
    int floor0 = 0, floor1 = 0;
};

/// @brief Kind of a furniture piece (HouseGenerator::buildFurniture builds it in local space).
enum class FurnitureKind { Table = 0, Chair, Bed, Wardrobe, Tub, Basin, Shelf, Sofa, Nightstand, Toilet };

/// @brief A spot in a room where a piece of furniture stands (or can be put later). The generator
/// records one slot for every piece it places, also when `Params::furnish` is false (empty rooms):
/// an app / editor then puts `buildFurniture(kind)` at `x, y, z` rotated by `rotY` (local house
/// coordinates, +y up, y = floor level of that storey).
struct FurnitureSlot {
    FurnitureKind kind = FurnitureKind::Table;
    int room = -1;                ///< index into Floorplan::rooms
    int floor = 0;                ///< 0-based storey
    float x = 0.f, y = 0.f, z = 0.f;
    float rotY = 0.f;             ///< rotation around +y (radians)
    float halfX = 0.f, halfZ = 0.f; ///< footprint half extents before rotation (for overlap tests)
    bool placed = true;           ///< true = already in HouseMesh::interior, false = empty slot
};

/// @brief The 2D floorplan (BSP rooms + adjacency-derived doors + rule-based windows).
/// Introspection for tests/apps; the 3D shell in HouseMesh is built from exactly this plan.
struct Floorplan {
    std::vector<PlanRoom> rooms;
    std::vector<PlanDoor> doors;
    std::vector<PlanWindow> windows;
    std::vector<FurnitureSlot> furniture; ///< where furniture stands / can stand (see FurnitureSlot)
    int hallRoom = -1;            ///< entrance/hall room (front-door side)
    int stairRoom = -1;           ///< stairwell room (upper-floor slabs keep this opening)
    float width = 0.f, depth = 0.f, wallThickness = 0.24f;
};

/// @brief Environment + socio-economy context of one building site. The generator derives
/// form, materials and colors from these few values (climate -> architecture, local resources
/// -> materials, wealth/density -> storeys, symmetry, shop fronts). All floats are [0,1].
struct BuildingContext {
    float temperature = 0.5f;     ///< 0 = cold, 1 = hot
    float precipitation = 0.5f;   ///< rain/snow amount (snow = precipitation * (1 - temperature))
    float humidity = 0.5f;        ///< dampness (drives moss/lichen weathering + stilts)
    float waterProximity = 0.f;   ///< 1 = flood zone / coast -> stilts or high stone foundation
    float wealth = 0.5f;          ///< 0 = poor (patches, asymmetry, weathering), 1 = rich (ornaments)
    float density = 0.5f;         ///< population density: low = detached + garden fence,
                                  ///< high = block edge + 4-6 storeys + ground-floor shop
    int biome = -1;               ///< worldgen Biome cast (used when localMaterial == Auto); <0 = none
    LocalMaterial localMaterial = LocalMaterial::Auto; ///< local resource -> facade/roof material
    fuhgl::math::Vec3 soilColor{0.36f, 0.29f, 0.21f};  ///< local soil (plinth + shader splash stain)
    Era era = Era::Modern;        ///< historical era rule layer (see Era)
};

/// @brief What was built — introspection for tests/apps (which variants fired).
struct HouseSpec {
    RoofType roofType = RoofType::Gable;
    FacadeMaterial facade = FacadeMaterial::Brick;
    RoofMaterial roofMaterial = RoofMaterial::ClayTiles; ///< roof covering (texture choice app-side)
    bool logCorners = false;   ///< wood: crossed log ends at the building corners (Blockbau)
    int floors = 1;
    bool hasBay = false;       ///< bay window (Erker)
    bool hasAnnex = false;     ///< side annex (Anbau)
    bool hasPorch = false;     ///< porch canopy over the door (Vordach)
    bool hasDormers = false;   ///< dormers (Dachgauben) on the roof slope
    bool hasChimney = false;
    bool timberFrame = false;  ///< Fachwerk beams on the facade (village)
    bool hasGutter = false;    ///< Dachrinne along the eaves + downpipe
    bool hasShutters = false;  ///< Fensterläden beside the windows
    bool hasGarage = false;    ///< Garage (side annex with roller door)
    bool hasBalcony = false;   ///< balcony with balcony door on an upper floor
    bool wallIrregular = false;///< walls got a slight per-vertex jitter (bump-like relief)
    bool hasParapet = false;   ///< flat roof with a low railing (arid climate / rooftop terrace)
    bool onStilts = false;     ///< flood zone: house lifted on posts over a stone foundation
    bool hasShopFront = false; ///< ground floor is a shop: big display windows + sign band
    bool hasFence = false;     ///< low garden fence (low density / detached house)
    bool hasPatches = false;   ///< patched walls (corrugated sheets / mixed materials, low wealth)
    bool hasCornice = false;   ///< ornamental cornice bands per floor (high wealth)
    bool beveled = false;      ///< wall body edges are chamfered (no razor-sharp 90° edges)
    bool warped = false;       ///< walls/roof got low-freq vertex noise (bowed walls, sagging ridge)
    bool hasPlinth = false;    ///< massive protruding stone plinth at the base (levels terrain)
    bool hasLintels = false;   ///< load-bearing lintel beams above windows/door + recessed reveals
    bool hasOverhang = false;  ///< upper floor overhangs (timber frame) on brackets/struts
    bool hasSolar = false;     ///< solar panels on a roof slope
    bool hasRoofWindow = false;///< flush roof windows (Dachfenster) in a slope
    bool hasIvy = false;       ///< vines growing up a facade (humidity-driven)
    int props = 0;             ///< number of human clutter props (flower boxes, AC, dish, firewood...)
    bool hasInterior = false;  ///< real floorplan: wall shell with true openings + interior mesh
    float wallThickness = 0.24f; ///< shell + partition wall thickness (20-30 cm)
    int roomCount = 0;         ///< rooms of the 2D floorplan
    int doorCount = 0;         ///< door openings (incl. the front door)
    int windowCount = 0;       ///< window openings on exterior walls
    int furniture = 0;         ///< placed interior props (CSG sub-meshes)
    float roofHeight = 0.f;    ///< roof rise (steep when wet/snowy)
    float roofOverhang = 0.14f;///< eave overhang (wide when rainy — keeps the facade dry)
    float windowScale = 1.f;   ///< window size factor (small when hot, large when cold)
    float stiltHeight = 0.f;   ///< lift of the house above ground when onStilts
    float width = 0.f, depth = 0.f, wallHeight = 0.f;
    BuildingContext context;  ///< echo of the context the house was derived from
};

/// @brief The generated house: mesh parts so the app can give each its own material
/// (walls: facade POM set per FacadeMaterial; glass: reflective window panes; details: plain
/// vertex colors; roof: texture set per HouseSpec::roofMaterial). Walls and roof carry metric
/// planar UVs (see facadeTileMeters / roofTileMeters); their vertex colors are a light tint
/// that multiplies the texture (paint color on plaster, near-white on brick/stone/wood).
struct HouseMesh {
    fuhgl::render::MeshData walls;    ///< exterior shell outer faces with real openings + annex + garage + setback (target for facade POM)
    fuhgl::render::MeshData details;  ///< door/window frames (CSG), shutters, chimney, bay, dormer fronts, timber frame, gutters, balcony railing, garage door, plinth
    fuhgl::render::MeshData roof;     ///< roof solid(s): main roof, annex roof, dormer roofs, porch, garage roof
    fuhgl::render::MeshData glass;    ///< window glass panes in the real openings (own MeshEntry — reflective material)
    fuhgl::render::MeshData interior; ///< inner wall faces + reveals, floor slabs (CSG with stair hole), stairs, furniture — interior material
    fuhgl::render::MeshData doors;    ///< door leaves hinged in their frames (separate part, so the app can animate them)
    Floorplan floorplan;              ///< the 2D plan the 3D shell was built from (empty when !spec.hasInterior)
    HouseSpec spec;
};

/// @brief Class-based variadic house generator. Stateless apart from the params passed in —
/// deterministic per seed.
class HouseGenerator {
public:
    struct Params {
        HouseStyle style = HouseStyle::Town;
        FacadeMaterial facade = FacadeMaterial::Brick; ///< facade material (texture choice app-side)
        float width = 5.f;        ///< footprint X (world units)
        float depth = 4.f;        ///< footprint Z
        int floors = 2;           ///< storeys (village/town); highrise derives its height from this
        float floorHeight = 2.8f; ///< storey height
        unsigned seed = 1;        ///< variant seed (roof type, features, palette)
        float wallIrregularity = 0.012f; ///< per-vertex wall jitter amplitude (bump-like relief; 0 = flat)
        BuildingContext context;  ///< environment + socio-economy -> derived architecture rules
        float warpAmount = 0.045f;///< low-freq vertex warp of walls/roof (bowed walls, sagging ridge; 0 = straight)
        bool bevelEdges = true;   ///< chamfer the 90° edges of the wall body (realistic specular highlights; hollow-shell mode only)
        float clutter = 0.6f;     ///< 0..1 probability scale for human props (flower boxes, AC, dish, firewood)
        bool ivy = true;          ///< vines growing up the facade (density follows context.humidity)
        bool interior = true;     ///< Village/Town: build a real floorplan — 2D BSP rooms, spanning-tree doors,
                                  ///< rule-based windows, wall shell with true openings, CSG slabs/frames/furniture.
                                  ///< Highrise keeps the window-grid facade (interior ignored).
        float wallThickness = 0.24f; ///< shell + partition wall thickness (20-30 cm, interior mode)
        // --- fit-out switches (interior mode): leave the openings / rooms empty and put the parts in later ---
        bool fitDoors = true;     ///< door frames + leaves in the openings (false: bare openings, see Floorplan::doors)
        bool fitWindows = true;   ///< window frames, sills, glass, shutters (false: bare openings, see Floorplan::windows)
        bool furnish = true;      ///< furniture in the rooms (false: empty rooms, slots stay in Floorplan::furniture)
    };

    /// @brief Door frame (into `details`) and hinged leaf (into `doors`) for one opening of a floorplan,
    /// exactly as the generator builds it. Local house coordinates. `openAngle` (radians) = how far
    /// the leaf is swung open. Use it to fit a door later (Params::fitDoors = false) or to replace one.
    static void buildDoor(const PlanDoor& d, float wallThickness, float floorHeight,
                          fuhgl::render::MeshData& details, fuhgl::render::MeshData& doors,
                          float openAngle = 0.3f);
    /// @brief Window frame + sill + mullions (into `details`) and glass pane (into `glass`) for one
    /// opening, optionally with shutters. Use it to fit a window later (Params::fitWindows = false).
    static void buildWindow(const PlanWindow& w, float wallThickness, float floorHeight,
                            fuhgl::render::MeshData& details, fuhgl::render::MeshData& glass,
                            bool shutters = false);
    /// @brief One piece of furniture in local space (origin on the floor, centred), coloured.
    static fuhgl::render::MeshData buildFurniture(FurnitureKind kind);
    /// @brief Footprint half extents (x, z) of a furniture piece, before rotation.
    static fuhgl::math::Vec2 furnitureHalfExtents(FurnitureKind kind);

    /// @brief Generates one house. Local space, base at y = 0 (stilt houses: base at the
    /// stilt top), front door faces +z. Climate/material/wealth/density rules from
    /// `p.context` are applied automatically.
    HouseMesh generate(const Params& p) const;

    /// @brief Random-but-deterministic params for a style within a city cell of `cellSize`
    /// (footprint as a fraction of the cell, storeys per style). The overload with `ctx`
    /// additionally derives facade material and storeys from the BuildingContext.
    static Params randomParams(HouseStyle style, float cellSize, unsigned seed);
    static Params randomParams(HouseStyle style, float cellSize, unsigned seed,
                               const BuildingContext& ctx);

    /// @brief Maps a BuildingContext to a facade material (local-resource rules; Auto resolves
    /// via biome + climate, metropole override via density+wealth). Hot + humid "paradise" sites
    /// get timber or painted plaster, never stone; stone is for cold / rocky / alpine sites.
    static FacadeMaterial resolveFacadeMaterial(const BuildingContext& ctx, unsigned seed);

    /// @brief Roof covering from facade material, roof shape and climate: clay tiles on brick/
    /// adobe/warm plaster, slate on stone/cold plaster, wood shingles (or metal in the cold) on
    /// timber, thatch in hot humid "paradise" sites, metal on concrete / poor houses, membrane
    /// on flat roofs.
    static RoofMaterial resolveRoofMaterial(FacadeMaterial facade, RoofType roof,
                                            const BuildingContext& ctx, unsigned seed);
};

} // namespace fuhglgraphics::procedural
