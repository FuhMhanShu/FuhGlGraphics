// PA-1b: furnished, period-styled dungeon levels (see dungeon_level.hpp).
//
// Pipeline: validate -> seeded room graph on a cell grid (rooms of 1x1, 2x1, 1x2
// and 2x2 cells, tree + loops) -> BFS depth, room roles -> portal doors (period
// door props sized into the wall openings) -> stairs (entrance up, exit down a
// stairwell) and hall columns -> architecture meshes with the shared prop
// builder (tiles, masonry, plaster, trims) -> prop placement with 3D occupancy
// boxes -> sockets, lights and hashes. All loops are bounded by the grid size,
// the room budget and fixed candidate counts.
#include "fuhglgraphics/procedural/dungeon_level.hpp"
#include "fuhglgraphics/procedural/medieval_props.hpp"
#include "fuhglgraphics/procedural/period_props.hpp"
#include "prop_builder_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <queue>
#include <utility>

namespace fuhglgraphics::procedural {
namespace {
using namespace propgen;

// ------------------------------------------------------------------ basics
struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ULL + 0x632BE59BD9B4E019ULL) {}
    std::uint64_t next() {
        s += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    float unit() { return static_cast<float>(next() >> 40) * (1.f / 16777216.f); }
    std::size_t index(std::size_t n) { return static_cast<std::size_t>(next() % n); }
};
float hashf(unsigned a, unsigned b, unsigned c = 0) {
    return unit(hash32(a * 0x9E3779B1U ^ hash32(b * 0x85EBCA6BU + c * 0xC2B2AE35U + 0x27D4EB2FU)));
}

/// World axis-aligned box used for occupancy and clearances.
struct Box3 {
    Vec3 lo{}, hi{};
    bool overlaps(const Box3& o, float margin = 0) const {
        return lo.x < o.hi.x + margin && o.lo.x < hi.x + margin && lo.y < o.hi.y && o.lo.y < hi.y &&
               lo.z < o.hi.z + margin && o.lo.z < hi.z + margin;
    }
};
struct Rect {
    float x0, z0, x1, z1;
    bool valid() const { return x1 - x0 > 1e-3f && z1 - z0 > 1e-3f; }
};
/// rect minus hole (axis aligned) as up to four rects.
std::vector<Rect> subtract(const Rect& r, const Rect* hole) {
    if (!hole || hole->x0 >= r.x1 || hole->x1 <= r.x0 || hole->z0 >= r.z1 || hole->z1 <= r.z0) return {r};
    const Rect h{std::max(r.x0, hole->x0), std::max(r.z0, hole->z0), std::min(r.x1, hole->x1), std::min(r.z1, hole->z1)};
    std::vector<Rect> out;
    for (Rect q : {Rect{r.x0, r.z0, r.x1, h.z0}, Rect{r.x0, h.z1, r.x1, r.z1}, Rect{r.x0, h.z0, h.x0, h.z1},
                   Rect{h.x1, h.z0, r.x1, h.z1}})
        if (q.valid()) out.push_back(q);
    return out;
}

/// Yaw (radians about +Y) whose local +Z points along the horizontal unit `f`.
float yawFacing(Vec3 f) { return std::atan2(f.x, f.z); }
Vec3 rotateYaw(Vec3 p, float yaw) {
    const float c = dm::cos(yaw), s = dm::sin(yaw);
    return {p.x * c + p.z * s, p.y, -p.x * s + p.z * c};
}
Box3 placedBox(const AssetBounds& b, Vec3 pos, float yaw) {
    Box3 r{{1e9f, b.minimum.y + pos.y, 1e9f}, {-1e9f, b.maximum.y + pos.y, -1e9f}};
    for (float x : {b.minimum.x, b.maximum.x}) for (float z : {b.minimum.z, b.maximum.z}) {
        const Vec3 q = rotateYaw({x, 0, z}, yaw) + pos;
        r.lo.x = std::min(r.lo.x, q.x); r.hi.x = std::max(r.hi.x, q.x);
        r.lo.z = std::min(r.lo.z, q.z); r.hi.z = std::max(r.hi.z, q.z);
    }
    return r;
}

void appendMeshes(const Builder& b, MeshData& out) {
    for (const auto& part : b.parts) for (const auto& m : part.meshes) {
        if (m.indices.empty()) continue;
        const auto offset = static_cast<unsigned>(out.vertexCount());
        out.vertices.insert(out.vertices.end(), m.vertices.begin(), m.vertices.end());
        for (auto i : m.indices) out.indices.push_back(offset + i);
    }
}

// ------------------------------------------------------------------ prop catalogue
/// Period prop kinds by role (values of the era's kind enum).
struct EraCatalog {
    std::vector<int> table, seat, lounge, bed, store, chest, bulk, small, tools, work, surfaceLight, floorLight,
        wallLight, hangLight, doors, floorDoor, throne,
        altar, pulpit, hearth, chopBlock, shackles, cellGrille, pot; ///< chapel, prison and kitchen specials (may be empty)
    std::vector<int> rack, armor, trophy, dummy, books, tomb, statue; ///< armory, library and crypt specials (may be empty)
};
const EraCatalog& catalog(Era era) {
    using MK = MedievalPropKind;
    using AK = AntiquePropKind;
    using OK = ModernPropKind;
    auto L = [](std::initializer_list<int> v) { return std::vector<int>(v); };
#define I(x) static_cast<int>(x)
    static const EraCatalog medieval{
        L({I(MK::TrestleTable)}), L({I(MK::Chair), I(MK::Stool)}), L({I(MK::Bench)}), L({I(MK::Bed)}),
        L({I(MK::Shelf), I(MK::Lectern)}), L({I(MK::Chest)}), L({I(MK::Barrel), I(MK::Crate), I(MK::Sack), I(MK::Cauldron)}),
        L({I(MK::Bucket)}), L({I(MK::Hammer), I(MK::Axe), I(MK::Pitchfork), I(MK::Shovel), I(MK::Scythe)}),
        L({I(MK::Anvil), I(MK::Grindstone)}), L({I(MK::Candlestick), I(MK::Lantern)}), L({I(MK::Brazier), I(MK::PricketStand)}), L({I(MK::WallTorch)}), L({I(MK::Chandelier)}),
        L({I(MK::PlankDoor), I(MK::ArchedDoor), I(MK::Portcullis)}), L({I(MK::Trapdoor)}), L({}),
        L({I(MK::Altar)}), L({I(MK::Lectern)}), L({I(MK::Hearth)}), L({I(MK::ChoppingBlock)}), L({I(MK::Shackles)}),
        L({I(MK::CellGrille)}), L({I(MK::Cauldron)}),
        L({I(MK::WeaponRack)}), L({I(MK::ArmorStand)}), L({I(MK::ShieldTrophy)}), L({I(MK::TrainingDummy)}), L({I(MK::Bookcase)}),
        L({I(MK::Sarcophagus)}), L({I(MK::Statue)})};
    static const EraCatalog antique{
        L({I(AK::TripodTable), I(AK::Cartibulum)}), L({I(AK::Klismos), I(AK::SellaCurulis)}), L({I(AK::Kline)}), L({I(AK::Kline)}),
        L({I(AK::Armarium)}), L({I(AK::Arca)}), L({I(AK::Pithos), I(AK::Amphora), I(AK::Basket), I(AK::Krater)}),
        L({I(AK::Hydria), I(AK::Libra)}), L({I(AK::Sickle), I(AK::Dolabra), I(AK::Hoe), I(AK::Trident)}), L({I(AK::Quern)}),
        L({I(AK::OilLamp), I(AK::Laterna)}), L({I(AK::Candelabrum), I(AK::TripodBrazier)}), L({I(AK::LampBracket)}),
        L({I(AK::Polycandelon)}), L({I(AK::PanelDoor), I(AK::LatticeGate), I(AK::TempleDoor)}), L({I(AK::Hatch)}),
        L({I(AK::Throne)}),
        L({I(AK::Ara)}), L({}), L({}), L({}), L({}), L({}), L({I(AK::Krater)}),
        L({}), L({}), L({}), L({}), L({}), L({}), L({})};
    static const EraCatalog modern{
        L({I(OK::Desk)}), L({I(OK::OfficeChair), I(OK::BarStool)}), L({I(OK::Sofa)}), L({I(OK::Bed)}),
        L({I(OK::Bookcase), I(OK::FilingCabinet)}), L({I(OK::Toolbox)}),
        L({I(OK::OilDrum), I(OK::CardboardBox), I(OK::WheelieBin), I(OK::PlasticCrate)}), L({I(OK::Jerrycan), I(OK::Toolbox)}),
        L({I(OK::ClawHammer), I(OK::Wrench), I(OK::Screwdriver), I(OK::CordlessDrill), I(OK::FireExtinguisher)}),
        L({I(OK::StepLadder), I(OK::Wheelbarrow)}),
        L({I(OK::DeskLamp)}), L({I(OK::FloorLamp), I(OK::WorkLight)}), L({I(OK::WallSconce)}),
        L({I(OK::PendantLamp)}), L({I(OK::FlushDoor), I(OK::GlassDoor), I(OK::SlidingDoor)}), L({I(OK::FloorHatch)}),
        L({}),
        L({}), L({}), L({}), L({}), L({}), L({}), L({}),
        L({}), L({}), L({}), L({}), L({I(OK::Bookcase)}), L({}), L({})};
#undef I
    return era == Era::Antique ? antique : era == Era::Modern ? modern : medieval;
}
bool isSlidingDoor(Era era, int kind) { return era == Era::Modern && kind == static_cast<int>(ModernPropKind::SlidingDoor); }
bool isGrandDoor(Era era, int kind) {
    return (era == Era::Medieval && kind == static_cast<int>(MedievalPropKind::Portcullis)) ||
           (era == Era::Antique && kind == static_cast<int>(AntiquePropKind::TempleDoor));
}

float eraWear(Era era) { return era == Era::Medieval ? .35f : era == Era::Antique ? .2f : .12f; }
WoodTone eraWood(Era era) { return era == Era::Medieval ? WoodTone::Oak : era == Era::Antique ? WoodTone::Walnut : WoodTone::Pine; }

template <class P> void fillParams(P& p, const DungeonPropPlacement& pl, int lodCount) {
    p.seed = pl.seed; p.variation = pl.variation; p.lodCount = lodCount;
    p.wear = eraWear(pl.era); p.wood = eraWood(pl.era);
}

// ------------------------------------------------------------------ plan types
struct Opening {
    float u = 0, halfWidth = 0, height = 0;
    bool door = false;      ///< filled by a door prop (no era frame trim)
};
struct Side {
    Vec3 normal;            ///< outward
    Vec3 tangent;           ///< along the wall
    std::vector<Opening> openings;
};
struct RoomPlan {
    DungeonLevelRoom room;
    Rect outer{}, inner{};
    std::array<Side, 4> sides; ///< +x, -x, +z, -z
    std::vector<Box3> occupied;
    bool hasHole = false;
    Rect hole{};
    bool hasStair = false;  ///< entrance flight: foot center, ascending axis, length, rails
    Vec3 stairStart{}, stairDir{};
    float stairLen = 0;
    bool railLeft = false, railRight = false; ///< left = cross(Y, dir) side
    Box3 stairBox{};
    std::vector<Vec3> columns;
    bool grand() const { return room.cellsX * room.cellsZ >= 6; }
};
constexpr std::array<std::pair<int, int>, 4> kDirs{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
constexpr int kWellSteps = 13;        ///< exit stairwell: 13 steps of 0.19 m
constexpr float kWellLanding = 1.f;   ///< landing length at the bottom of the well
int sideOf(Vec3 dir) { return dir.x > .5f ? 0 : dir.x < -.5f ? 1 : dir.z > .5f ? 2 : 3; }

struct Ctx {
    const DungeonLevelParams& p;
    Rng rng;
    std::vector<RoomPlan> rooms;
    DungeonLevel out;
};



bool validParams(const DungeonLevelParams& p) {
    const bool eraOk = p.era == Era::Medieval || p.era == Era::Antique || p.era == Era::Modern;
    if (!eraOk || p.gridWidth < 2 || p.gridWidth > 24 || p.gridDepth < 2 || p.gridDepth > 24) return false;
    if (p.roomCount < 2 || p.roomCount > 64 || p.roomCount > p.gridWidth * p.gridDepth || p.loops < 0 || p.loops > 64)
        return false;
    if (!inRange(p.largeRoomChance, 0, 1) || !inRange(p.cellSize, 6, 20) || !inRange(p.corridorLength, 1, 4) ||
        !inRange(p.corridorWidth, 1.2f, 3) || !inRange(p.wallHeight, 3, 8) || !inRange(p.wallThickness, .2f, 1) ||
        !inRange(p.portalHeight, 2, p.wallHeight - .3f) || !inRange(p.doorChance, 0, 1))
        return false;
    if (!inRange(p.roomMix.chapel, 0, 1) || !inRange(p.roomMix.prison, 0, 1) || !inRange(p.roomMix.kitchen, 0, 1) ||
        !inRange(p.roomMix.armory, 0, 1) || !inRange(p.roomMix.library, 0, 1) || !inRange(p.roomMix.crypt, 0, 1) ||
        p.maxPerType < 1 || p.maxPerType > 16 || p.grandRooms < 0 || p.grandRooms > 8 || !inRange(p.decay, 0, 1) ||
        !inRange(p.crooked, 0, 1))
        return false;
    // Interior of a single-cell room must keep room for stairs and furniture.
    return p.cellSize - p.corridorLength - 2 * p.wallThickness >= 4.f &&
           p.corridorWidth <= p.cellSize - p.corridorLength - 2 * p.wallThickness - 1.6f;
}

// ------------------------------------------------------------------ graph
Vec3 cellCenter(const DungeonLevelParams& p, int cx, int cz) {
    return {(static_cast<float>(cx) - (p.gridWidth - 1) * .5f) * p.cellSize, 0,
            (static_cast<float>(cz) - (p.gridDepth - 1) * .5f) * p.cellSize};
}

struct PortalPlan { unsigned a, b; int ax, az, bx, bz; };

bool buildGraph(Ctx& c, std::vector<PortalPlan>& portals, std::string* error) {
    const auto& p = c.p;
    std::vector<int> grid(static_cast<std::size_t>(p.gridWidth * p.gridDepth), -1);
    auto inside = [&](int x, int z) { return x >= 0 && z >= 0 && x < p.gridWidth && z < p.gridDepth; };
    auto at = [&](int x, int z) -> int& { return grid[static_cast<std::size_t>(x + z * p.gridWidth)]; };
    auto addRoom = [&](int x, int z, int sx, int sz) {
        RoomPlan r;
        r.room.id = static_cast<unsigned>(c.rooms.size());
        r.room.cellX = x; r.room.cellZ = z; r.room.cellsX = sx; r.room.cellsZ = sz;
        for (int i = 0; i < sx; ++i) for (int k = 0; k < sz; ++k) at(x + i, z + k) = static_cast<int>(r.room.id);
        c.rooms.push_back(std::move(r));
        return static_cast<unsigned>(c.rooms.size() - 1);
    };
    addRoom(p.gridWidth / 2, p.gridDepth / 2, 1, 1);
    int entranceLinks = 0;
    int freeCells = p.gridWidth * p.gridDepth - 1;
    int grandLeft = p.grandRooms;
    while (static_cast<int>(c.rooms.size()) < p.roomCount) {
        struct Front { unsigned parent; int px, pz, x, z; };
        std::vector<Front> frontier;
        // The entrance keeps at most two exits (room for its stairs) unless
        // nothing else can grow.
        for (int pass = 0; pass < 2 && frontier.empty(); ++pass)
            for (const auto& r : c.rooms)
                for (int i = 0; i < r.room.cellsX; ++i) for (int k = 0; k < r.room.cellsZ; ++k)
                    for (auto d : kDirs) {
                        const int px = r.room.cellX + i, pz = r.room.cellZ + k, x = px + d.first, z = pz + d.second;
                        if (pass == 0 && r.room.id == 0 && entranceLinks >= 2) continue;
                        if (inside(x, z) && at(x, z) < 0) frontier.push_back({r.room.id, px, pz, x, z});
                    }
        if (frontier.empty()) return fail(error, "No room placement remains");
        const Front f = frontier[c.rng.index(frontier.size())];
        // Optionally grow a larger room that contains the frontier cell.
        int bx = f.x, bz = f.z, sx = 1, sz = 1;
        // Larger rooms only while enough free cells remain for the room budget.
        const int needed = p.roomCount - static_cast<int>(c.rooms.size()) - 1;
        struct Hall { int x, z, sx, sz; };
        std::vector<Hall> halls; // great halls come first, not right behind the entrance
        if (grandLeft > 0 && c.rooms.size() >= 2)
            for (const auto& size : {std::pair<int, int>{3, 2}, {2, 3}, {3, 3}})
                for (int ox = 0; ox < size.first; ++ox) for (int oz = 0; oz < size.second; ++oz) {
                    const int x0 = f.x - ox, z0 = f.z - oz;
                    bool ok = freeCells - size.first * size.second >= needed;
                    for (int i = 0; i < size.first && ok; ++i) for (int k = 0; k < size.second && ok; ++k)
                        ok = inside(x0 + i, z0 + k) && at(x0 + i, z0 + k) < 0;
                    if (ok) halls.push_back({x0, z0, size.first, size.second});
                }
        if (!halls.empty()) {
            const Hall h = halls[c.rng.index(halls.size())];
            bx = h.x; bz = h.z; sx = h.sx; sz = h.sz;
            --grandLeft;
        } else if (c.rng.unit() < p.largeRoomChance && freeCells - 4 >= needed) {
            struct Shape { int x, z, sx, sz; };
            std::vector<Shape> shapes;
            for (int w = 1; w <= 2; ++w) for (int d = 1; d <= 2; ++d) {
                if (w * d == 1) continue;
                for (int ox = 0; ox < w; ++ox) for (int oz = 0; oz < d; ++oz) {
                    const int x0 = f.x - ox, z0 = f.z - oz;
                    bool ok = true;
                    for (int i = 0; i < w && ok; ++i) for (int k = 0; k < d && ok; ++k)
                        ok = inside(x0 + i, z0 + k) && at(x0 + i, z0 + k) < 0;
                    if (ok) shapes.push_back({x0, z0, w, d});
                }
            }
            if (!shapes.empty()) {
                const Shape s = shapes[c.rng.index(shapes.size())];
                bx = s.x; bz = s.z; sx = s.sx; sz = s.sz;
            }
        }
        const unsigned child = addRoom(bx, bz, sx, sz);
        freeCells -= sx * sz;
        portals.push_back({f.parent, child, f.px, f.pz, f.x, f.z});
        if (f.parent == 0) ++entranceLinks;
    }
    // Loop candidates: one cell edge per unconnected adjacent room pair.
    auto connected = [&](unsigned a, unsigned b) {
        return std::any_of(portals.begin(), portals.end(), [&](const PortalPlan& q) {
            return (q.a == a && q.b == b) || (q.a == b && q.b == a);
        });
    };
    std::vector<PortalPlan> candidates;
    for (int z = 0; z < p.gridDepth; ++z) for (int x = 0; x < p.gridWidth; ++x) {
        const int a = at(x, z);
        if (a < 0) continue;
        for (auto d : {std::pair<int, int>{1, 0}, std::pair<int, int>{0, 1}}) {
            const int nx = x + d.first, nz = z + d.second;
            if (!inside(nx, nz)) continue;
            const int b = at(nx, nz);
            if (b < 0 || b == a || a == 0 || b == 0) continue;
            const auto ua = static_cast<unsigned>(std::min(a, b)), ub = static_cast<unsigned>(std::max(a, b));
            if (connected(ua, ub)) continue;
            const bool dup = std::any_of(candidates.begin(), candidates.end(),
                                         [&](const PortalPlan& q) { return q.a == ua && q.b == ub; });
            if (dup) {
                // Prefer a random one of the shared edges.
                if (c.rng.unit() < .5f) for (auto& q : candidates) if (q.a == ua && q.b == ub) {
                    q = a == static_cast<int>(ua) ? PortalPlan{ua, ub, x, z, nx, nz} : PortalPlan{ua, ub, nx, nz, x, z};
                }
                continue;
            }
            candidates.push_back(a == static_cast<int>(ua) ? PortalPlan{ua, ub, x, z, nx, nz}
                                                           : PortalPlan{ua, ub, nx, nz, x, z});
        }
    }
    for (int n = 0; n < p.loops && !candidates.empty(); ++n) {
        const auto i = c.rng.index(candidates.size());
        portals.push_back(candidates[i]);
        candidates[i] = candidates.back();
        candidates.pop_back();
    }
    return true;
}

// ------------------------------------------------------------------ prop helpers
struct PropInfo {
    AssetBounds bounds;          ///< whole prop, rest pose
    AssetBounds frame;           ///< doors: root part only
    std::vector<AssetSocket> sockets;
    std::vector<PropLightHint> lights;
    bool ok = false;
};
PropInfo propInfo(const DungeonPropPlacement& pl) {
    PropInfo info;
    PropAsset a;
    if (!generatePlacedProp(pl, a, 1)) return info;
    info.bounds = a.bounds; info.sockets = a.sockets; info.lights = a.lights;
    bool first = true;
    for (const auto& m : a.parts.front().lods.front().slots)
        for (std::size_t i = 0; i < m.vertices.size(); i += MeshData::kFloatsPerVertex) {
            const Vec3 v = Vec3{m.vertices[i], m.vertices[i + 1], m.vertices[i + 2]} + a.parts.front().pivot;
            if (first) { info.frame = {v, v}; first = false; }
            auto& lo = info.frame.minimum; auto& hi = info.frame.maximum;
            lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
            hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
        }
    info.ok = true;
    return info;
}
const AssetSocket* findSocket(const PropInfo& info, const char* name) {
    for (const auto& s : info.sockets) if (s.name == name) return &s;
    return nullptr;
}
DungeonPropPlacement makePlacement(Era era, int kind, unsigned seed) {
    DungeonPropPlacement pl;
    pl.era = era; pl.kind = kind; pl.seed = seed; pl.variation = .5f;
    pl.family = era == Era::Medieval ? medievalPropFamilyOf(static_cast<MedievalPropKind>(kind))
              : era == Era::Antique  ? antiquePropFamilyOf(static_cast<AntiquePropKind>(kind))
                                     : modernPropFamilyOf(static_cast<ModernPropKind>(kind));
    const char* k = era == Era::Medieval ? medievalPropKindName(static_cast<MedievalPropKind>(kind))
                  : era == Era::Antique  ? antiquePropKindName(static_cast<AntiquePropKind>(kind))
                                         : modernPropKindName(static_cast<ModernPropKind>(kind));
    pl.assetId = std::string(eraName(era)) + "/" + propFamilyName(pl.family) + "/" + k;
    return pl;
}

// ------------------------------------------------------------------ doors
void planDoors(Ctx& c, std::vector<PortalPlan>& plans) {
    const auto& p = c.p;
    const auto& cat = catalog(p.era);
    const float th = p.wallThickness;
    for (std::size_t i = 0; i < plans.size(); ++i) {
        const auto& q = plans[i];
        DungeonLevelPortal portal;
        portal.id = static_cast<unsigned>(i);
        portal.roomA = q.a; portal.roomB = q.b;
        const Vec3 ca = cellCenter(p, q.ax, q.az), cb = cellCenter(p, q.bx, q.bz);
        portal.position = (ca + cb) * .5f;
        portal.direction = (cb - ca) / p.cellSize;
        portal.width = p.corridorWidth;
        portal.height = p.portalHeight;
        portal.length = p.corridorLength + 2 * th;
        const auto& ra = c.rooms[q.a].room;
        const auto& rb = c.rooms[q.b].room;
        // The door sits in the wall of the deeper room (the one being entered).
        const bool intoB = rb.depth >= ra.depth;
        const unsigned owner = intoB ? q.b : q.a;
        const auto ownerType = c.rooms[owner].room.type;
        const bool forced = ownerType == DungeonRoomType::Vault || ownerType == DungeonRoomType::Exit ||
                            ownerType == DungeonRoomType::Prison;
        const float roll = hashf(p.seed, 101, portal.id);
        Opening plainA, plainB;
        if (p.furnish && (forced || roll < p.doorChance) && !cat.doors.empty()) {
            // Candidate kinds in a seeded order; take the first that fits the wall.
            const auto& room = c.rooms[owner];
            const Vec3 dirOut = intoB ? portal.direction * -1.f : portal.direction;
            const int s = sideOf(dirOut);
            const Vec3 t = room.sides[static_cast<std::size_t>(s)].tangent;
            const float u = fuhgl::math::dot(portal.position - room.room.center, t);
            const float wallHalf = s < 2 ? (room.inner.z1 - room.inner.z0) * .5f : (room.inner.x1 - room.inner.x0) * .5f;
            const std::size_t n = cat.doors.size();
            const std::size_t start = static_cast<std::size_t>(hashf(p.seed, 102, portal.id) * static_cast<float>(n));
            for (std::size_t k = 0; k < n; ++k) {
                const int kind = cat.doors[(start + k) % n];
                const bool grand = isGrandDoor(p.era, kind);
                if (grand && !forced && ownerType != DungeonRoomType::Hall) continue;
                auto pl = makePlacement(p.era, kind, hash32(p.seed * 7919u + portal.id * 131u + 17u));
                const PropInfo info = propInfo(pl);
                if (!info.ok) continue;
                const bool slide = isSlidingDoor(p.era, kind);
                const AssetSocket* open = findSocket(info, "opening");
                float cutHalf, cutH;
                if (slide) {
                    cutH = open ? std::min(open->position.y * 2.f, info.frame.maximum.y - .2f) : 2.1f;
                    cutHalf = std::min(-info.frame.minimum.x, info.frame.maximum.x) - .06f;
                } else {
                    cutH = info.frame.maximum.y;
                    cutHalf = std::max(-info.frame.minimum.x, info.frame.maximum.x);
                }
                const float reachLo = slide ? info.bounds.minimum.x : info.frame.minimum.x;
                const float reachHi = slide ? info.bounds.maximum.x : info.frame.maximum.x;
                if (info.frame.maximum.y > p.wallHeight - .2f || cutH > p.wallHeight - .3f) continue;
                if (2 * cutHalf > p.cellSize - p.corridorLength - 2 * th - 1.2f) continue;
                if (u + reachLo < -wallHalf + .15f || u + reachHi > wallHalf - .15f) continue;
                // Facing: hinged doors face the corridor; sliding doors hang on the room side.
                const Vec3 n0 = room.sides[static_cast<std::size_t>(s)].normal;
                const Vec3 wallCenter = room.room.center + t * u +
                                        n0 * ((s < 2 ? (room.outer.x1 - room.outer.x0) : (room.outer.z1 - room.outer.z0)) * .5f - th * .5f);
                pl.position = slide ? wallCenter - n0 * (th * .5f) : wallCenter;
                pl.yaw = yawFacing(slide ? n0 * -1.f : n0);
                pl.room = owner;
                pl.portal = static_cast<int>(portal.id);
                const Box3 fb = placedBox(info.bounds, pl.position, pl.yaw);
                pl.footprint = {fb.lo, fb.hi};
                portal.door = static_cast<int>(c.out.props.size());
                portal.width = std::max(portal.width, 2 * cutHalf);
                portal.height = std::min(p.wallHeight - .3f, std::max(portal.height, cutH));
                Opening o; o.u = u; o.halfWidth = cutHalf; o.height = cutH; o.door = true;
                c.rooms[owner].sides[static_cast<std::size_t>(s)].openings.push_back(o);
                // The open leaf swings into the room or the corridor: keep both clear.
                c.out.props.push_back(pl);
                break;
            }
        }
        // Plain openings for every wall without a door (sized to the corridor).
        for (const unsigned rid : {q.a, q.b}) {
            if (portal.door >= 0 && c.out.props[static_cast<std::size_t>(portal.door)].room == rid) continue;
            auto& room = c.rooms[rid];
            const Vec3 dirOut = rid == q.a ? portal.direction : portal.direction * -1.f;
            const int s = sideOf(dirOut);
            Opening o;
            o.u = fuhgl::math::dot(portal.position - room.room.center, room.sides[static_cast<std::size_t>(s)].tangent);
            o.halfWidth = portal.width * .5f;
            o.height = portal.height;
            room.sides[static_cast<std::size_t>(s)].openings.push_back(o);
        }
        c.rooms[q.a].room.portals.push_back(portal.id);
        c.rooms[q.b].room.portals.push_back(portal.id);
        c.out.portals.push_back(portal);
    }
    // Clearance in front of every opening (inside the room), full height.
    for (auto& room : c.rooms)
        for (int s = 0; s < 4; ++s) {
            const auto& side = room.sides[static_cast<std::size_t>(s)];
            const float inward = s < 2 ? (room.inner.x1 - room.inner.x0) * .5f : (room.inner.z1 - room.inner.z0) * .5f;
            for (const auto& o : side.openings) {
                // Door leaves swing about one leaf width; plain openings need a step of space.
                const float depth = o.door ? std::min(2.f, std::max(1.4f, o.halfWidth * 2.f + .2f)) : 1.2f;
                const Vec3 face = room.room.center + side.tangent * o.u + side.normal * inward;
                const Vec3 a = face - side.tangent * (o.halfWidth + .35f);
                const Vec3 b = face + side.tangent * (o.halfWidth + .35f) - side.normal * depth;
                room.occupied.push_back({{std::min(a.x, b.x), 0, std::min(a.z, b.z)}, {std::max(a.x, b.x), p.wallHeight, std::max(a.z, b.z)}});
            }
        }
    for (const auto& pl : c.out.props) {
        const Box3 b{pl.footprint.minimum, pl.footprint.maximum};
        c.rooms[pl.room].occupied.push_back(b);
    }
}

// ------------------------------------------------------------------ architecture
class Architect {
public:
    Architect(Ctx& ctx)
        : c(ctx), p(ctx.p), th(ctx.p.wallThickness),
          floors(bp(1), p.ornate ? 0 : 1), walls(bp(2), p.ornate ? 0 : 1), trim(bp(3), p.ornate ? 0 : 1),
          ceil(bp(4), 1), decor(bp(5), 1) {
        decor.bevel = 0;
        floors.bevel = 0; walls.bevel = 0;
    }
    PropBuildParams bp(unsigned salt) const {
        PropBuildParams b;
        b.seed = hash32(p.seed * 0x9E3779B1U + salt);
        b.variation = .7f; b.wear = eraWear(p.era); b.wood = eraWood(p.era);
        b.radialSegments = 16; b.lodCount = 1; b.lit = true;
        return b;
    }

    void build() {
        for (auto& room : c.rooms) buildRoom(room);
        for (const auto& room : c.rooms) if (room.grand() && room.room.type == DungeonRoomType::Chapel) runner(room);
        for (const auto& portal : c.out.portals) buildCorridor(portal);
        appendMeshes(floors, c.out.floors);
        appendMeshes(walls, c.out.walls);
        appendMeshes(trim, c.out.trim);
        appendMeshes(ceil, c.out.ceilings);
        if (p.decay > 0) for (const auto& room : c.rooms) decayRoom(room);
        appendMeshes(decor, c.out.decor);
    }

private:
    Ctx& c;
    const DungeonLevelParams& p;
    float th;
    Builder floors, walls, trim, ceil, decor;

    float chance(unsigned salt, unsigned at) const { return hashf(p.seed, 2000u + salt, at); }
    /// Flat patch of irregular outline just above the floor.
    void patch(Vec3 at, float radius, Vec3 color, unsigned salt, float y) {
        std::vector<Vec3> rim;
        for (int i = 0; i < 17; ++i) {
            const float a = kTwoPi * static_cast<float>(i) / 17.f, r = radius * (.62f + .38f * chance(1, salt * 31u + static_cast<unsigned>(i)));
            rim.push_back(at + Vec3{dm::sin(a) * r, y, dm::cos(a) * r});
        }
        for (std::size_t i = 0; i < rim.size(); ++i) decor.face(M::Cloth, {at + Vec3{0, y, 0}, rim[i], rim[(i + 1) % rim.size()]}, {0, 1, 0}, color);
    }
    /// Worn red cloth along the aisle of a great sanctuary.
    void runner(const RoomPlan& room) {
        const Rect& in = room.inner;
        const bool alongX = in.x1 - in.x0 >= in.z1 - in.z0;
        const float half = (alongX ? in.x1 - in.x0 : in.z1 - in.z0) * .5f - 1.f;
        for (int border = 0; border < 2; ++border) {
            floors.dye = dyeFor(M::Cloth, border ? Vec3{.38f, .06f, .05f} : Vec3{.5f, .36f, .12f});
            const float w = border ? .62f : .75f, y = border ? .016f : .01f;
            const Vec3 h = alongX ? Vec3{half, y, w} : Vec3{w, y, half};
            for (const Rect& q : subtract({room.room.center.x - h.x, room.room.center.z - h.z, room.room.center.x + h.x, room.room.center.z + h.z},
                                          room.hasHole ? &room.hole : nullptr))
                floors.box(M::Cloth, {(q.x0 + q.x1) * .5f, y * .5f, (q.z0 + q.z1) * .5f}, {(q.x1 - q.x0) * .5f, y * .5f, (q.z1 - q.z0) * .5f}, 77u + static_cast<unsigned>(border));
        }
        floors.dye = {1, 1, 1};
    }
    /// Cobwebs, rubble, bones, moss and timber. Heaps stay close to the walls and clear of openings; all of it is for the eye.
    void decayRoom(const RoomPlan& room) {
        const Rect& in = room.inner;
        const float H = p.wallHeight, area = (in.x1 - in.x0) * (in.z1 - in.z0);
        const unsigned id = room.room.id * 4099u;
        const auto open = [&](Vec3 q, float margin) { // free floor
            const Box3 box{{q.x - margin, 0, q.z - margin}, {q.x + margin, .5f, q.z + margin}};
            for (const auto& o : room.occupied) if (box.overlaps(o, 0)) return false;
            return true;
        };
        // Cobwebs: threads from an upper corner along both walls, joined by three rungs.
        decor.dye = dyeFor(M::Cloth, {.72f, .72f, .7f});
        for (int corner = 0; corner < 4; ++corner) {
            if (chance(2, id + static_cast<unsigned>(corner)) > .25f + .75f * p.decay) continue;
            const float sx = (corner & 1) ? -1.f : 1.f, sz = (corner & 2) ? -1.f : 1.f, size = .9f + .9f * chance(3, id + static_cast<unsigned>(corner));
            const Vec3 root{(corner & 1) ? in.x1 : in.x0, H - .04f, (corner & 2) ? in.z1 : in.z0};
            const Vec3 ends[] = {{sx * size, 0, sz * .03f}, {sx * size * .75f, -size * .12f, sz * size * .4f}, {sx * size * .55f, -size * .16f, sz * size * .55f},
                                 {sx * size * .4f, -size * .12f, sz * size * .75f}, {sx * .03f, 0, sz * size}, {sx * .05f, -size * .9f, sz * .05f}};
            for (const Vec3& e : ends) decor.cyl(M::Cloth, root, root + e, .008f, .006f, 4, id);
            for (const float rung : {.35f, .6f, .85f})
                for (int i = 0; i < 4; ++i) decor.cyl(M::Cloth, root + ends[i] * rung, root + ends[i + 1] * rung, .006f, .006f, 4, id);
        }
        decor.dye = {1, 1, 1};
        // Moss and dark stains.
        const int spots = static_cast<int>(area / 22.f * p.decay);
        for (int i = 0; i < spots; ++i) {
            const unsigned k = id + 100u + static_cast<unsigned>(i) * 7u;
            const Vec3 q{in.x0 + (in.x1 - in.x0) * chance(4, k), 0, in.z0 + (in.z1 - in.z0) * chance(5, k)};
            if (room.hasHole && q.x > room.hole.x0 - 1.f && q.x < room.hole.x1 + 1.f && q.z > room.hole.z0 - 1.f && q.z < room.hole.z1 + 1.f) continue;
            const float shade = .7f + .5f * chance(6, k), inset = 1.1f;
            const Vec3 inside{std::clamp(q.x, in.x0 + inset, in.x1 - inset), 0, std::clamp(q.z, in.z0 + inset, in.z1 - inset)};
            patch(inside, .25f + .45f * chance(7, k), chance(8, k) < .65f ? Vec3{.2f, .22f, .13f} * shade : Vec3{.17f, .145f, .12f} * shade, k, .006f + .001f * static_cast<float>(i % 5));
        }
        // Heaps of rubble at the walls, bones a little farther out.
        const int heaps = 1 + static_cast<int>(area / 45.f * p.decay);
        for (int i = 0; i < heaps * 2; ++i) {
            const unsigned k = id + 900u + static_cast<unsigned>(i) * 13u;
            const auto& side = room.sides[static_cast<std::size_t>(chance(9, k) * 3.99f)];
            const bool xSide = std::fabs(side.normal.x) > .5f, bones = i >= heaps;
            const float half = (xSide ? in.z1 - in.z0 : in.x1 - in.x0) * .5f, face = (xSide ? in.x1 - in.x0 : in.z1 - in.z0) * .5f;
            const float u = (chance(10, k) * 2.f - 1.f) * (half - 1.f);
            bool clear = true;
            for (const auto& o : side.openings) clear = clear && std::fabs(u - o.u) > o.halfWidth + 1.f;
            const Vec3 q = room.room.center + side.tangent * u + side.normal * (face - (bones ? 1.1f + 1.6f * chance(11, k) : .55f));
            if (!clear || !open(q, .45f)) continue;
            if (!bones) {
                decor.dye = dyeFor(M::Stone, {.42f, .39f, .35f});
                for (unsigned s = 0; s < 9; ++s) {
                    const float r = .5f * chance(12, k + s), a = kTwoPi * chance(13, k + s), h = .06f + .13f * chance(14, k + s);
                    decor.obox(M::Stone, rotY(q + Vec3{dm::sin(a) * r, h * (s < 3 ? 1.9f : .8f), dm::cos(a) * r}, a * 3.f), {h * 1.3f, h, h * (.8f + .5f * chance(15, k + s))}, k + s);
                }
                decor.dye = {1, 1, 1};
                continue;
            }
            decor.dye = dyeFor(M::Horn, {.78f, .73f, .6f});
            const float a = kTwoPi * chance(16, k);
            const Vec3 spine{dm::sin(a), 0, dm::cos(a)}, right{spine.z, 0, -spine.x};
            decor.turned(M::Horn, q + spine * .55f + Vec3{0, .01f, 0}, q + spine * .55f + Vec3{0, .23f, 0}, {{0, .05f}, {.3f, .1f}, {.65f, .11f}, {.9f, .07f}, {1, .01f}}, 8, k);
            decor.cyl(M::Horn, q + spine * .42f + Vec3{0, .05f, 0}, q - spine * .25f + Vec3{0, .05f, 0}, .025f, .025f, 5, k);
            for (int rib = 0; rib < 4; ++rib)
                for (const float s : {-1.f, 1.f}) {
                    const Vec3 at = q + spine * (.32f - .12f * static_cast<float>(rib)) + Vec3{0, .05f, 0};
                    decor.cyl(M::Horn, at, at + right * (s * .16f) + Vec3{0, .08f, 0}, .014f, .014f, 4, k);
                    decor.cyl(M::Horn, at + right * (s * .16f) + Vec3{0, .08f, 0}, at + right * (s * .2f) + Vec3{0, -.03f, 0}, .014f, .01f, 4, k);
                }
            for (const float s : {-1.f, 1.f}) {
                const Vec3 hip = q - spine * .28f + right * (s * .08f) + Vec3{0, .03f, 0};
                decor.cyl(M::Horn, hip, hip - spine * .38f + right * (s * (.05f + .3f * chance(17, k))), .024f, .02f, 5, k);
            }
            decor.dye = {1, 1, 1};
        }
        // Timber: posts at two facing walls with a tie beam between them; some have cracked and hang down.
        const bool alongX = in.x1 - in.x0 >= in.z1 - in.z0;
        const float half = (alongX ? in.x1 - in.x0 : in.z1 - in.z0) * .5f, width = (alongX ? in.z1 - in.z0 : in.x1 - in.x0) * .5f;
        if (p.era == Era::Modern || room.grand() || width > 7.f) return;
        const Vec3 axis = alongX ? Vec3{1, 0, 0} : Vec3{0, 0, 1}, across = alongX ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
        const int frames = std::max(1, static_cast<int>(half * 2.f / 5.f * p.decay));
        decor.dye = dyeFor(M::Wood, {.3f, .2f, .12f});
        for (int i = 0; i < frames; ++i) {
            const unsigned k = id + 3000u + static_cast<unsigned>(i) * 17u;
            const float at = ((static_cast<float>(i) + .5f) / static_cast<float>(frames) * 2.f - 1.f) * half + (chance(18, k) - .5f) * .8f;
            const Vec3 mid = room.room.center + axis * at;
            bool clear = true;
            for (const float s : {-1.f, 1.f}) {
                const auto& side = room.sides[static_cast<std::size_t>(sideOf(across * s))];
                for (const auto& o : side.openings) clear = clear && std::fabs(at - o.u) > o.halfWidth + .3f;
                clear = clear && open(mid + across * (s * (width - .16f)), .1f);
            }
            if (!clear) continue;
            const float lean = (chance(19, k) - .5f) * .5f;
            for (const float s : {-1.f, 1.f}) {
                const Vec3 foot = mid + across * (s * (width - .16f)), head = foot + Vec3{0, H - .1f, 0} + axis * lean;
                decor.beam(M::Wood, foot, head, .11f, .11f, k, axis);
                decor.beam(M::Wood, foot + (head - foot) * .72f, head - across * (s * .8f) + Vec3{0, -.05f, 0}, .06f, .06f, k + 1, axis);
            }
            const Vec3 left = mid - across * width + axis * lean + Vec3{0, H, 0}, right = mid + across * width + axis * lean + Vec3{0, H, 0};
            if (chance(20, k) < .35f * p.decay) { // broken in the middle
                decor.beam(M::Wood, left, left + across * (width * .8f) - Vec3{0, .5f, 0}, .12f, .12f, k + 2, axis);
                decor.beam(M::Wood, right, right - across * (width * .9f) - Vec3{0, .8f, 0}, .12f, .12f, k + 3, axis);
            } else decor.beam(M::Wood, left, right, .12f, .12f, k + 2, axis);
        }
        decor.dye = {1, 1, 1};
    }

    // ---------------- materials per era / room
    bool concrete(const RoomPlan& r) const {
        const auto t = r.room.type;
        return t == DungeonRoomType::Storage || t == DungeonRoomType::Workshop || t == DungeonRoomType::Vault ||
               t == DungeonRoomType::Prison;
    }
    Vec3 dyeFor(M m, Vec3 target) const {
        const Vec3 b = kMaterials[static_cast<int>(m)].color;
        return {target.x / b.x, target.y / b.y, target.z / b.z};
    }

    // ---------------- floors
    /// Fills rect with era tiles whose grid is aligned to world coordinates, so
    /// rooms, holes and corridors continue one pattern. Tiles top at y = 0.
    void tiles(const Rect& r, const RoomPlan* room, unsigned salt) {
        const float depth = .05f;
        Builder& b = floors;
        // Grout / bedding slab under the tiles.
        b.dye = p.era == Era::Modern ? Vec3{.55f, .55f, .56f} : Vec3{.45f, .42f, .38f};
        b.box(M::Stone, {(r.x0 + r.x1) * .5f, -depth - .1f, (r.z0 + r.z1) * .5f},
              {(r.x1 - r.x0) * .5f, .1f, (r.z1 - r.z0) * .5f}, salt);
        b.dye = {1, 1, 1};
        if (!p.ornate) {
            const M m = p.era == Era::Antique ? M::Marble : p.era == Era::Modern ? M::Ceramic : M::Stone;
            b.box(m, {(r.x0 + r.x1) * .5f, -depth * .5f, (r.z0 + r.z1) * .5f}, {(r.x1 - r.x0) * .5f, depth * .5f, (r.z1 - r.z0) * .5f}, salt);
            return;
        }
        const bool workRoom = room && concrete(*room);
        float rowW, len, gap;
        if (p.era == Era::Medieval) { rowW = .62f; len = .85f; gap = .018f; }
        else if (p.era == Era::Antique) { rowW = .7f; len = .7f; gap = .008f; }
        else if (workRoom) { rowW = 1.5f; len = 1.5f; gap = .012f; }
        else { rowW = .6f; len = .6f; gap = .006f; }
        const int r0 = static_cast<int>(std::floor(r.z0 / rowW)), r1 = static_cast<int>(std::ceil(r.z1 / rowW));
        for (int row = r0; row < r1; ++row) {
            const float z0 = std::max(r.z0, row * rowW), z1 = std::min(r.z1, (row + 1) * rowW);
            if (z1 - z0 < .02f) continue;
            const unsigned ur = static_cast<unsigned>(row + 4096);
            const float shift = p.era == Era::Medieval ? hashf(p.seed, 11, ur) * len : 0.f;
            const int k0 = static_cast<int>(std::floor((r.x0 - shift) / len)) - 1;
            const int k1 = static_cast<int>(std::ceil((r.x1 - shift) / len)) + 1;
            auto edge = [&](int k) {
                const float j = p.era == Era::Medieval ? (hashf(p.seed, 12, ur * 977u + static_cast<unsigned>(k + 8192)) - .5f) * .55f * len : 0.f;
                return shift + k * len + j;
            };
            for (int k = k0; k < k1; ++k) {
                const float x0 = std::max(r.x0, edge(k)), x1 = std::min(r.x1, edge(k + 1));
                if (x1 - x0 < .02f) continue;
                const unsigned s = salt * 131u + ur * 7919u + static_cast<unsigned>(k + 8192);
                M m = M::Stone;
                Vec3 dye{1, 1, 1};
                float lift = 0;
                if (p.era == Era::Medieval) {
                    dye = Vec3{1.f, .97f, .92f} * (.82f + .3f * hashf(p.seed, 13, s));
                    lift = -.006f * hashf(p.seed, 14, s);
                } else if (p.era == Era::Antique) {
                    const bool dark = ((row + k) & 1) != 0;
                    m = M::Marble;
                    dye = dark ? dyeFor(M::Marble, {.46f, .24f, .2f}) : Vec3{1, 1, 1};
                } else if (workRoom) {
                    dye = dyeFor(M::Stone, {.56f, .57f, .57f}) * (.94f + .1f * hashf(p.seed, 15, s));
                } else {
                    m = M::Ceramic;
                    dye = ((row + k) % 5 == 0) ? Vec3{.86f, .87f, .9f} : Vec3{.97f, .97f, .97f};
                }
                b.dye = dye;
                b.box(m, {(x0 + x1) * .5f, -depth * .5f + lift * .5f, (z0 + z1) * .5f},
                      {(x1 - x0) * .5f - gap, depth * .5f + lift * .5f, (z1 - z0) * .5f - gap}, s);
            }
        }
        b.dye = {1, 1, 1};
    }
    /// Antique border band and center emblem; modern work rooms get hazard stripes.
    void floorDecor(const RoomPlan& room) {
        if (!p.ornate) return;
        const Rect& in = room.inner;
        if (p.era == Era::Antique) {
            // Mosaic border: a terracotta band inset from the walls (sits flush on the tiles).
            const float w = .22f, inset = .35f;
            const float y = .004f;
            auto band = [&](float x0, float z0, float x1, float z1, unsigned s) {
                Rect r{x0, z0, x1, z1};
                for (const Rect& q : subtract(r, room.hasHole ? &room.hole : nullptr))
                    floors.box(M::Terracotta, {(q.x0 + q.x1) * .5f, y * .5f, (q.z0 + q.z1) * .5f}, {(q.x1 - q.x0) * .5f, y * .5f, (q.z1 - q.z0) * .5f}, s);
            };
            band(in.x0 + inset, in.z0 + inset, in.x1 - inset, in.z0 + inset + w, 1);
            band(in.x0 + inset, in.z1 - inset - w, in.x1 - inset, in.z1 - inset, 2);
            band(in.x0 + inset, in.z0 + inset + w, in.x0 + inset + w, in.z1 - inset - w, 3);
            band(in.x1 - inset - w, in.z0 + inset + w, in.x1 - inset, in.z1 - inset - w, 4);
            if (room.room.type == DungeonRoomType::Hall && room.columns.empty()) {
                Builder::LatheOpts o; o.capEnd = true;
                floors.lathe(M::Terracotta, at(room.room.center), {{1.1f, 0}, {1.1f, .004f}, {0, .004f}}, 24, 5, o);
                floors.lathe(M::Marble, at(room.room.center), {{.75f, 0}, {.75f, .006f}, {0, .006f}}, 24, 6, o);
                floors.dye = dyeFor(M::Marble, {.3f, .3f, .34f});
                floors.lathe(M::Marble, at(room.room.center), {{.4f, 0}, {.4f, .008f}, {0, .008f}}, 16, 7, o);
                floors.dye = {1, 1, 1};
            }
        } else if (p.era == Era::Modern && room.room.type == DungeonRoomType::Workshop) {
            // Yellow safety line 0.6 m from the walls.
            const float w = .06f, inset = .6f, y = .003f;
            floors.dye = dyeFor(M::Plastic, {.9f, .72f, .08f});
            auto line = [&](float x0, float z0, float x1, float z1, unsigned s) {
                Rect r{x0, z0, x1, z1};
                for (const Rect& q : subtract(r, room.hasHole ? &room.hole : nullptr))
                    floors.box(M::Plastic, {(q.x0 + q.x1) * .5f, y * .5f, (q.z0 + q.z1) * .5f}, {(q.x1 - q.x0) * .5f, y * .5f, (q.z1 - q.z0) * .5f}, s);
            };
            line(in.x0 + inset, in.z0 + inset, in.x1 - inset, in.z0 + inset + w, 1);
            line(in.x0 + inset, in.z1 - inset - w, in.x1 - inset, in.z1 - inset, 2);
            line(in.x0 + inset, in.z0 + inset + w, in.x0 + inset + w, in.z1 - inset - w, 3);
            line(in.x1 - inset - w, in.z0 + inset + w, in.x1 - inset, in.z1 - inset - w, 4);
            floors.dye = {1, 1, 1};
        }
    }

    // ---------------- walls
    /// Box in wall coordinates: (t0..t1 along tangent, y0..y1, offset/halfDepth across).
    void wallBox(Builder& b, M m, Vec3 origin, Vec3 tangent, Vec3 normal, float t0, float t1, float y0, float y1,
                 float across, float halfDepth, unsigned salt) {
        const Vec3 center = origin + tangent * ((t0 + t1) * .5f) + normal * across + Vec3{0, (y0 + y1) * .5f, 0};
        const float ht = (t1 - t0) * .5f, hy = (y1 - y0) * .5f;
        const bool alongZ = std::fabs(tangent.z) > .5f;
        b.box(m, center, alongZ ? Vec3{halfDepth, hy, ht} : Vec3{ht, hy, halfDepth}, salt);
    }
    /// Solid wall piece in the era's construction (masonry / stucco / plaster).
    void wallPiece(const RoomPlan* room, Vec3 origin, Vec3 tangent, Vec3 normal, float t0, float t1, float y0, float y1,
                   unsigned salt, float tAbs0) {
        if (t1 - t0 < .01f || y1 - y0 < .01f) return;
        const float hd = th * .5f;
        if (!p.ornate || p.era != Era::Medieval) {
            Vec3 target = p.era == Era::Antique ? Vec3{.70f, .6f, .46f}
                        : (room && concrete(*room)) ? Vec3{.58f, .59f, .6f} : Vec3{.84f, .83f, .8f};
            if (!p.ornate && p.era == Era::Medieval) target = {.5f, .47f, .42f};
            walls.dye = dyeFor(M::Stone, target);
            wallBox(walls, M::Stone, origin, tangent, normal, t0, t1, y0, y1, 0, hd, salt);
            walls.dye = {1, 1, 1};
            return;
        }
        // Medieval masonry: mortar core plus staggered courses of full-depth blocks.
        walls.dye = dyeFor(M::Stone, {.36f, .34f, .31f});
        wallBox(walls, M::Stone, origin, tangent, normal, t0, t1, y0, y1, 0, hd - .02f, salt);
        const float course = .42f, len = .78f, gap = .014f;
        const int row0 = static_cast<int>(std::floor(y0 / course + 1e-4f)), row1 = static_cast<int>(std::ceil(y1 / course - 1e-4f));
        for (int row = row0; row < row1; ++row) {
            const float b0 = std::max(y0, row * course), b1 = std::min(y1, (row + 1) * course);
            if (b1 - b0 < .02f) continue;
            const unsigned ur = static_cast<unsigned>(row + 64) + salt * 0x51u;
            const float shift = (row & 1) ? len * .5f : 0.f;
            // Block edges in absolute wall coordinates (tAbs0 is the wall start), so
            // courses continue across openings.
            const float a0 = t0 - tAbs0, a1 = t1 - tAbs0;
            const int k0 = static_cast<int>(std::floor((a0 - shift) / len)) - 1;
            const int k1 = static_cast<int>(std::ceil((a1 - shift) / len)) + 1;
            auto edge = [&](int k) { return shift + k * len + (hashf(p.seed, 21, ur * 613u + static_cast<unsigned>(k + 4096)) - .5f) * .35f * len; };
            for (int k = k0; k < k1; ++k) {
                const float e0 = std::max(a0, edge(k)), e1 = std::min(a1, edge(k + 1));
                if (e1 - e0 < .03f) continue;
                const unsigned s = ur * 7919u + static_cast<unsigned>(k + 4096);
                walls.dye = Vec3{1.f, .97f, .9f} * (.78f + .34f * hashf(p.seed, 22, s));
                const float bulge = .012f * hashf(p.seed, 23, s);
                const float plinth = row == 0 ? .03f : 0.f;
                wallBox(walls, M::Stone, origin, tangent, normal, tAbs0 + e0 + gap, tAbs0 + e1 - gap, b0 + gap, b1 - gap, 0,
                        hd + bulge + plinth, s);
            }
        }
        walls.dye = {1, 1, 1};
    }

    /// Era frame (jambs + lintel) around a plain opening on one face (sign = face side).
    void openingFrame(Vec3 origin, Vec3 tangent, Vec3 normal, const Opening& o, float sign, unsigned salt) {
        if (!p.ornate) return;
        const float face = sign * th * .5f;
        if (p.era == Era::Medieval) {
            // Dressed quoins alternating long/short, a lintel with keystone.
            trim.dye = dyeFor(M::Stone, {.6f, .57f, .51f});
            int i = 0;
            for (float y = 0; y < o.height - .05f; y += .42f, ++i) {
                const float w = (i & 1) ? .22f : .36f, y1 = std::min(o.height, y + .42f) - .012f;
                for (float sd : {-1.f, 1.f}) {
                    const float t0 = o.u + sd * o.halfWidth, t1 = t0 + sd * w;
                    wallBox(trim, M::Stone, origin, tangent, normal, std::min(t0, t1), std::max(t0, t1), y + .012f, y1,
                            face + sign * .025f, .03f, salt + static_cast<unsigned>(i) * 2u + (sd > 0 ? 1u : 0u));
                }
            }
            wallBox(trim, M::Stone, origin, tangent, normal, o.u - o.halfWidth - .3f, o.u + o.halfWidth + .3f,
                    o.height, std::min(p.wallHeight - .05f, o.height + .38f), face + sign * .035f, .04f, salt + 99);
            wallBox(trim, M::Stone, origin, tangent, normal, o.u - .16f, o.u + .16f, o.height - .06f,
                    std::min(p.wallHeight - .02f, o.height + .48f), face + sign * .055f, .06f, salt + 98);
            trim.dye = {1, 1, 1};
        } else if (p.era == Era::Antique) {
            // Marble architrave with a projecting cornice above.
            const float w = .2f;
            for (float sd : {-1.f, 1.f}) {
                const float t0 = o.u + sd * o.halfWidth, t1 = t0 + sd * w;
                wallBox(trim, M::Marble, origin, tangent, normal, std::min(t0, t1), std::max(t0, t1), 0, o.height + w,
                        face + sign * .03f, .03f, salt + (sd > 0 ? 1u : 0u));
                wallBox(trim, M::Marble, origin, tangent, normal, std::min(t0, t1) - .03f, std::max(t0, t1) + .03f, 0, .22f,
                        face + sign * .045f, .045f, salt + 5u + (sd > 0 ? 1u : 0u));
            }
            wallBox(trim, M::Marble, origin, tangent, normal, o.u - o.halfWidth - w, o.u + o.halfWidth + w, o.height,
                    o.height + w, face + sign * .03f, .03f, salt + 2);
            const float top = std::min(p.wallHeight - .3f, o.height + w + .1f);
            if (top > o.height + w) wallBox(trim, M::Marble, origin, tangent, normal, o.u - o.halfWidth - w - .1f,
                                            o.u + o.halfWidth + w + .1f, o.height + w, top, face + sign * .07f, .07f, salt + 3);
        } else {
            // Painted steel / wood casing.
            trim.dye = dyeFor(M::Plastic, {.3f, .32f, .35f});
            const float w = .07f;
            for (float sd : {-1.f, 1.f}) {
                const float t0 = o.u + sd * o.halfWidth, t1 = t0 + sd * w;
                wallBox(trim, M::Plastic, origin, tangent, normal, std::min(t0, t1), std::max(t0, t1), 0, o.height + w,
                        face + sign * .012f, .014f, salt + (sd > 0 ? 1u : 0u));
            }
            wallBox(trim, M::Plastic, origin, tangent, normal, o.u - o.halfWidth - w, o.u + o.halfWidth + w, o.height,
                    o.height + w, face + sign * .012f, .014f, salt + 2);
            // Reveal lining inside the opening.
            trim.dye = dyeFor(M::Plastic, {.72f, .73f, .74f});
            for (float sd : {-1.f, 1.f})
                wallBox(trim, M::Plastic, origin, tangent, normal, o.u + sd * o.halfWidth - (sd > 0 ? .01f : 0.f),
                        o.u + sd * o.halfWidth + (sd < 0 ? .01f : 0.f), 0, o.height, 0, th * .5f, salt + 7);
            trim.dye = {1, 1, 1};
        }
    }

    /// Inner-face decoration of one solid wall interval (t0..t1 full height).
    /// `full` = false: only the parts above an opening (string course / cornice).
    void innerDecor(const RoomPlan& room, Vec3 origin, Vec3 tangent, Vec3 normal, float t0, float t1, unsigned salt,
                    bool full = true) {
        if (!p.ornate || t1 - t0 < .05f) return;
        const float face = -th * .5f; // inner face across offset
        const float H = p.wallHeight;
        if (p.era == Era::Medieval) {
            // Projecting string course under the wall top.
            trim.dye = dyeFor(M::Stone, {.55f, .52f, .46f});
            wallBox(trim, M::Stone, origin, tangent, normal, t0, t1, H - .34f, H - .16f, face - .05f, .05f, salt);
            trim.dye = {1, 1, 1};
        } else if (p.era == Era::Antique) {
            // Pompeian dado (red ochre), a marble moulding and a two-step cornice.
            if (!full) {
                wallBox(trim, M::Marble, origin, tangent, normal, t0, t1, H - .32f, H - .14f, face - .04f, .04f, salt + 3);
                wallBox(trim, M::Marble, origin, tangent, normal, t0, t1, H - .14f, H, face - .09f, .09f, salt + 4);
                return;
            }
            trim.dye = dyeFor(M::Stone, {.55f, .17f, .12f});
            wallBox(trim, M::Stone, origin, tangent, normal, t0, t1, 0, .95f, face - .008f, .008f, salt);
            trim.dye = dyeFor(M::Stone, {.16f, .14f, .13f});
            wallBox(trim, M::Stone, origin, tangent, normal, t0, t1, 0, .16f, face - .02f, .02f, salt + 1);
            trim.dye = {1, 1, 1};
            wallBox(trim, M::Marble, origin, tangent, normal, t0, t1, .95f, 1.03f, face - .03f, .03f, salt + 2);
            wallBox(trim, M::Marble, origin, tangent, normal, t0, t1, H - .32f, H - .14f, face - .04f, .04f, salt + 3);
            wallBox(trim, M::Marble, origin, tangent, normal, t0, t1, H - .14f, H, face - .09f, .09f, salt + 4);
            // Ochre fresco panels above the dado.
            const float panelW = 1.6f;
            const int n = static_cast<int>((t1 - t0 - .3f) / (panelW + .35f));
            if (n > 0) {
                const float used = n * panelW + (n - 1) * .35f, s0 = (t0 + t1 - used) * .5f;
                trim.dye = dyeFor(M::Stone, room.room.type == DungeonRoomType::Hall ? Vec3{.62f, .2f, .14f} : Vec3{.78f, .58f, .3f});
                for (int i = 0; i < n; ++i) {
                    const float a = s0 + i * (panelW + .35f);
                    wallBox(trim, M::Stone, origin, tangent, normal, a, a + panelW, 1.35f, std::min(H - .6f, 2.9f),
                            face - .006f, .006f, salt + 10u + static_cast<unsigned>(i));
                }
                trim.dye = {1, 1, 1};
            }
        } else {
            // Skirting board, and a lighter upper wall band in living rooms.
            trim.dye = dyeFor(M::Plastic, {.22f, .23f, .25f});
            wallBox(trim, M::Plastic, origin, tangent, normal, t0, t1, 0, .1f, face - .012f, .012f, salt);
            if (!concrete(room)) {
                trim.dye = dyeFor(M::Plastic, {.42f, .52f, .56f});
                wallBox(trim, M::Plastic, origin, tangent, normal, t0, t1, .1f, 1.1f, face - .004f, .004f, salt + 1);
                trim.dye = dyeFor(M::Wood, {.5f, .38f, .26f});
                wallBox(trim, M::Wood, origin, tangent, normal, t0, t1, 1.1f, 1.16f, face - .016f, .016f, salt + 2);
            }
            trim.dye = {1, 1, 1};
        }
    }
    /// Pilasters / buttresses along the inner face, avoiding openings and stairs.
    void pilasters(const RoomPlan& room, int s, Vec3 origin, Vec3 tangent, Vec3 normal, float lo, float hi) {
        if (!p.ornate) return;
        const auto& side = room.sides[static_cast<std::size_t>(s)];
        const float spacing = p.era == Era::Modern ? 4.5f : 3.f;
        const int n = static_cast<int>((hi - lo) / spacing);
        if (n < 1 || p.era == Era::Modern) return;
        const float H = p.wallHeight, face = -th * .5f;
        for (int i = 1; i <= n; ++i) {
            const float u = lo + (hi - lo) * static_cast<float>(i) / static_cast<float>(n + 1);
            bool blocked = false;
            for (const auto& o : side.openings) blocked = blocked || std::fabs(u - o.u) < o.halfWidth + .6f;
            if (room.hasStair) {
                const Vec3 q = origin + tangent * u + normal * face;
                const Box3& b = room.stairBox;
                if (q.x > b.lo.x - .5f && q.x < b.hi.x + .5f && q.z > b.lo.z - .5f && q.z < b.hi.z + .5f) blocked = true;
            }
            if (room.hasHole) {
                const Vec3 q = origin + tangent * u + normal * face;
                if (q.x > room.hole.x0 - .5f && q.x < room.hole.x1 + .5f && q.z > room.hole.z0 - .5f && q.z < room.hole.z1 + .5f) blocked = true;
            }
            if (blocked) continue;
            const unsigned salt = 300u + static_cast<unsigned>(s * 16 + i);
            if (p.era == Era::Medieval) {
                // Stepped buttress with a chamfered cap.
                trim.dye = dyeFor(M::Stone, {.5f, .47f, .42f});
                trim.bevel = 2.f;
                wallBox(trim, M::Stone, origin, tangent, normal, u - .26f, u + .26f, 0, .5f, face - .17f, .17f, salt);
                wallBox(trim, M::Stone, origin, tangent, normal, u - .2f, u + .2f, .5f, H - .34f, face - .12f, .12f, salt + 1);
                wallBox(trim, M::Stone, origin, tangent, normal, u - .26f, u + .26f, H - .34f, H - .12f, face - .15f, .15f, salt + 2);
                trim.bevel = 1.f;
                trim.dye = {1, 1, 1};
            } else {
                // Marble pilaster: base, fluted shaft (three strips), capital.
                wallBox(trim, M::Marble, origin, tangent, normal, u - .27f, u + .27f, 0, .24f, face - .07f, .07f, salt);
                for (int f = -1; f <= 1; ++f)
                    wallBox(trim, M::Marble, origin, tangent, normal, u + f * .1f - .04f, u + f * .1f + .04f, .24f, H - .5f,
                            face - .045f, .045f, salt + 3u + static_cast<unsigned>(f + 1));
                wallBox(trim, M::Marble, origin, tangent, normal, u - .2f, u + .2f, .24f, H - .5f, face - .025f, .025f, salt + 1);
                wallBox(trim, M::Marble, origin, tangent, normal, u - .3f, u + .3f, H - .5f, H - .32f, face - .08f, .08f, salt + 2);
            }
        }
    }

    void buildRoom(RoomPlan& room) {
        const auto& r = room.room;
        const unsigned rs = r.id * 1000u;
        // Floors (minus the stairwell hole) and decoration.
        for (const Rect& q : subtract(room.inner, room.hasHole ? &room.hole : nullptr)) tiles(q, &room, rs + 1);
        // Foundation under the walls (keeps the outer silhouette closed).
        floors.dye = dyeFor(M::Stone, {.3f, .29f, .27f});
        for (int s = 0; s < 4; ++s) {
            const Rect& o = room.outer;
            const Rect& in = room.inner;
            const Rect band = s == 0 ? Rect{in.x1, o.z0, o.x1, o.z1} : s == 1 ? Rect{o.x0, o.z0, in.x0, o.z1}
                            : s == 2 ? Rect{in.x0, in.z1, in.x1, o.z1} : Rect{in.x0, o.z0, in.x1, in.z0};
            floors.box(M::Stone, {(band.x0 + band.x1) * .5f, -.1f, (band.z0 + band.z1) * .5f},
                       {(band.x1 - band.x0) * .5f, .1f, (band.z1 - band.z0) * .5f}, rs + 2u + static_cast<unsigned>(s));
        }
        floors.dye = {1, 1, 1};
        floorDecor(room);
        // Walls: x-sides span the full outer length, z-sides fit between them.
        for (int s = 0; s < 4; ++s) {
            auto& side = room.sides[static_cast<std::size_t>(s)];
            const float hx = (room.outer.x1 - room.outer.x0) * .5f, hz = (room.outer.z1 - room.outer.z0) * .5f;
            const Vec3 origin = r.center + side.normal * ((s < 2 ? hx : hz) - th * .5f);
            const float lo = s < 2 ? -hz : -(hx - th), hi = -lo;
            const float innerLo = s < 2 ? -(hz - th) : lo, innerHi = -innerLo;
            std::sort(side.openings.begin(), side.openings.end(), [](const Opening& a, const Opening& b) { return a.u < b.u; });
            float t = lo;
            const unsigned salt = rs + 10u * static_cast<unsigned>(s + 1);
            for (const auto& o : side.openings) {
                const float a = o.u - o.halfWidth, b = o.u + o.halfWidth;
                wallPiece(&room, origin, side.tangent, side.normal, t, a, 0, p.wallHeight, salt, lo);
                innerDecor(room, origin, side.tangent, side.normal, std::max(t, innerLo), a, salt + 3);
                wallPiece(&room, origin, side.tangent, side.normal, a, b, o.height, p.wallHeight, salt + 1, lo);
                if (!o.door) { openingFrame(origin, side.tangent, side.normal, o, -1.f, salt + 5); }
                if (p.ornate && p.era != Era::Modern)
                    innerDecor(room, origin, side.tangent, side.normal, a, b, salt + 4, false); // cornice above the opening
                t = b;
            }
            wallPiece(&room, origin, side.tangent, side.normal, t, hi, 0, p.wallHeight, salt + 2, lo);
            innerDecor(room, origin, side.tangent, side.normal, std::max(t, innerLo), innerHi, salt + 6);
            pilasters(room, s, origin, side.tangent, side.normal, innerLo + .8f, innerHi - .8f);
        }
        if (p.ceilings) {
            const Rect& o = room.outer;
            ceil.dye = p.era == Era::Modern ? dyeFor(M::Stone, {.82f, .82f, .8f}) : Vec3{1, 1, 1};
            ceil.box(p.era == Era::Medieval ? M::Wood : M::Stone, {(o.x0 + o.x1) * .5f, p.wallHeight + .1f, (o.z0 + o.z1) * .5f},
                     {(o.x1 - o.x0) * .5f, .1f, (o.z1 - o.z0) * .5f}, rs + 90);
            ceil.dye = {1, 1, 1};
        }
        columns(room);
        stairs(room);
    }

    void columns(const RoomPlan& room) {
        const float H = p.wallHeight;
        for (std::size_t i = 0; i < room.columns.size(); ++i) {
            const Vec3 q = room.columns[i];
            const unsigned salt = room.room.id * 1000u + 600u + static_cast<unsigned>(i) * 8u;
            if (p.era == Era::Medieval) {
                trim.dye = dyeFor(M::Stone, {.52f, .49f, .44f});
                trim.bevel = p.ornate ? 2.5f : 0.f;
                trim.box(M::Stone, q + Vec3{0, .2f, 0}, {.48f, .2f, .48f}, salt);
                trim.obox(M::Stone, rotY(q + Vec3{0, H * .5f, 0}, kPi * .25f), {.3f, H * .5f - .4f, .3f}, salt + 1);
                trim.box(M::Stone, q + Vec3{0, H - .2f, 0}, {.46f, .2f, .46f}, salt + 2);
                trim.bevel = 1.f;
                trim.dye = {1, 1, 1};
            } else if (p.era == Era::Antique) {
                const int segs = p.ornate ? 20 : 10;
                trim.box(M::Marble, q + Vec3{0, .08f, 0}, {.48f, .08f, .48f}, salt);
                trim.turned(M::Marble, q + Vec3{0, .16f, 0}, q + Vec3{0, .42f, 0}, {{0, .44f}, {.3f, .44f}, {.45f, .36f}, {.7f, .38f}, {1, .33f}}, segs, salt + 1);
                trim.turned(M::Marble, q + Vec3{0, .42f, 0}, q + Vec3{0, H - .5f, 0}, {{0, .32f}, {.35f, .33f}, {1, .27f}}, segs, salt + 2);
                trim.turned(M::Marble, q + Vec3{0, H - .5f, 0}, q + Vec3{0, H - .2f, 0}, {{0, .29f}, {.25f, .33f}, {.6f, .4f}, {1, .43f}}, segs, salt + 3);
                trim.box(M::Marble, q + Vec3{0, H - .1f, 0}, {.5f, .1f, .5f}, salt + 4);
            } else {
                trim.dye = dyeFor(M::Stone, {.62f, .63f, .63f});
                trim.box(M::Stone, q + Vec3{0, H * .5f, 0}, {.25f, H * .5f, .25f}, salt);
                trim.dye = dyeFor(M::Plastic, {.88f, .72f, .1f});
                trim.box(M::Plastic, q + Vec3{0, .55f, 0}, {.255f, .5f, .255f}, salt + 1);
                trim.dye = {1, 1, 1};
            }
        }
    }

    void steps(Builder& b, M m, Vec3 start, Vec3 dir, float width, int n, float run, float rise, bool down,
               unsigned salt) {
        // Solid stair: one block per step from the lower level to its tread.
        for (int i = 0; i < n; ++i) {
            const float top = down ? -rise * static_cast<float>(i + 1) : rise * static_cast<float>(i + 1);
            const float bottom = down ? -rise * static_cast<float>(n) - .05f : 0.f;
            const Vec3 c = start + dir * (run * (static_cast<float>(i) + .5f)) + Vec3{0, (top + bottom) * .5f, 0};
            const float hy = std::fabs(top - bottom) * .5f;
            const bool alongX = std::fabs(dir.x) > .5f;
            const Vec3 half = alongX ? Vec3{run * .5f, hy, width * .5f} : Vec3{width * .5f, hy, run * .5f};
            b.box(m, c, half, salt + static_cast<unsigned>(i));
            if (p.ornate && p.era != Era::Modern) {
                // Nosing: a slightly projecting tread slab.
                const Vec3 nc = start + dir * (run * (static_cast<float>(i) + .5f) - .02f) + Vec3{0, top - .025f, 0};
                const Vec3 nh = alongX ? Vec3{run * .5f + .02f, .025f, width * .5f + .01f} : Vec3{width * .5f + .01f, .025f, run * .5f + .02f};
                b.box(m, nc, nh, salt + 64u + static_cast<unsigned>(i));
            }
        }
    }
    M stairMaterial() const { return p.era == Era::Antique ? M::Marble : M::Stone; }
    void railing(Vec3 a, Vec3 b, float h, unsigned salt) {
        const Vec3 d = b - a;
        const float len = fuhgl::math::length(d);
        const int posts = std::max(2, static_cast<int>(len / (p.era == Era::Antique ? .32f : 1.1f)) + 1);
        if (p.era == Era::Medieval) {
            for (int i = 0; i < posts; ++i) {
                const Vec3 q = a + d * (static_cast<float>(i) / static_cast<float>(posts - 1));
                trim.box(M::Wood, q + Vec3{0, h * .5f, 0}, {.05f, h * .5f, .05f}, salt + static_cast<unsigned>(i));
            }
            trim.beam(M::Wood, a + Vec3{0, h, 0}, b + Vec3{0, h, 0}, .06f, .04f, salt + 40, {0, 1, 0});
            trim.beam(M::Wood, a + Vec3{0, h * .45f, 0}, b + Vec3{0, h * .45f, 0}, .04f, .03f, salt + 41, {0, 1, 0});
        } else if (p.era == Era::Antique) {
            for (int i = 0; i < posts; ++i) {
                const Vec3 q = a + d * (static_cast<float>(i) / static_cast<float>(posts - 1));
                trim.turned(M::Marble, q + Vec3{0, .08f, 0}, q + Vec3{0, h - .08f, 0},
                            {{0, .045f}, {.15f, .05f}, {.45f, .085f}, {.65f, .06f}, {.85f, .04f}, {1, .055f}}, p.ornate ? 10 : 6,
                            salt + static_cast<unsigned>(i));
            }
            trim.beam(M::Marble, a + Vec3{0, .04f, 0}, b + Vec3{0, .04f, 0}, .1f, .04f, salt + 40, {0, 1, 0});
            trim.beam(M::Marble, a + Vec3{0, h - .04f, 0}, b + Vec3{0, h - .04f, 0}, .1f, .04f, salt + 41, {0, 1, 0});
        } else {
            for (int i = 0; i < posts; ++i) {
                const Vec3 q = a + d * (static_cast<float>(i) / static_cast<float>(posts - 1));
                trim.cyl(M::Steel, q, q + Vec3{0, h, 0}, .025f, .025f, 8, salt + static_cast<unsigned>(i));
            }
            trim.cyl(M::Steel, a + Vec3{0, h, 0}, b + Vec3{0, h, 0}, .03f, .03f, 8, salt + 40);
            trim.cyl(M::Steel, a + Vec3{0, h * .5f, 0}, b + Vec3{0, h * .5f, 0}, .015f, .015f, 6, salt + 41);
        }
    }

    void stairs(RoomPlan& room) {
        const unsigned salt = room.room.id * 1000u + 700u;
        const float rise = .19f;
        if (room.hasStair) {
            // Entrance: a flight climbing out of the level (up to a wall top).
            const float width = 1.3f, L = room.stairLen;
            const int n = std::max(4, std::min(static_cast<int>((p.wallHeight - .2f) / rise), static_cast<int>(L / .27f)));
            const float run = L / static_cast<float>(n);
            const Vec3 start = room.stairStart, dir = room.stairDir;
            steps(floors, stairMaterial(), start, dir, width, n, run, rise, false, salt);
            const Vec3 left{dir.z, 0, -dir.x};
            for (int k = 0; k < 2; ++k) {
                if (!(k == 0 ? room.railLeft : room.railRight)) continue;
                const Vec3 off = left * ((k == 0 ? 1.f : -1.f) * (width * .5f - .06f));
                if (p.ornate) railing(start + off + dir * (run * .5f) + Vec3{0, rise, 0},
                                      start + off + dir * (L - run * .5f) + Vec3{0, rise * n, 0}, .9f, salt + 100u + static_cast<unsigned>(k) * 50u);
                else trim.beam(M::Stone, start + off + Vec3{0, rise + .45f, 0}, start + off + dir * L + Vec3{0, rise * n + .45f, 0},
                               .06f, .45f, salt + 190u + static_cast<unsigned>(k), {0, 1, 0});
            }
        }
        if (room.hasHole) {
            // Exit: a stairwell down through the floor.
            const Rect& h = room.hole;
            const bool alongX = (h.x1 - h.x0) > (h.z1 - h.z0);
            const float L = alongX ? h.x1 - h.x0 : h.z1 - h.z0, W = alongX ? h.z1 - h.z0 : h.x1 - h.x0;
            const int n = kWellSteps;
            const float run = std::min(.3f, (L - kWellLanding) / static_cast<float>(n));
            // The stair starts at the hole edge farther from the room center.
            const Vec3 cH{(h.x0 + h.x1) * .5f, 0, (h.z0 + h.z1) * .5f};
            const Vec3 toCenter = room.room.center - cH;
            const float sgn = (alongX ? toCenter.x : toCenter.z) >= 0 ? 1.f : -1.f;
            const Vec3 dir = alongX ? Vec3{sgn, 0, 0} : Vec3{0, 0, sgn};
            const Vec3 start = cH - dir * (L * .5f);
            steps(floors, stairMaterial(), start, dir, W - .02f, n, run, rise, true, salt);
            const float depth = rise * static_cast<float>(n);
            // Landing at the bottom, pit walls and a dark passage.
            const float landing = L - run * static_cast<float>(n);
            const Vec3 lc = start + dir * (run * static_cast<float>(n) + landing * .5f) + Vec3{0, -depth - .1f, 0};
            floors.box(stairMaterial(), lc, alongX ? Vec3{landing * .5f, .1f, W * .5f} : Vec3{W * .5f, .1f, landing * .5f}, salt + 90);
            walls.dye = dyeFor(M::Stone, p.era == Era::Modern ? Vec3{.5f, .5f, .5f} : Vec3{.4f, .38f, .34f});
            const float t = .2f;
            const float yc = (-.06f - depth - .2f) * .5f, hy = (depth + .2f - .06f) * .5f;
            walls.box(M::Stone, {(h.x0 + h.x1) * .5f, yc, h.z0 - t * .5f}, {(h.x1 - h.x0) * .5f + t, hy, t * .5f}, salt + 91);
            walls.box(M::Stone, {(h.x0 + h.x1) * .5f, yc, h.z1 + t * .5f}, {(h.x1 - h.x0) * .5f + t, hy, t * .5f}, salt + 92);
            walls.box(M::Stone, {h.x0 - t * .5f, yc, (h.z0 + h.z1) * .5f}, {t * .5f, hy, (h.z1 - h.z0) * .5f}, salt + 93);
            walls.box(M::Stone, {h.x1 + t * .5f, yc, (h.z0 + h.z1) * .5f}, {t * .5f, hy, (h.z1 - h.z0) * .5f}, salt + 94);
            walls.dye = {.06f, .06f, .07f};
            const Vec3 end = start + dir * L;
            walls.box(M::Stone, end - dir * .01f + Vec3{0, -depth + 1.f, 0}, alongX ? Vec3{.012f, 1.f, W * .32f} : Vec3{W * .32f, 1.f, .012f}, salt + 95);
            walls.dye = {1, 1, 1};
            // Railing around the opening except the stair head.
            const Vec3 side = alongX ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
            const float hw = W * .5f + .05f;
            if (p.ornate) {
                railing(start + side * hw + dir * .3f, start + side * hw + dir * L, .95f, salt + 200);
                railing(start - side * hw + dir * .3f, start - side * hw + dir * L, .95f, salt + 300);
                railing(start + dir * L - side * hw, start + dir * L + side * hw, .95f, salt + 400);
            } else {
                trim.box(M::Stone, start + dir * L + Vec3{0, .45f, 0}, alongX ? Vec3{.06f, .45f, hw} : Vec3{hw, .45f, .06f}, salt + 500);
            }
        }
    }

    void buildCorridor(const DungeonLevelPortal& portal) {
        const Vec3 dir = portal.direction;
        const Vec3 lat = Vec3{std::fabs(dir.z), 0, std::fabs(dir.x)};
        const float halfLen = p.corridorLength * .5f, w = portal.width * .5f, wallH = std::min(p.wallHeight, portal.height + .55f);
        const unsigned salt = 90000u + portal.id * 100u;
        // Floor from inner face to inner face (thresholds through the room walls).
        const float reach = halfLen + th;
        const Vec3 a = portal.position - dir * reach - lat * w, b = portal.position + dir * reach + lat * w;
        tiles({std::min(a.x, b.x), std::min(a.z, b.z), std::max(a.x, b.x), std::max(a.z, b.z)}, nullptr, salt);
        // Side walls fill the gap between the rooms' outer faces.
        for (float sgn : {-1.f, 1.f}) {
            const Vec3 origin = portal.position + lat * (sgn * (w + th * .5f));
            const Vec3 normal = lat * sgn; // outward from the passage
            wallPiece(nullptr, origin, dir, normal, -halfLen, halfLen, 0, wallH, salt + (sgn > 0 ? 1u : 2u), -halfLen);
            floors.dye = dyeFor(M::Stone, {.3f, .29f, .27f});
            const Vec3 f = origin + Vec3{0, -.1f, 0};
            floors.box(M::Stone, f, std::fabs(dir.x) > .5f ? Vec3{halfLen, .1f, th * .5f} : Vec3{th * .5f, .1f, halfLen}, salt + 5);
            floors.dye = {1, 1, 1};
        }
        if (p.ceilings) {
            const Vec3 cc = portal.position + Vec3{0, wallH + .1f, 0};
            ceil.box(M::Stone, cc, std::fabs(dir.x) > .5f ? Vec3{halfLen, .1f, w + th} : Vec3{w + th, .1f, halfLen}, salt + 9);
        }
        // A lintel above the corridor where it is lower than the room walls is part of the room walls.
    }
};

// ------------------------------------------------------------------ furnishing
class Furnisher {
public:
    Furnisher(Ctx& ctx) : c(ctx), p(ctx.p), cat(catalog(ctx.p.era)) {}

    void furnish() {
        for (auto& room : c.rooms) {
            RoomPlan& r = room;
            switch (r.room.type) {
            case DungeonRoomType::Entrance: entrance(r); break;
            case DungeonRoomType::Exit: exitRoom(r); break;
            case DungeonRoomType::Hall: hall(r); break;
            case DungeonRoomType::Chamber: chamber(r); break;
            case DungeonRoomType::Storage: storage(r); break;
            case DungeonRoomType::Vault: vault(r); break;
            case DungeonRoomType::Workshop: workshop(r); break;
            case DungeonRoomType::Chapel: chapel(r); break;
            case DungeonRoomType::Prison: prison(r); break;
            case DungeonRoomType::Kitchen: kitchen(r); break;
            case DungeonRoomType::Refectory: refectory(r); break;
            case DungeonRoomType::Armory: armory(r); break;
            case DungeonRoomType::Library: library(r); break;
            case DungeonRoomType::Crypt: crypt(r); break;
            }
            fill(r);
            ensureLight(r);
        }
    }

private:
    Ctx& c;
    const DungeonLevelParams& p;
    const EraCatalog& cat;
    unsigned counter = 0;

    unsigned nextSeed(const RoomPlan& r) { return hash32(p.seed * 0x9E3779B1U ^ (r.room.id * 7919u + (++counter) * 104729u)); }
    int pick(const std::vector<int>& v, const RoomPlan& r, unsigned salt) {
        if (v.empty()) return -1;
        return v[static_cast<std::size_t>(hashf(p.seed, 400u + salt, r.room.id * 31u + counter) * static_cast<float>(v.size())) % v.size()];
    }
    bool inside(const RoomPlan& r, const Box3& b) const {
        return b.lo.x >= r.inner.x0 + .02f && b.hi.x <= r.inner.x1 - .02f && b.lo.z >= r.inner.z0 + .02f &&
               b.hi.z <= r.inner.z1 - .02f && b.hi.y <= p.wallHeight - .05f;
    }
    bool freeAt(const RoomPlan& r, const Box3& b, float margin) const {
        if (!inside(r, b)) return false;
        for (const auto& o : r.occupied) if (b.overlaps(o, margin)) return false;
        return true;
    }
    int commit(RoomPlan& r, DungeonPropPlacement pl, const PropInfo& info, int support = -1) {
        const Box3 box = placedBox(info.bounds, pl.position, pl.yaw);
        pl.footprint = {box.lo, box.hi};
        pl.room = r.room.id;
        if (support < 0) r.occupied.push_back(box);
        for (const auto& h : info.lights) {
            DungeonLevelLight l;
            l.position = rotateYaw(h.position, pl.yaw) + pl.position;
            l.color = h.color; l.intensity = h.intensity; l.radius = h.radius; l.flicker = h.flicker;
            l.room = r.room.id;
            c.out.lights.push_back(l);
        }
        c.out.props.push_back(pl);
        return static_cast<int>(c.out.props.size() - 1);
    }

    // ---- placement strategies; all try a bounded candidate list
    /// Back against a wall (local -Z to the wall), facing into the room. y = base height.
    int againstWall(RoomPlan& r, int kind, float y = 0, float gap = .03f, bool mount = false) {
        if (kind < 0) return -1;
        auto pl = makePlacement(p.era, kind, nextSeed(r));
        const PropInfo info = propInfo(pl);
        if (!info.ok) return -1;
        const unsigned rot = static_cast<unsigned>(hashf(p.seed, 500, r.room.id * 97u + counter) * 4.f) % 4u;
        const float step = .35f;
        const float phase = hashf(p.seed, 501, r.room.id * 89u + counter);
        for (unsigned k = 0; k < 4; ++k) {
            const int s = static_cast<int>((k + rot) % 4u);
            const auto& side = r.sides[static_cast<std::size_t>(s)];
            const Vec3 inward = side.normal * -1.f;
            const float halfLen = s < 2 ? (r.inner.z1 - r.inner.z0) * .5f : (r.inner.x1 - r.inner.x0) * .5f;
            const float faceDist = s < 2 ? (r.inner.x1 - r.inner.x0) * .5f : (r.inner.z1 - r.inner.z0) * .5f;
            const int n = static_cast<int>(2 * halfLen / step);
            for (int i = 0; i < n; ++i) {
                const float u = -halfLen + std::fmod((static_cast<float>(i) + phase * static_cast<float>(n)) * step, 2 * halfLen);
                const Vec3 face = r.room.center + side.tangent * u + side.normal * faceDist;
                const float back = mount ? 0.f : -info.bounds.minimum.z;
                pl.yaw = yawFacing(inward);
                pl.position = face + inward * (back + gap) + Vec3{0, y, 0};
                if (freeAt(r, placedBox(info.bounds, pl.position, pl.yaw), .08f)) return commit(r, pl, info);
            }
        }
        return -1;
    }
    /// Free-standing near the room center (or the given anchor), axis-aligned yaw.
    int centered(RoomPlan& r, int kind, Vec3 anchor, float yaw, float margin = .15f) {
        if (kind < 0) return -1;
        auto pl = makePlacement(p.era, kind, nextSeed(r));
        const PropInfo info = propInfo(pl);
        if (!info.ok) return -1;
        pl.yaw = yaw;
        // Spiral of offsets around the anchor.
        for (int ring = 0; ring < 9; ++ring) {
            const int m = ring == 0 ? 1 : ring * 8;
            for (int i = 0; i < m; ++i) {
                const float a = kTwoPi * (static_cast<float>(i) + .5f * static_cast<float>(ring & 1)) / static_cast<float>(m);
                const Vec3 off = ring == 0 ? Vec3{} : Vec3{dm::cos(a), 0, dm::sin(a)} * (.45f * static_cast<float>(ring));
                pl.position = anchor + off;
                if (freeAt(r, placedBox(info.bounds, pl.position, pl.yaw), margin)) return commit(r, pl, info);
            }
        }
        return -1;
    }
    /// Cluster near a corner with loose yaw (containers, tools on the floor).
    int nearCorner(RoomPlan& r, int kind, int corner, float spread = 1.f) {
        if (kind < 0) return -1;
        auto pl = makePlacement(p.era, kind, nextSeed(r));
        const PropInfo info = propInfo(pl);
        if (!info.ok) return -1;
        const Vec3 cpos{(corner & 1) ? r.inner.x1 : r.inner.x0, 0, (corner & 2) ? r.inner.z1 : r.inner.z0};
        const float sx = (corner & 1) ? -1.f : 1.f, sz = (corner & 2) ? -1.f : 1.f;
        const float yaw0 = yawFacing(fuhgl::math::normalize(Vec3{sx, 0, sz})) +
                           (hashf(p.seed, 600, r.room.id * 13u + counter) - .5f) * 1.6f * spread;
        const float rx = std::max(-info.bounds.minimum.x, info.bounds.maximum.x);
        const float rz = std::max(-info.bounds.minimum.z, info.bounds.maximum.z);
        const float rad = std::sqrt(rx * rx + rz * rz);
        for (int d = 0; d < 12; ++d) for (int i = 0; i <= d; ++i) {
            const float ox = .04f + rad + .42f * static_cast<float>(i), oz = .04f + rad + .42f * static_cast<float>(d - i);
            pl.position = cpos + Vec3{sx * ox, 0, sz * oz};
            pl.yaw = yaw0 + .35f * static_cast<float>((i + d) % 3 - 1) * spread;
            if (freeAt(r, placedBox(info.bounds, pl.position, pl.yaw), .06f)) return commit(r, pl, info);
        }
        return -1;
    }
    /// On top of a placed table: position on its surface socket.
    int onSurface(RoomPlan& r, int kind, int table, float along) {
        if (kind < 0 || table < 0) return -1;
        const auto& t = c.out.props[static_cast<std::size_t>(table)];
        PropInfo tinfo = propInfo(t);
        const AssetSocket* s = findSocket(tinfo, "surface");
        if (!s) return -1;
        auto pl = makePlacement(p.era, kind, nextSeed(r));
        const PropInfo info = propInfo(pl);
        if (!info.ok) return -1;
        const float hx = std::min(tinfo.bounds.maximum.x, -tinfo.bounds.minimum.x) - std::max(info.bounds.maximum.x, -info.bounds.minimum.x) - .04f;
        if (hx <= 0) return -1;
        const Vec3 local{along * hx, s->position.y, s->position.z};
        pl.position = rotateYaw(local, t.yaw) + t.position;
        pl.yaw = t.yaw + (hashf(p.seed, 700, r.room.id * 7u + counter) - .5f) * .8f;
        // Desk lamps reach over the edge: keep their footprint above the top.
        const Box3 b = placedBox(info.bounds, pl.position, pl.yaw);
        const Box3 tb{t.footprint.minimum, t.footprint.maximum};
        if (b.lo.x < tb.lo.x - .05f || b.hi.x > tb.hi.x + .05f || b.lo.z < tb.lo.z - .05f || b.hi.z > tb.hi.z + .05f) {
            pl.yaw = t.yaw;
            const Box3 b2 = placedBox(info.bounds, pl.position, pl.yaw);
            if (b2.lo.x < tb.lo.x - .05f || b2.hi.x > tb.hi.x + .05f || b2.lo.z < tb.lo.z - .05f || b2.hi.z > tb.hi.z + .05f) return -1;
        }
        const int idx = commit(r, pl, info, table);
        c.out.props.back().support = table;
        return idx;
    }
    /// Seats around a table, facing it.
    void seatsAround(RoomPlan& r, int table, int count, bool frontOnly) {
        if (table < 0) return;
        const auto t = c.out.props[static_cast<std::size_t>(table)];
        const Box3 tb{t.footprint.minimum, t.footprint.maximum};
        const Vec3 tc = (tb.lo + tb.hi) * .5f;
        const Vec3 fwd = rotateYaw({0, 0, 1}, t.yaw), right = rotateYaw({1, 0, 0}, t.yaw);
        const float hz = std::fabs(fuhgl::math::dot(tb.hi - tb.lo, fwd)) * .5f;
        const float hx = std::fabs(fuhgl::math::dot(tb.hi - tb.lo, right)) * .5f;
        struct Slot { Vec3 pos, face; };
        std::vector<Slot> slots;
        for (float sgn : {1.f, -1.f}) {
            if (frontOnly && sgn < 0) continue;
            for (float a : {-.45f, .45f, 0.f}) slots.push_back({tc + fwd * (sgn * hz) + right * (a * hx), fwd * -sgn});
        }
        if (!frontOnly) for (float sgn : {1.f, -1.f}) slots.push_back({tc + right * (sgn * hx), right * -sgn});
        int placed = 0;
        for (const auto& s : slots) {
            if (placed >= count) break;
            const int kind = pick(cat.seat, r, 31);
            if (kind < 0) return;
            auto pl = makePlacement(p.era, kind, nextSeed(r));
            const PropInfo info = propInfo(pl);
            if (!info.ok) continue;
            pl.yaw = yawFacing(s.face);
            // Seat just off the table edge (s.pos), facing it.
            pl.position = s.pos - s.face * (info.bounds.maximum.z + .06f);
            if (freeAt(r, placedBox(info.bounds, pl.position, pl.yaw), .02f)) { commit(r, pl, info); ++placed; }
        }
    }
    /// Hanging light under the ceiling with a suspension rod in the trim mesh.
    int hanging(RoomPlan& r, Vec3 anchor) {
        if (!p.ceilings || cat.hangLight.empty()) return -1;
        auto pl = makePlacement(p.era, pick(cat.hangLight, r, 41), nextSeed(r));
        const PropInfo info = propInfo(pl);
        if (!info.ok) return -1;
        const float drop = std::max(.4f, p.wallHeight - 2.3f - info.bounds.maximum.y);
        pl.position = anchor + Vec3{0, p.wallHeight - drop - info.bounds.maximum.y, 0};
        pl.yaw = 0;
        if (pl.position.y < 2.f) return -1;
        const Box3 b = placedBox(info.bounds, pl.position, pl.yaw);
        for (const auto& o : r.occupied) if (b.overlaps(o, .05f)) return -1;
        const int idx = commit(r, pl, info);
        // The suspension (a chain/rod up to the ceiling) belongs to the placement's room trim.
        suspensions.push_back({pl.position + Vec3{0, info.bounds.maximum.y, 0}, p.wallHeight});
        return idx;
    }
    int lightNearWall(RoomPlan& r) {
        if (!cat.wallLight.empty()) {
            const int kind = pick(cat.wallLight, r, 51);
            const float y = p.era == Era::Modern ? 1.75f : 1.45f;
            return againstWall(r, kind, y, .03f, true);
        }
        return againstWall(r, pick(cat.floorLight, r, 52), 0, .25f);
    }

public:
    struct Suspension { Vec3 from; float to; };
    std::vector<Suspension> suspensions;

private:
    void ensureLight(RoomPlan& r) {
        const bool lit = std::any_of(c.out.lights.begin(), c.out.lights.end(), [&](const DungeonLevelLight& l) { return l.room == r.room.id; });
        if (lit) return;
        if (lightNearWall(r) >= 0) return;
        for (int corner = 0; corner < 4; ++corner) if (nearCorner(r, pick(cat.floorLight, r, 53), corner, 0) >= 0) return;
        centered(r, pick(cat.floorLight, r, 54), r.room.center, 0, .05f);
    }
    /// Larger rooms get one extra round of furnishing per additional cell.
    void fill(RoomPlan& r) {
        const int extra = r.room.cellsX * r.room.cellsZ - 1;
        const auto t = r.room.type;
        for (int i = 0; i < extra; ++i) {
            const unsigned k = static_cast<unsigned>(i) * 8u;
            const int corner = static_cast<int>(hashf(p.seed, 810u + k, r.room.id) * 4.f) & 3;
            if (t == DungeonRoomType::Chapel || t == DungeonRoomType::Prison || t >= DungeonRoomType::Refectory) {
                // Bigger chapels and prisons get light, not clutter (pews and cells scale in their own routines).
                lightNearWall(r);
                continue;
            }
            if (t == DungeonRoomType::Hall || t == DungeonRoomType::Chamber || t == DungeonRoomType::Kitchen) {
                const Vec3 anchor{r.inner.x0 + (r.inner.x1 - r.inner.x0) * (.2f + .6f * hashf(p.seed, 811u + k, r.room.id)), 0,
                                  r.inner.z0 + (r.inner.z1 - r.inner.z0) * (.2f + .6f * hashf(p.seed, 812u + k, r.room.id))};
                const int table = centered(r, pick(cat.table, r, 60u + k), anchor, longYaw(r), .9f);
                seatsAround(r, table, 2, p.era == Era::Modern);
                onSurface(r, pick(cat.surfaceLight, r, 61u + k), table, .4f);
                againstWall(r, pick(i % 2 ? cat.lounge : cat.store, r, 62u + k));
            } else if (t == DungeonRoomType::Workshop) {
                centered(r, pick(cat.work, r, 63u + k), r.room.center, longYaw(r), .4f);
                nearCorner(r, pick(cat.tools, r, 64u + k), corner, 2.f);
            }
            for (int j = 0; j < 2; ++j) nearCorner(r, pick(cat.bulk, r, 65u + k + static_cast<unsigned>(j)), corner);
            nearCorner(r, pick(cat.small, r, 67u + k), corner);
            againstWall(r, pick(t == DungeonRoomType::Vault || t == DungeonRoomType::Exit ? cat.chest : cat.store, r, 68u + k));
            lightNearWall(r);
        }
    }
    float longYaw(const RoomPlan& r) const {
        return (r.inner.x1 - r.inner.x0) >= (r.inner.z1 - r.inner.z0) ? 0.f : kPi * .5f;
    }

    void entrance(RoomPlan& r) {
        lightNearWall(r);
        lightNearWall(r);
        const int corner = static_cast<int>(hashf(p.seed, 801, r.room.id) * 4.f) & 3;
        nearCorner(r, pick(cat.bulk, r, 1), corner);
        nearCorner(r, pick(cat.bulk, r, 2), corner);
        nearCorner(r, pick(cat.small, r, 3), corner);
        againstWall(r, pick(cat.chest, r, 4));
        againstWall(r, pick(cat.lounge, r, 5));
    }
    void exitRoom(RoomPlan& r) {
        lightNearWall(r);
        againstWall(r, pick(cat.floorLight, r, 4), 0, .25f);
        againstWall(r, pick(cat.chest, r, 5));
        nearCorner(r, pick(cat.bulk, r, 6), static_cast<int>(hashf(p.seed, 802, r.room.id) * 4.f) & 3);
    }
    void hall(RoomPlan& r) {
        const bool big = r.room.cellsX * r.room.cellsZ >= 4;
        const float yaw = longYaw(r);
        if (!cat.throne.empty()) againstWall(r, cat.throne.front());
        const Vec3 axis = yaw == 0.f ? Vec3{1, 0, 0} : Vec3{0, 0, 1};
        const float span = (yaw == 0.f ? r.inner.x1 - r.inner.x0 : r.inner.z1 - r.inner.z0) * .22f;
        const bool two = r.room.cellsX * r.room.cellsZ >= 2;
        for (int i = 0; i < (two ? 2 : 1); ++i) {
            const Vec3 anchor = r.room.center + axis * (two ? (i ? span : -span) : 0.f);
            const int table = centered(r, pick(cat.table, r, 7), anchor, yaw, .9f);
            seatsAround(r, table, 3, p.era == Era::Modern);
            onSurface(r, pick(cat.surfaceLight, r, 8), table, -.5f);
            onSurface(r, pick(cat.small, r, 9), table, .5f);
            hanging(r, anchor);
        }
        againstWall(r, pick(cat.store, r, 10));
        againstWall(r, pick(cat.store, r, 11));
        againstWall(r, pick(cat.lounge, r, 12));
        for (int i = 0; i < (big ? 4 : 3); ++i) lightNearWall(r);
        for (int corner = 0; corner < 4; corner += 3) nearCorner(r, pick(cat.floorLight, r, 13), corner, 0);
        for (int corner = 1; corner < 3; ++corner) {
            nearCorner(r, pick(cat.bulk, r, 14), corner);
            nearCorner(r, pick(cat.small, r, 15), corner);
        }
    }
    void chamber(RoomPlan& r) {
        againstWall(r, pick(cat.bed, r, 14));
        againstWall(r, pick(cat.chest, r, 15));
        againstWall(r, pick(cat.store, r, 16));
        againstWall(r, pick(cat.lounge, r, 19));
        nearCorner(r, pick(cat.small, r, 20), static_cast<int>(hashf(p.seed, 809, r.room.id) * 4.f) & 3);
        const int table = centered(r, pick(cat.table, r, 17), r.room.center, longYaw(r), .7f);
        seatsAround(r, table, 1, true);
        onSurface(r, pick(cat.surfaceLight, r, 18), table, .4f);
        lightNearWall(r);
        hanging(r, r.room.center);
    }
    void storage(RoomPlan& r) {
        const int first = static_cast<int>(hashf(p.seed, 803, r.room.id) * 4.f) & 3;
        for (int k = 0; k < 3; ++k) {
            const int corner = (first + k * (k == 1 ? 3 : 1)) & 3;
            const int n = 2 + static_cast<int>(hashf(p.seed, 804, r.room.id * 4u + static_cast<unsigned>(k)) * 3.f);
            for (int i = 0; i < n; ++i) nearCorner(r, pick(cat.bulk, r, 20 + static_cast<unsigned>(i)), corner);
            nearCorner(r, pick(cat.small, r, 25), corner);
        }
        againstWall(r, pick(cat.store, r, 26));
        for (int i = 0; i < 2; ++i) nearCorner(r, pick(cat.tools, r, 27 + static_cast<unsigned>(i)), (first + 2) & 3, 2.f);
        if (hashf(p.seed, 805, r.room.id) < .6f) centered(r, pick(cat.floorDoor, r, 29), r.room.center, 0, .3f);
        lightNearWall(r);
    }
    void workshop(RoomPlan& r) {
        const float yaw = longYaw(r);
        const int bench = centered(r, pick(cat.table, r, 30), r.room.center, yaw, .8f);
        seatsAround(r, bench, 1, true);
        onSurface(r, pick(cat.tools, r, 31), bench, -.4f);
        onSurface(r, pick(cat.tools, r, 32), bench, .45f);
        onSurface(r, pick(cat.surfaceLight, r, 33), bench, 0.f);
        const Vec3 off = yaw == 0.f ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
        const float d = (yaw == 0.f ? r.inner.z1 - r.inner.z0 : r.inner.x1 - r.inner.x0) * .3f;
        centered(r, pick(cat.work, r, 34), r.room.center + off * d, yaw, .4f);
        const int corner = static_cast<int>(hashf(p.seed, 806, r.room.id) * 4.f) & 3;
        for (int i = 0; i < 3; ++i) nearCorner(r, pick(cat.tools, r, 35 + static_cast<unsigned>(i)), corner, 2.f);
        nearCorner(r, pick(cat.bulk, r, 38), (corner + 1) & 3);
        nearCorner(r, pick(cat.small, r, 39), (corner + 1) & 3);
        againstWall(r, pick(cat.store, r, 40));
        lightNearWall(r);
        againstWall(r, pick(cat.floorLight, r, 41), 0, .25f);
    }
    void vault(RoomPlan& r) {
        for (int i = 0; i < 3; ++i) againstWall(r, pick(cat.chest, r, 42 + static_cast<unsigned>(i)));
        const int corner = static_cast<int>(hashf(p.seed, 807, r.room.id) * 4.f) & 3;
        nearCorner(r, pick(cat.bulk, r, 45), corner);
        nearCorner(r, pick(cat.bulk, r, 46), corner);
        if (hashf(p.seed, 808, r.room.id) < .4f) centered(r, pick(cat.floorDoor, r, 47), r.room.center, 0, .3f);
        lightNearWall(r);
    }

    // ---- PA-1b v2: chapel, prison and kitchen
    /// First choice, or the fallback list when the era has no special prop for it.
    int pickOr(const std::vector<int>& primary, const std::vector<int>& fallback, const RoomPlan& r, unsigned salt) {
        return primary.empty() ? pick(fallback, r, salt) : pick(primary, r, salt);
    }
    /// One exact spot (no search): returns the placement index or -1.
    int placeAt(RoomPlan& r, int kind, Vec3 pos, float yaw, float margin = .05f) {
        if (kind < 0) return -1;
        auto pl = makePlacement(p.era, kind, nextSeed(r));
        const PropInfo info = propInfo(pl);
        if (!info.ok) return -1;
        pl.position = pos; pl.yaw = yaw;
        if (!freeAt(r, placedBox(info.bounds, pl.position, pl.yaw), margin)) return -1;
        return commit(r, pl, info);
    }
    /// Against one given wall side near tangent offset u0 (tries u0, then both ways in 0.2 m steps).
    int againstSide(RoomPlan& r, int s, int kind, float u0, float y = 0, float gap = .03f, bool mount = false) {
        if (kind < 0) return -1;
        auto pl = makePlacement(p.era, kind, nextSeed(r));
        const PropInfo info = propInfo(pl);
        if (!info.ok) return -1;
        const auto& side = r.sides[static_cast<std::size_t>(s)];
        const Vec3 inward = side.normal * -1.f;
        const float halfLen = s < 2 ? (r.inner.z1 - r.inner.z0) * .5f : (r.inner.x1 - r.inner.x0) * .5f;
        const float faceDist = s < 2 ? (r.inner.x1 - r.inner.x0) * .5f : (r.inner.z1 - r.inner.z0) * .5f;
        const float back = mount ? 0.f : -info.bounds.minimum.z;
        pl.yaw = yawFacing(inward);
        for (int k = 0; k < 30; ++k) {
            const float u = u0 + ((k % 2) ? 1.f : -1.f) * .2f * static_cast<float>((k + 1) / 2);
            if (std::fabs(u) > halfLen) continue;
            const Vec3 face = r.room.center + side.tangent * u + side.normal * faceDist;
            pl.position = face + inward * (back + gap) + Vec3{0, y, 0};
            if (freeAt(r, placedBox(info.bounds, pl.position, pl.yaw), .08f)) return commit(r, pl, info);
        }
        return -1;
    }

    /// Long axis of a room (unit), its half length and the half width across.
    struct Nave { Vec3 axis, across; float half, side; };
    Nave naveOf(const RoomPlan& r) const {
        const float hx = (r.inner.x1 - r.inner.x0) * .5f, hz = (r.inner.z1 - r.inner.z0) * .5f;
        return hx >= hz ? Nave{{1, 0, 0}, {0, 0, 1}, hx, hz} : Nave{{0, 0, 1}, {1, 0, 0}, hz, hx};
    }
    /// The end of the nave (+1/-1) whose wall has no opening near its middle; 0 = none.
    float quietEnd(const RoomPlan& r, const Nave& n) const {
        const float first = hashf(p.seed, 830, r.room.id) < .5f ? 1.f : -1.f;
        for (const float e : {first, -first}) {
            bool free = true;
            for (const auto& o : r.sides[static_cast<std::size_t>(sideOf(n.axis * e))].openings) free = free && std::fabs(o.u) > o.halfWidth + 2.f;
            if (free) return e;
        }
        return 0.f;
    }
    /// A great sanctuary: altar at the quiet end, candles, pews on both sides of the aisle. False: no place for the altar.
    bool sanctuary(RoomPlan& r) {
        const Nave n = naveOf(r);
        const float end = quietEnd(r, n);
        if (end == 0.f) return false;
        const Vec3 toAltar = n.axis * end, back = toAltar * -1.f;
        const Vec3 altarAt = r.room.center + toAltar * (n.half - 1.5f);
        const int altar = placeAt(r, pickOr(cat.altar, cat.table, r, 100u), altarAt, yawFacing(back));
        onSurface(r, pick(cat.surfaceLight, r, 101u), altar, -.6f);
        onSurface(r, pick(cat.surfaceLight, r, 102u), altar, .6f);
        for (const float s : {-1.f, 1.f})
            for (const float d : {1.2f, 4.f})
                placeAt(r, pick(cat.floorLight, r, 103u), altarAt + back * (d - 1.2f) + n.across * (s * 2.4f), yawFacing(back));
        placeAt(r, pickOr(cat.pulpit, cat.throne, r, 104u), altarAt + back * 1.6f + n.across * 3.4f, yawFacing(back), .1f);
        const float lanes[] = {-7.4f, -5.5f, -3.6f, -1.75f, 1.75f, 3.6f, 5.5f, 7.4f};
        for (const float s : {-1.f, 1.f}) // stone guardians look at the altar and down the nave
            if (!cat.statue.empty()) {
                placeAt(r, cat.statue.front(), altarAt + n.across * (s * 4.6f), yawFacing(back));
                placeAt(r, cat.statue.front(), r.room.center + back * (n.half - 1.2f) + n.across * (s * 3.f), yawFacing(toAltar));
            }
        for (float at = -n.half + 2.f; at < n.half - 5.5f; at += 1.45f) {
            const Vec3 row = r.room.center + toAltar * at;
            for (const float lane : lanes)
                if (std::fabs(lane) < n.side - 1.6f && std::hypot(at, lane) > 3.f && hashf(p.seed, 831, r.room.id * 977u + counter) > .55f * p.decay)
                    placeAt(r, pick(cat.lounge, r, 105u), row + n.across * lane, yawFacing(toAltar));
                else ++counter; // rows with gaps: some pews are gone
        }
        for (int i = 0; i < 2; ++i) lightNearWall(r);
        return true;
    }
    /// Racks and armour along the walls, trophies above, straw men to train on in the middle.
    void armory(RoomPlan& r) {
        const int cells = r.room.cellsX * r.room.cellsZ;
        const bool special = !cat.rack.empty();
        for (int i = 0; i < 2 + 2 * cells; ++i) againstWall(r, special ? cat.rack.front() : pick(cat.store, r, 120u));
        for (int i = 0; i < 2 + cells; ++i) againstWall(r, special ? cat.armor.front() : pick(cat.tools, r, 121u));
        if (special) for (int i = 0; i < 2 + cells; ++i) againstWall(r, cat.trophy.front(), 1.75f, .02f, true);
        const Nave n = naveOf(r);
        for (int i = 0; i < 1 + cells && special; ++i)
            centered(r, cat.dummy.front(), r.room.center + n.axis * ((hashf(p.seed, 840, r.room.id * 7u + static_cast<unsigned>(i)) - .5f) * n.half) + n.across * ((i % 2 ? .3f : -.3f) * n.side),
                     kTwoPi * hashf(p.seed, 841, r.room.id * 7u + static_cast<unsigned>(i)), .7f);
        againstWall(r, pick(cat.chest, r, 122u));
        centered(r, pick(cat.work, r, 123u), r.room.center, longYaw(r), .5f);
        for (int corner = 0; corner < 4; corner += 3) nearCorner(r, pick(cat.bulk, r, 124u), corner);
        for (int i = 0; i < 2; ++i) lightNearWall(r);
    }
    /// Bookcases at the walls and, in larger rooms, back to back in rows; desks with light to read by.
    void library(RoomPlan& r) {
        const int cells = r.room.cellsX * r.room.cellsZ, kind = cat.books.empty() ? pick(cat.store, r, 130u) : cat.books.front();
        const Nave n = naveOf(r);
        for (int i = 0; i < 4 + 2 * cells; ++i) againstWall(r, kind);
        if (cells >= 2)
            for (float at = -n.half + 3.f; at < n.half - 2.f; at += 3.4f)
                for (const float s : {-1.f, 1.f})
                    for (const float back : {-1.f, 1.f})
                        for (const float beside : {-.86f, .86f})
                            placeAt(r, kind, r.room.center + n.axis * (at + back * .21f) + n.across * (s * n.side * .48f + beside), yawFacing(n.axis * back), 0.f);
        const int table = centered(r, pick(cat.table, r, 131u), r.room.center, longYaw(r), .8f);
        seatsAround(r, table, 2, false);
        onSurface(r, pick(cat.surfaceLight, r, 132u), table, -.4f);
        for (int i = 0; i < cells; ++i) centered(r, pickOr(cat.pulpit, cat.seat, r, 133u), r.room.center + n.axis * ((i % 2 ? .5f : -.5f) * n.half), yawFacing(n.across), .5f);
        for (int i = 0; i < 2; ++i) lightNearWall(r);
    }
    /// Sarcophagi in two rows along the room with an aisle between them, statues at the walls.
    void crypt(RoomPlan& r) {
        const Nave n = naveOf(r);
        const int tomb = cat.tomb.empty() ? pick(cat.chest, r, 140u) : cat.tomb.front();
        const int lanes = n.side > 3.2f ? 2 : 1;
        for (float at = -n.half + 2.2f; at <= n.half - 2.2f; at += 2.6f)
            for (int lane = 0; lane < lanes; ++lane) {
                const float s = lanes == 1 ? 0.f : lane ? 1.f : -1.f;
                if (lanes == 1 && std::fabs(at) < 1.f) continue;
                placeAt(r, tomb, r.room.center + n.axis * at + n.across * (s * std::min(n.side * .5f, 3.4f)), yawFacing(n.axis), .25f);
            }
        for (int i = 0; i < 2 + r.room.cellsX * r.room.cellsZ; ++i) againstWall(r, cat.statue.empty() ? pick(cat.floorLight, r, 141u) : cat.statue.front(), 0, .12f);
        for (int corner = 0; corner < 4; corner += 3) nearCorner(r, pick(cat.floorLight, r, 142u), corner, 0);
        lightNearWall(r);
    }
    /// A dining hall: rows of long tables with benches, a high table across the quiet end, a hearth.
    void refectory(RoomPlan& r) {
        const Nave n = naveOf(r);
        if (!cat.hearth.empty()) againstWall(r, cat.hearth.front());
        const float end = quietEnd(r, n);
        const float along = yawFacing(n.across), across = yawFacing(n.axis);
        float from = -n.half + 1.6f, to = n.half - 1.6f;
        if (end != 0.f) { // whoever sits here sees the whole hall
            const Vec3 seat = r.room.center + n.axis * (end * (n.half - 1.2f));
            const int high = placeAt(r, pick(cat.table, r, 110u), seat - n.axis * (end * 1.1f), across);
            placeAt(r, cat.throne.empty() ? pick(cat.seat, r, 111u) : cat.throne.front(), seat, yawFacing(n.axis * -end));
            onSurface(r, pick(cat.surfaceLight, r, 112u), high, .5f);
            (end > 0 ? to : from) -= end * 3.f;
        }
        auto probe = makePlacement(p.era, pick(cat.table, r, 113u), nextSeed(r));
        const PropInfo info = propInfo(probe);
        const float length = info.ok ? info.bounds.maximum.x - info.bounds.minimum.x : 2.f, depth = info.ok ? (info.bounds.maximum.z - info.bounds.minimum.z) * .5f : .5f;
        const int lanes = std::max(1, static_cast<int>((2.f * n.side - 2.f) / 4.2f));
        for (int lane = 0; lane < lanes; ++lane) {
            const float side = (static_cast<float>(lane) - .5f * static_cast<float>(lanes - 1)) * 4.2f;
            int number = 0;
            for (float at = from + length * .5f; at < to - length * .5f; at += length + .25f, ++number) {
                if (std::hypot(at, side) < 2.4f + length * .5f) continue; // the middle stays free
                const Vec3 spot = r.room.center + n.axis * at + n.across * side;
                const int table = placeAt(r, pick(cat.table, r, 114u), spot, along, .02f);
                if (table < 0) continue;
                if (number % 2 == 0) onSurface(r, pick(cat.surfaceLight, r, 115u), table, hashf(p.seed, 832, counter) - .5f);
                else onSurface(r, pick(cat.small, r, 116u), table, hashf(p.seed, 833, counter) - .5f);
                for (const float s : {-1.f, 1.f})
                    if (hashf(p.seed, 834, r.room.id * 613u + counter) > .4f * p.decay)
                        placeAt(r, pick(p.era == Era::Medieval ? cat.lounge : cat.seat, r, 117u), spot + n.across * (s * (depth + .45f)), yawFacing(n.across * -s), .0f);
            }
        }
        for (int i = 0; i < 3; ++i) lightNearWall(r);
        for (int corner = 0; corner < 4; ++corner) nearCorner(r, pick(corner % 2 ? cat.bulk : cat.floorLight, r, 118u), corner);
    }
    void chapel(RoomPlan& r) {
        if (r.grand() && sanctuary(r)) return;
        const int altar = againstWall(r, pickOr(cat.altar, cat.store, r, 70u));
        if (altar >= 0) {
            const DungeonPropPlacement a = c.out.props[static_cast<std::size_t>(altar)];
            const Vec3 fwd = rotateYaw({0, 0, 1}, a.yaw), right = rotateYaw({1, 0, 0}, a.yaw);
            onSurface(r, pick(cat.surfaceLight, r, 71u), altar, -.6f);
            onSurface(r, pick(cat.surfaceLight, r, 72u), altar, .6f);
            // Pews in two columns facing the altar; larger chapels get more rows.
            // Half the altar's extent along its facing direction (box projection), then the first pew row.
            const float apse = .5f * (std::fabs(fwd.x) * (a.footprint.maximum.x - a.footprint.minimum.x) +
                                      std::fabs(fwd.z) * (a.footprint.maximum.z - a.footprint.minimum.z));
            const int rows = 2 + r.room.cellsX * r.room.cellsZ;
            for (int row = 0; row < rows; ++row)
                for (float col : {-1.f, 1.f})
                    placeAt(r, pick(cat.lounge, r, 73u + static_cast<unsigned>(row)),
                            a.position + fwd * (apse + 1.5f + 1.05f * static_cast<float>(row)) + right * (col * 1.1f), a.yaw + kPi);
            // Reading desk beside the altar.
            placeAt(r, pickOr(cat.pulpit, cat.store, r, 79u), a.position + fwd * 1.1f + right * 1.7f, a.yaw + kPi, .1f);
        }
        lightNearWall(r);
        lightNearWall(r);
        const int corner = static_cast<int>(hashf(p.seed, 820, r.room.id) * 4.f) & 3;
        nearCorner(r, pick(cat.floorLight, r, 74u), corner, 0);
        nearCorner(r, pick(cat.floorLight, r, 75u), (corner + 3) & 3, 0);
        hanging(r, r.room.center);
    }

    void prison(RoomPlan& r) {
        // Cell block along a wall without openings: bunks and shackles at the wall, bars in front.
        const int rot = static_cast<int>(hashf(p.seed, 830, r.room.id) * 4.f) & 3;
        int s = -1;
        for (int k = 0; k < 4 && s < 0; ++k) {
            const int cand = (k + rot) & 3;
            if (r.sides[static_cast<std::size_t>(cand)].openings.empty()) s = cand;
        }
        if (s >= 0) {
            const auto& side = r.sides[static_cast<std::size_t>(s)];
            const float halfLen = s < 2 ? (r.inner.z1 - r.inner.z0) * .5f : (r.inner.x1 - r.inner.x0) * .5f;
            const float faceDist = s < 2 ? (r.inner.x1 - r.inner.x0) * .5f : (r.inner.z1 - r.inner.z0) * .5f;
            const Vec3 wallFace = r.room.center + side.normal * faceDist;
            std::vector<int> inside;
            inside.push_back(againstSide(r, s, pick(cat.shackles, r, 80u), -halfLen + 1.f, .45f, .03f, true));
            inside.push_back(againstSide(r, s, pick(cat.bed, r, 81u), -halfLen * .35f));
            inside.push_back(againstSide(r, s, pick(cat.bed, r, 82u), halfLen * .15f));
            inside.push_back(againstSide(r, s, pick(cat.small, r, 83u), -halfLen + .45f));
            // How deep the cell furniture reaches into the room decides where the bars stand.
            float reach = 0;
            for (int i : inside) {
                if (i < 0) continue;
                const auto& fp = c.out.props[static_cast<std::size_t>(i)].footprint;
                const Vec3 far = {s < 2 ? (s == 0 ? fp.minimum.x : fp.maximum.x) : 0.f, 0,
                                  s < 2 ? 0.f : (s == 2 ? fp.minimum.z : fp.maximum.z)};
                reach = std::max(reach, std::fabs(fuhgl::math::dot(far - wallFace, side.normal)));
            }
            const float strip = std::max(2.2f, reach + .4f);
            if (!cat.cellGrille.empty() && strip < faceDist * 2.f - 2.2f) {
                // Bar panels leave a doorway of at least 1.15 m at the far end of the wall.
                const int kind = cat.cellGrille.front();
                auto probe = makePlacement(p.era, kind, 1);
                const PropInfo info = propInfo(probe);
                const float w = info.ok ? info.bounds.maximum.x - info.bounds.minimum.x : 2.2f;
                const Vec3 inward = side.normal * -1.f;
                for (int k = 0;; ++k) {
                    const float u = -halfLen + .1f + w * (static_cast<float>(k) + .5f);
                    if (u + w * .5f > halfLen - 1.15f) break;
                    placeAt(r, kind, r.room.center + side.tangent * u + side.normal * (faceDist - strip), yawFacing(inward), .02f);
                }
            }
        }
        // Guard post on the opposite side of the room.
        const int table = centered(r, pick(cat.table, r, 84u), r.room.center, longYaw(r), .7f);
        seatsAround(r, table, 1, true);
        onSurface(r, pick(cat.surfaceLight, r, 85u), table, .4f);
        againstWall(r, pick(cat.chest, r, 86u));
        lightNearWall(r);
        lightNearWall(r);
        hanging(r, r.room.center);
    }

    void kitchen(RoomPlan& r) {
        const int hearthKind = pick(cat.hearth, r, 90u);
        const int hearth = hearthKind >= 0 ? againstWall(r, hearthKind) : againstWall(r, pick(cat.floorLight, r, 91u), 0, .25f);
        if (hearth >= 0) {
            const DungeonPropPlacement h = c.out.props[static_cast<std::size_t>(hearth)];
            const Vec3 fwd = rotateYaw({0, 0, 1}, h.yaw);
            placeAt(r, pickOr(cat.pot, cat.bulk, r, 92u), h.position + fwd * 1.15f, 0.f, .02f);
        }
        const int table = centered(r, pick(cat.table, r, 93u), r.room.center, longYaw(r), .8f);
        onSurface(r, pick(cat.small, r, 94u), table, -.45f);
        onSurface(r, pick(cat.tools, r, 95u), table, .35f);
        onSurface(r, pick(cat.surfaceLight, r, 96u), table, 0.f);
        centered(r, pick(cat.chopBlock, r, 97u), r.room.center + Vec3{longYaw(r) == 0.f ? 0.f : 1.3f, 0, longYaw(r) == 0.f ? 1.3f : 0.f}, 0.f, .2f);
        againstWall(r, pick(cat.store, r, 98u));
        againstWall(r, pick(cat.store, r, 99u));
        const int corner = static_cast<int>(hashf(p.seed, 840, r.room.id) * 4.f) & 3;
        for (int i = 0; i < 3; ++i) nearCorner(r, pick(cat.bulk, r, 100u + static_cast<unsigned>(i)), (corner + i) & 3);
        nearCorner(r, pick(cat.small, r, 104u), corner);
        nearCorner(r, pick(cat.tools, r, 105u), (corner + 2) & 3, 2.f);
        lightNearWall(r);
    }
};

std::uint64_t fnv(std::uint64_t h, const void* data, std::size_t size) {
    const auto* b = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
std::uint64_t fnvU(std::uint64_t h, std::uint32_t v) {
    for (int s = 0; s < 32; s += 8) { h ^= (v >> s) & 0xffu; h *= 1099511628211ull; }
    return h;
}
std::uint64_t fnvF(std::uint64_t h, float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return fnvU(h, u);
}

} // namespace

const char* dungeonRoomTypeName(DungeonRoomType type) {
    switch (type) {
    case DungeonRoomType::Entrance: return "entrance";
    case DungeonRoomType::Exit: return "exit";
    case DungeonRoomType::Hall: return "hall";
    case DungeonRoomType::Chamber: return "chamber";
    case DungeonRoomType::Storage: return "storage";
    case DungeonRoomType::Vault: return "vault";
    case DungeonRoomType::Workshop: return "workshop";
    case DungeonRoomType::Chapel: return "chapel";
    case DungeonRoomType::Prison: return "prison";
    case DungeonRoomType::Kitchen: return "kitchen";
    case DungeonRoomType::Refectory: return "refectory";
    case DungeonRoomType::Armory: return "armory";
    case DungeonRoomType::Library: return "library";
    case DungeonRoomType::Crypt: return "crypt";
    }
    return nullptr;
}

bool generatePlacedProp(const DungeonPropPlacement& pl, PropAsset& out, int lodCount, std::string* error) {
    if (lodCount < 1 || lodCount > 3) return fail(error, "Invalid LOD count");
    if (pl.era == Era::Medieval) {
        if (pl.kind < 0 || pl.kind >= kMedievalPropKindCount) return fail(error, "Invalid prop kind");
        MedievalPropParams q; q.kind = static_cast<MedievalPropKind>(pl.kind); fillParams(q, pl, lodCount);
        MedievalPropData d;
        if (!generateMedievalProp(q, d, error)) return false;
        out = std::move(static_cast<PropAsset&>(d));
        return true;
    }
    if (pl.era == Era::Antique) {
        if (pl.kind < 0 || pl.kind >= kAntiquePropKindCount) return fail(error, "Invalid prop kind");
        AntiquePropParams q; q.kind = static_cast<AntiquePropKind>(pl.kind); fillParams(q, pl, lodCount);
        AntiquePropData d;
        if (!generateAntiqueProp(q, d, error)) return false;
        out = std::move(static_cast<PropAsset&>(d));
        return true;
    }
    if (pl.era == Era::Modern) {
        if (pl.kind < 0 || pl.kind >= kModernPropKindCount) return fail(error, "Invalid prop kind");
        ModernPropParams q; q.kind = static_cast<ModernPropKind>(pl.kind); fillParams(q, pl, lodCount);
        ModernPropData d;
        if (!generateModernProp(q, d, error)) return false;
        out = std::move(static_cast<PropAsset&>(d));
        return true;
    }
    return fail(error, "Invalid era");
}

namespace {
/// Splits triangles until no edge is longer than `most`: a long wall can only bend where it has vertices.
MeshData tessellated(const MeshData& in, float most) {
    constexpr std::size_t n = MeshData::kFloatsPerVertex;
    using Vertex = std::array<float, n>;
    MeshData out;
    std::vector<std::array<Vertex, 3>> todo;
    for (std::size_t i = 0; i + 2 < in.indices.size(); i += 3) {
        std::array<Vertex, 3> triangle;
        for (std::size_t k = 0; k < 3; ++k) std::copy_n(in.vertices.begin() + static_cast<std::ptrdiff_t>(in.indices[i + k] * n), n, triangle[k].begin());
        todo.assign(1, triangle);
        while (!todo.empty()) {
            const auto t = todo.back();
            todo.pop_back();
            const auto length = [&](std::size_t a, std::size_t b) { return std::hypot(t[a][0] - t[b][0], t[a][2] - t[b][2]); };
            std::size_t longest = 0;
            for (std::size_t k = 1; k < 3; ++k) if (length(k, (k + 1) % 3) > length(longest, (longest + 1) % 3)) longest = k;
            const std::size_t a = longest, b = (longest + 1) % 3, c = (longest + 2) % 3;
            if (length(a, b) <= most) {
                for (const auto& v : t) {
                    out.indices.push_back(static_cast<unsigned>(out.vertexCount()));
                    out.vertices.insert(out.vertices.end(), v.begin(), v.end());
                }
                continue;
            }
            Vertex middle;
            for (std::size_t k = 0; k < n; ++k) middle[k] = (t[a][k] + t[b][k]) * .5f;
            todo.push_back({t[a], middle, t[c]});
            todo.push_back({middle, t[b], t[c]});
        }
    }
    return out;
}

/// DungeonLevelParams::crooked: one slow wave over the whole level.
void bend(DungeonLevel& d, const DungeonLevelParams& p) {
    const float strength = p.crooked, f1 = kTwoPi * hashf(p.seed, 950), f2 = kTwoPi * hashf(p.seed, 951), f3 = kTwoPi * hashf(p.seed, 952), f4 = kTwoPi * hashf(p.seed, 953);
    const auto shift = [&](Vec3 q) {
        const float up = std::max(q.y, 0.f) * .05f; // walls lean a little as well
        return Vec3{strength * (.62f * dm::sin(q.z * .33f + f1) + .3f * dm::sin(q.x * .21f + q.z * .47f + f2) + up * dm::sin(q.x * .4f + f3)), 0,
                    strength * (.62f * dm::sin(q.x * .31f + f3) + .3f * dm::sin(q.z * .23f + q.x * .44f + f4) + up * dm::sin(q.z * .37f + f1))};
    };
    const auto turn = [&](Vec3 q) { // of what stands there
        const float e = .2f;
        return .5f * ((shift(q + Vec3{0, 0, e}).x - shift(q - Vec3{0, 0, e}).x) - (shift(q + Vec3{e, 0, 0}).z - shift(q - Vec3{e, 0, 0}).z)) / (2.f * e);
    };
    for (MeshData* m : {&d.floors, &d.walls, &d.trim, &d.ceilings, &d.decor}) {
        if (m != &d.decor) *m = tessellated(*m, 1.3f); // timber stays straight between its ends
        for (std::size_t i = 0; i < m->vertices.size(); i += MeshData::kFloatsPerVertex) {
            float* v = &m->vertices[i];
            const Vec3 q{v[0], v[1], v[2]}, to = q + shift(q), normal = rotateYaw({v[3], v[4], v[5]}, turn(q));
            v[0] = to.x; v[2] = to.z;
            v[3] = normal.x; v[4] = normal.y; v[5] = normal.z;
        }
    }
    for (auto& prop : d.props) {
        const Vec3 by = shift(prop.position);
        prop.yaw += turn(prop.position);
        prop.position = prop.position + by;
        prop.footprint.minimum = prop.footprint.minimum + by;
        prop.footprint.maximum = prop.footprint.maximum + by;
    }
    for (auto& light : d.lights) light.position = light.position + shift(light.position);
    for (auto& socket : d.sockets) {
        socket.forward = rotateYaw(socket.forward, turn(socket.position));
        socket.position = socket.position + shift(socket.position);
    }
}
} // namespace

bool generateDungeonLevel(const DungeonLevelParams& params, DungeonLevel& result, std::string* error) {
    if (!validParams(params)) return fail(error, "Invalid dungeon level parameters (era, grid, rooms or dimensions)");
    Ctx c{params, Rng(params.seed), {}, {}};
    const auto& p = params;
    std::vector<PortalPlan> plans;
    if (!buildGraph(c, plans, error)) return false;

    // Room geometry (outer/inner rects, sides).
    const float g = p.corridorLength * .5f, th = p.wallThickness;
    for (auto& r : c.rooms) {
        const Vec3 lo = cellCenter(p, r.room.cellX, r.room.cellZ) - Vec3{p.cellSize * .5f, 0, p.cellSize * .5f};
        const Vec3 hi = cellCenter(p, r.room.cellX + r.room.cellsX - 1, r.room.cellZ + r.room.cellsZ - 1) +
                        Vec3{p.cellSize * .5f, 0, p.cellSize * .5f};
        r.outer = {lo.x + g, lo.z + g, hi.x - g, hi.z - g};
        r.inner = {r.outer.x0 + th, r.outer.z0 + th, r.outer.x1 - th, r.outer.z1 - th};
        r.room.center = {(lo.x + hi.x) * .5f, 0, (lo.z + hi.z) * .5f};
        r.room.halfInterior = {(r.inner.x1 - r.inner.x0) * .5f, p.wallHeight, (r.inner.z1 - r.inner.z0) * .5f};
        r.sides[0] = {{1, 0, 0}, {0, 0, 1}, {}};
        r.sides[1] = {{-1, 0, 0}, {0, 0, 1}, {}};
        r.sides[2] = {{0, 0, 1}, {1, 0, 0}, {}};
        r.sides[3] = {{0, 0, -1}, {1, 0, 0}, {}};
    }
    // Depth from the entrance (BFS over the portal graph) and roles.
    {
        const std::size_t n = c.rooms.size();
        std::vector<std::vector<unsigned>> adj(n);
        for (const auto& q : plans) { adj[q.a].push_back(q.b); adj[q.b].push_back(q.a); }
        std::vector<int> depth(n, -1);
        std::queue<unsigned> queue;
        queue.push(0); depth[0] = 0;
        unsigned far = 0;
        while (!queue.empty()) {
            const unsigned id = queue.front(); queue.pop();
            if (depth[id] > depth[far]) far = id;
            for (unsigned nb : adj[id]) if (depth[nb] < 0) { depth[nb] = depth[id] + 1; queue.push(nb); }
        }
        c.out.entrance = 0; c.out.exit = far;
        int vaults = 0, grand = static_cast<int>(hashf(p.seed, 905) * 2.f);
        if (p.grandRooms > 0) // better leave the exit to an ordinary room as far away
            for (std::size_t i = 1; i < n; ++i)
                if (c.rooms[far].grand() && !c.rooms[i].grand() && depth[i] == depth[far]) { far = static_cast<unsigned>(i); c.out.exit = far; }
        for (std::size_t i = 0; i < n; ++i) {
            auto& room = c.rooms[i].room;
            room.depth = depth[i];
            const int area = room.cellsX * room.cellsZ;
            const float roll = hashf(p.seed, 900, static_cast<unsigned>(i));
            if (i == 0) room.type = DungeonRoomType::Entrance;
            else if (i == far) room.type = DungeonRoomType::Exit;
            else if (area >= 6) room.type = grand++ % 2 ? DungeonRoomType::Refectory : DungeonRoomType::Chapel;
            else if (area >= 4) room.type = DungeonRoomType::Hall;
            else if (area == 1 && adj[i].size() == 1 && room.depth >= 2 && vaults < 2) { room.type = DungeonRoomType::Vault; ++vaults; }
            else if (area == 2) room.type = roll < .55f ? DungeonRoomType::Hall : DungeonRoomType::Workshop;
            else room.type = roll < .4f ? DungeonRoomType::Chamber : roll < .7f ? DungeonRoomType::Storage : DungeonRoomType::Workshop;
            room.generatedType = room.type;
        }
        // Mixed-in roles: each takes its best-scoring share of the ordinary rooms. All zeros: nothing changes.
        {
            int maxDepth = 1;
            for (std::size_t i = 0; i < n; ++i) maxDepth = std::max(maxDepth, depth[i]);
            std::vector<unsigned> eligible;
            for (std::size_t i = 1; i < n; ++i) if (i != far) eligible.push_back(static_cast<unsigned>(i));
            struct Role { DungeonRoomType type; float share; unsigned salt; };
            for (const Role role : {Role{DungeonRoomType::Chapel, p.roomMix.chapel, 910u},
                                    Role{DungeonRoomType::Prison, p.roomMix.prison, 920u},
                                    Role{DungeonRoomType::Kitchen, p.roomMix.kitchen, 930u},
                                    Role{DungeonRoomType::Armory, p.roomMix.armory, 940u},
                                    Role{DungeonRoomType::Library, p.roomMix.library, 941u},
                                    Role{DungeonRoomType::Crypt, p.roomMix.crypt, 942u}}) {
                const int count = std::min(p.maxPerType,
                                           static_cast<int>(std::lround(role.share * static_cast<float>(eligible.size()))));
                if (count <= 0 || eligible.empty()) continue;
                std::vector<std::pair<float, unsigned>> scored;
                for (const unsigned id : eligible) {
                    const auto& room = c.rooms[id].room;
                    float score = hashf(p.seed, role.salt, id);
                    if (role.type == DungeonRoomType::Chapel && room.cellsX * room.cellsZ >= 2) score += .6f;
                    if (role.type == DungeonRoomType::Prison || role.type == DungeonRoomType::Crypt)
                        score += .5f * static_cast<float>(depth[id]) / static_cast<float>(maxDepth) + (adj[id].size() == 1 ? .3f : 0.f);
                    if (role.type == DungeonRoomType::Kitchen)
                        for (const unsigned nb : adj[id]) if (c.rooms[nb].room.type == DungeonRoomType::Hall) { score += .5f; break; }
                    scored.push_back({-score, id});
                }
                std::sort(scored.begin(), scored.end());
                for (int k = 0; k < count && k < static_cast<int>(scored.size()); ++k) {
                    c.rooms[scored[static_cast<std::size_t>(k)].second].room.type = role.type;
                    c.rooms[scored[static_cast<std::size_t>(k)].second].room.generatedType = role.type;
                }
                eligible.erase(std::remove_if(eligible.begin(), eligible.end(),
                                              [&](unsigned id) { return c.rooms[id].room.type == role.type; }),
                               eligible.end());
            }
        }
        std::vector<bool> overridden(n, false);
        for (const auto& o : p.roomTypes) {
            const bool structural = o.type == DungeonRoomType::Entrance || o.type == DungeonRoomType::Exit ||
                                    static_cast<int>(o.type) < 0 || static_cast<int>(o.type) >= kDungeonRoomTypeCount;
            if (o.room >= n || overridden[o.room] || structural || o.room == c.out.entrance || o.room == c.out.exit)
                return fail(error, ("Invalid room type override for room " + std::to_string(o.room) +
                                    " (unknown or repeated room, entrance/exit, or structural type)").c_str());
            overridden[o.room] = true;
            c.rooms[o.room].room.type = o.type;
        }
    }
    planDoors(c, plans);

    // Stairs: the entrance gets a flight along an opening-free wall run (the
    // longest one clear of door clearances), else one running straight at a
    // wall; the exit gets a stairwell down.
    {
        auto& r = c.rooms[c.out.entrance];
        struct Cand { Vec3 start, dir; float len; bool left, right; };
        std::vector<Cand> cands;
        const float W = 1.3f;
        for (int s = 0; s < 4; ++s) {
            const auto& side = r.sides[static_cast<std::size_t>(s)];
            const float halfLen = s < 2 ? (r.inner.z1 - r.inner.z0) * .5f : (r.inner.x1 - r.inner.x0) * .5f;
            const float inward = s < 2 ? (r.inner.x1 - r.inner.x0) * .5f : (r.inner.z1 - r.inner.z0) * .5f;
            std::vector<std::pair<float, float>> blocked;
            for (const auto& o : side.openings) blocked.push_back({o.u - o.halfWidth - .4f, o.u + o.halfWidth + .4f});
            std::sort(blocked.begin(), blocked.end());
            blocked.push_back({halfLen - .1f, halfLen});
            float a = -halfLen + .1f;
            for (const auto& bl : blocked) {
                const float b = bl.first;
                if (b - a >= 2.6f) {
                    const float len = std::min(b - a, 5.2f);
                    const Vec3 rowc = r.room.center + side.normal * (inward - W * .5f);
                    // Along the wall, both directions; the rail is on the room side.
                    const Vec3 inwardN = side.normal * -1.f;
                    const Vec3 dirP = side.tangent, dirN = side.tangent * -1.f;
                    const bool leftP = fuhgl::math::dot(Vec3{dirP.z, 0, -dirP.x}, inwardN) > 0;
                    cands.push_back({rowc + side.tangent * a, dirP, len, leftP, !leftP});
                    cands.push_back({rowc + side.tangent * b, dirN, len, !leftP, leftP});
                }
                a = std::max(a, bl.second);
            }
            // Straight at the wall (rails on both sides), between openings.
            const float len = std::min(5.2f, 2 * inward - 2.2f);
            for (float u = -halfLen + .8f; u <= halfLen - .8f + 1e-3f; u += .5f) {
                bool free = true;
                for (const auto& o : side.openings) free = free && std::fabs(u - o.u) > o.halfWidth + .4f + W * .5f;
                if (!free) continue;
                cands.push_back({r.room.center + side.tangent * u + side.normal * (inward - len), side.normal, len, true, true});
            }
        }
        // Longest first; wall-parallel flights win ties (stable order).
        std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.len > y.len + 1e-3f; });
        for (const Cand& cd : cands) {
            const Vec3 left{cd.dir.z, 0, -cd.dir.x};
            const Vec3 a = cd.start - left * (W * .5f + .3f), b = cd.start + cd.dir * cd.len + left * (W * .5f + .3f);
            const Box3 box{{std::min(a.x, b.x), 0, std::min(a.z, b.z)}, {std::max(a.x, b.x), p.wallHeight, std::max(a.z, b.z)}};
            const Vec3 foot = cd.start - cd.dir * .5f;
            const Box3 fb{{foot.x - .45f, 0, foot.z - .45f}, {foot.x + .45f, p.wallHeight, foot.z + .45f}};
            // The foot area may share walkable clearance with doors; the flight may not.
            bool clash = fb.lo.x < r.inner.x0 || fb.hi.x > r.inner.x1 || fb.lo.z < r.inner.z0 || fb.hi.z > r.inner.z1;
            const Box3 core{{std::max(box.lo.x, r.inner.x0), 0, std::max(box.lo.z, r.inner.z0)},
                            {std::min(box.hi.x, r.inner.x1), p.wallHeight, std::min(box.hi.z, r.inner.z1)}};
            for (const auto& o : r.occupied) clash = clash || core.overlaps(o, 0);
            if (clash) continue;
            r.hasStair = true; r.stairStart = cd.start; r.stairDir = cd.dir; r.stairLen = cd.len;
            r.railLeft = cd.left; r.railRight = cd.right; r.stairBox = core;
            r.occupied.push_back(core);
            r.occupied.push_back(fb);
            break;
        }
    }
    {
        auto& r = c.rooms[c.out.exit];
        const float W = 1.3f;
        bool placed = false;
        for (int s = 0; s < 4 && !placed; ++s) {
            const auto& side = r.sides[static_cast<std::size_t>(s)];
            const float halfLen = s < 2 ? (r.inner.z1 - r.inner.z0) * .5f : (r.inner.x1 - r.inner.x0) * .5f;
            const float inward = s < 2 ? (r.inner.x1 - r.inner.x0) * .5f : (r.inner.z1 - r.inner.z0) * .5f;
            const float L = std::min(kWellLanding + kWellSteps * .3f, 2 * halfLen - 1.2f);
            if (L < kWellLanding + kWellSteps * .22f) continue;
            for (float off : {.3f, 1.2f, 2.1f})
            for (float u = -halfLen + .6f; u + L <= halfLen - .6f + 1e-3f && !placed; u += .5f) {
                if (off + W > inward * 2.f - 1.f) break;
                const Vec3 a = r.room.center + side.tangent * u + side.normal * (inward - off);
                const Vec3 b = r.room.center + side.tangent * (u + L) + side.normal * (inward - off - W);
                const Rect hole{std::min(a.x, b.x), std::min(a.z, b.z), std::max(a.x, b.x), std::max(a.z, b.z)};
                // Railing margin around the hole plus a free landing at both ends.
                const Box3 box{{hole.x0 - (s < 2 ? .3f : .9f), 0, hole.z0 - (s < 2 ? .9f : .3f)},
                               {hole.x1 + (s < 2 ? .3f : .9f), p.wallHeight, hole.z1 + (s < 2 ? .9f : .3f)}};
                const Box3 core{{hole.x0 - .3f, 0, hole.z0 - .3f}, {hole.x1 + .3f, p.wallHeight, hole.z1 + .3f}};
                bool clash = false;
                for (const auto& o : r.occupied) clash = clash || core.overlaps(o, 0);
                if (clash) continue;
                r.hasHole = true; r.hole = hole; r.occupied.push_back(box);
                placed = true;
            }
        }
    }
    // Hall columns: 2x2 rooms get four, 2x1 halls two along the long axis.
    for (auto& r : c.rooms) {
        const bool nave = r.grand() && (r.room.type == DungeonRoomType::Chapel || r.room.type == DungeonRoomType::Refectory);
        if (r.room.type != DungeonRoomType::Hall && !nave) continue;
        const float hx = (r.inner.x1 - r.inner.x0) * .5f, hz = (r.inner.z1 - r.inner.z0) * .5f;
        std::vector<Vec3> cand;
        if (r.room.cellsX == 2 && r.room.cellsZ == 2) {
            for (float sx : {-1.f, 1.f}) for (float sz : {-1.f, 1.f}) cand.push_back(r.room.center + Vec3{sx * hx * .5f, 0, sz * hz * .5f});
        } else if (r.room.cellsX * r.room.cellsZ == 2) {
            const bool alongX = hx > hz;
            for (float s : {-1.f, 1.f}) cand.push_back(r.room.center + (alongX ? Vec3{s * hx * .33f, 0, 0} : Vec3{0, 0, s * hz * .33f}));
        }
        if (nave) { // two rows along the hall
            const bool alongX = hx >= hz;
            const float half = alongX ? hx : hz, side = (alongX ? hz : hx) * .7f;
            const int count = std::max(2, static_cast<int>(half * 2.f / 5.5f));
            for (int i = 0; i < count; ++i) {
                const float at = (static_cast<float>(i) + .5f) / static_cast<float>(count) * 2.f * half - half;
                for (const float s : {-side, side}) cand.push_back(r.room.center + (alongX ? Vec3{at, 0, s} : Vec3{s, 0, at}));
            }
        }
        for (const Vec3& q : cand) {
            const Box3 box{{q.x - .55f, 0, q.z - .55f}, {q.x + .55f, p.wallHeight, q.z + .55f}};
            bool clash = false;
            for (const auto& o : r.occupied) clash = clash || box.overlaps(o, .1f);
            if (clash) continue;
            r.columns.push_back(q);
            r.occupied.push_back(box);
        }
    }

    // Furniture and lights (doors were placed with the portals).
    std::vector<Furnisher::Suspension> suspensions;
    if (p.furnish) {
        Furnisher f(c);
        f.furnish();
        suspensions = f.suspensions;
    }
    // Architecture.
    {
        Architect a(c);
        a.build();
    }
    // Hanging-light suspensions (chain/rod to the ceiling) go to the trim mesh.
    if (!suspensions.empty()) {
        PropBuildParams b; b.seed = p.seed; b.lodCount = 1; b.wear = eraWear(p.era);
        Builder rod(b, 1);
        for (const auto& s : suspensions)
            rod.cyl(p.era == Era::Modern ? M::Rubber : M::Iron, s.from, Vec3{s.from.x, s.to, s.from.z}, .012f, .012f, 6, 1);
        appendMeshes(rod, c.out.trim);
    }

    // Rooms, sockets.
    DungeonLevel& d = c.out;
    for (auto& r : c.rooms) d.rooms.push_back(r.room);
    for (const auto& r : c.rooms) {
        const std::string key = "room/" + std::to_string(r.room.id);
        d.sockets.push_back({key + "/center", r.room.center, {0, 0, 1}});
        // Spawn points: free floor spots on a coarse grid (bounded).
        int spawns = 0;
        const int want = r.room.cellsX * r.room.cellsZ >= 2 ? 4 : 2;
        for (int i = 0; i < 49 && spawns < want; ++i) {
            const int gx = (i * 3) % 7, gz = (i * 5 + i / 7) % 7;
            const Vec3 q{r.inner.x0 + (r.inner.x1 - r.inner.x0) * (static_cast<float>(gx) + .5f) / 7.f, 0,
                         r.inner.z0 + (r.inner.z1 - r.inner.z0) * (static_cast<float>(gz) + .5f) / 7.f};
            const Box3 box{{q.x - .4f, 0, q.z - .4f}, {q.x + .4f, 1.9f, q.z + .4f}};
            bool clash = false;
            for (const auto& o : r.occupied) clash = clash || box.overlaps(o, 0);
            for (const auto& s : d.sockets) if (s.name.rfind(key + "/spawn_", 0) == 0 && fuhgl::math::length(s.position - q) < 1.2f) clash = true;
            if (clash) continue;
            d.sockets.push_back({key + "/spawn_" + std::to_string(spawns++), q, fuhgl::math::normalize(r.room.center - q + Vec3{1e-3f, 0, 0})});
        }
    }
    for (const auto& portal : d.portals)
        d.sockets.push_back({"portal/" + std::to_string(portal.id), portal.position, portal.direction});
    {
        const auto& r = c.rooms[d.entrance];
        if (r.hasStair) {
            d.sockets.push_back({"entrance", r.stairStart - r.stairDir * .45f, r.stairDir * -1.f});
        } else {
            d.sockets.push_back({"entrance", r.room.center, {0, 0, 1}});
        }
        const auto& e = c.rooms[d.exit];
        if (e.hasHole) {
            const Vec3 hc{(e.hole.x0 + e.hole.x1) * .5f, 0, (e.hole.z0 + e.hole.z1) * .5f};
            const bool alongX = (e.hole.x1 - e.hole.x0) > (e.hole.z1 - e.hole.z0);
            const Vec3 toC = e.room.center - hc;
            const float sgn = (alongX ? toC.x : toC.z) >= 0 ? 1.f : -1.f;
            const Vec3 dir = alongX ? Vec3{sgn, 0, 0} : Vec3{0, 0, sgn};
            const float L = alongX ? e.hole.x1 - e.hole.x0 : e.hole.z1 - e.hole.z0;
            d.sockets.push_back({"exit", hc - dir * (L * .5f + .45f), dir});
        } else {
            d.sockets.push_back({"exit", e.room.center, {0, 0, 1}});
        }
    }

    if (p.crooked > 0) bend(d, p);

    // Bounds and hashes.
    bool first = true;
    for (const MeshData* m : {&d.floors, &d.walls, &d.trim, &d.ceilings, &d.decor})
        for (std::size_t i = 0; i < m->vertices.size(); i += MeshData::kFloatsPerVertex) {
            const Vec3 v{m->vertices[i], m->vertices[i + 1], m->vertices[i + 2]};
            if (first) { d.bounds = {v, v}; first = false; }
            auto& lo = d.bounds.minimum; auto& hi = d.bounds.maximum;
            lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
            hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
        }
    std::uint64_t h = 14695981039346656037ull;
    for (std::uint32_t w : {kDungeonLevelGeneratorVersion, static_cast<unsigned>(p.gridWidth), static_cast<unsigned>(p.gridDepth),
                            static_cast<unsigned>(d.rooms.size()), static_cast<unsigned>(d.portals.size()), d.entrance, d.exit})
        h = fnvU(h, w);
    for (const auto& r : d.rooms)
        for (int w : {r.cellX, r.cellZ, r.cellsX, r.cellsZ, static_cast<int>(r.generatedType)}) h = fnvU(h, static_cast<std::uint32_t>(w));
    for (const auto& e : d.portals) { h = fnvU(h, e.roomA); h = fnvU(h, e.roomB); h = fnvF(h, e.position.x); h = fnvF(h, e.position.z); }
    d.topologyHash = h;
    for (const auto& r : d.rooms) // overrides change the content hash
        if (r.type != r.generatedType) { h = fnvU(h, r.id); h = fnvU(h, static_cast<std::uint32_t>(r.type)); }
    for (const MeshData* m : {&d.floors, &d.walls, &d.trim, &d.ceilings, &d.decor}) {
        h = fnv(h, m->vertices.data(), m->vertices.size() * sizeof(float));
        h = fnv(h, m->indices.data(), m->indices.size() * sizeof(unsigned));
    }
    for (const auto& pl : d.props) {
        h = fnv(h, pl.assetId.data(), pl.assetId.size());
        h = fnvU(h, pl.seed);
        for (float f : {pl.position.x, pl.position.y, pl.position.z, pl.yaw}) h = fnvF(h, f);
    }
    d.contentHash = h;
    result = std::move(d);
    if (error) error->clear();
    return true;
}

} // namespace fuhglgraphics::procedural
