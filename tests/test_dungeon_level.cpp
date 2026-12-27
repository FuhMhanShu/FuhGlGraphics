// PA-1b: furnished period dungeon levels (generateDungeonLevel).
#include "test_framework.hpp"
#include <fuhglgraphics/procedural/dungeon_level.hpp>
#include <fuhglgraphics/scene/picking.hpp>

#include <algorithm>
#include <limits>
#include <set>
#include <string>

using namespace fuhglgraphics::procedural;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

namespace {
namespace scene = fuhglgraphics::scene;
constexpr Era kEras[] = {Era::Medieval, Era::Antique, Era::Modern};

Vec3 position(const MeshData& m, unsigned i) {
    const auto o = static_cast<std::size_t>(i) * MeshData::kFloatsPerVertex;
    return {m.vertices[o], m.vertices[o + 1], m.vertices[o + 2]};
}
bool validMesh(const MeshData& m, const AssetBounds& b) {
    if (m.vertices.size() % MeshData::kFloatsPerVertex || m.indices.size() % 3) return false;
    for (float v : m.vertices) if (!std::isfinite(v)) return false;
    for (auto i : m.indices) if (i >= m.vertexCount()) return false;
    for (unsigned i = 0; i < m.vertexCount(); ++i) {
        const Vec3 v = position(m, i);
        if (v.x < b.minimum.x || v.x > b.maximum.x || v.y < b.minimum.y || v.y > b.maximum.y || v.z < b.minimum.z ||
            v.z > b.maximum.z) return false;
    }
    return true;
}
bool hits(const MeshData& m, Vec3 start, Vec3 dir, float distance) {
    const scene::Ray ray{start, dir};
    for (std::size_t i = 0; i < m.indices.size(); i += 3) {
        float t, u, v;
        if (scene::rayIntersectTriangle(ray, position(m, m.indices[i]), position(m, m.indices[i + 1]),
                                        position(m, m.indices[i + 2]), t, u, v) && t <= distance)
            return true;
    }
    return false;
}
bool overlap(const AssetBounds& a, const AssetBounds& b, float slack) {
    return a.minimum.x < b.maximum.x - slack && b.minimum.x < a.maximum.x - slack && a.minimum.y < b.maximum.y - slack &&
           b.minimum.y < a.maximum.y - slack && a.minimum.z < b.maximum.z - slack && b.minimum.z < a.maximum.z - slack;
}
const AssetSocket* socket(const DungeonLevel& d, const std::string& name) {
    for (const auto& s : d.sockets) if (s.name == name) return &s;
    return nullptr;
}
std::size_t triangles(const DungeonLevel& d) {
    return (d.floors.indices.size() + d.walls.indices.size() + d.trim.indices.size() + d.ceilings.indices.size()) / 3;
}

void names() {
    std::set<std::string> seen;
    for (int t = 0; t < kDungeonRoomTypeCount; ++t) {
        const char* n = dungeonRoomTypeName(static_cast<DungeonRoomType>(t));
        CHECK(n != nullptr);
        if (n) seen.insert(n);
    }
    CHECK(seen.size() == static_cast<std::size_t>(kDungeonRoomTypeCount));
    CHECK(dungeonRoomTypeName(static_cast<DungeonRoomType>(99)) == nullptr);
}

/// Structural and geometric invariants of one level.
void checkLevel(const DungeonLevelParams& p, const DungeonLevel& d, bool deep) {
    CHECK(d.rooms.size() == static_cast<std::size_t>(p.roomCount));
    CHECK(d.entrance == 0);
    CHECK(d.exit < d.rooms.size() && d.exit != d.entrance);
    // Grid: unique cells, legal footprints, center matches cells.
    std::set<std::pair<int, int>> cells;
    std::size_t cellTotal = 0;
    int maxDepth = 0;
    for (const auto& r : d.rooms) {
        CHECK((r.cellsX == 1 || r.cellsX == 2) && (r.cellsZ == 1 || r.cellsZ == 2));
        CHECK(r.cellX >= 0 && r.cellZ >= 0 && r.cellX + r.cellsX <= p.gridWidth && r.cellZ + r.cellsZ <= p.gridDepth);
        for (int i = 0; i < r.cellsX; ++i) for (int k = 0; k < r.cellsZ; ++k) cells.insert({r.cellX + i, r.cellZ + k});
        cellTotal += static_cast<std::size_t>(r.cellsX * r.cellsZ);
        CHECK(r.depth >= 0);
        maxDepth = std::max(maxDepth, r.depth);
        CHECK(r.halfInterior.x > 1.9f && r.halfInterior.z > 1.9f);
        CHECK(dungeonRoomTypeName(r.type) != nullptr);
        CHECK((r.type == DungeonRoomType::Entrance) == (r.id == d.entrance));
        CHECK((r.type == DungeonRoomType::Exit) == (r.id == d.exit));
    }
    CHECK(cells.size() == cellTotal);
    CHECK(d.rooms[d.exit].depth == maxDepth);
    CHECK(d.rooms[d.entrance].portals.size() <= 2 || p.gridWidth * p.gridDepth <= 9);
    // Portals: adjacent rooms, unit axis, on the boundary between them.
    std::set<std::pair<unsigned, unsigned>> pairs;
    for (const auto& e : d.portals) {
        CHECK(e.roomA < d.rooms.size() && e.roomB < d.rooms.size() && e.roomA != e.roomB);
        pairs.insert({std::min(e.roomA, e.roomB), std::max(e.roomA, e.roomB)});
        CHECK_NEAR(std::fabs(e.direction.x) + std::fabs(e.direction.z), 1.0, 1e-5);
        CHECK(e.width >= p.corridorWidth - 1e-4f && e.height >= p.portalHeight - 1e-4f && e.height <= p.wallHeight - .3f + 1e-4f);
        CHECK_NEAR(e.length, p.corridorLength + 2 * p.wallThickness, 1e-4);
        const auto& a = d.rooms[e.roomA];
        const auto& b = d.rooms[e.roomB];
        // The passage midpoint lies outside both rooms' interiors, between them.
        CHECK(fuhgl::math::dot(e.position - a.center, e.direction) > 0);
        CHECK(fuhgl::math::dot(e.position - b.center, e.direction) < 0);
        if (e.door >= 0) {
            CHECK(static_cast<std::size_t>(e.door) < d.props.size());
            const auto& door = d.props[static_cast<std::size_t>(e.door)];
            CHECK(door.family == PropFamily::Door && door.portal == static_cast<int>(e.id));
            CHECK(door.room == e.roomA || door.room == e.roomB);
            const float along = std::fabs(fuhgl::math::dot(door.position - e.position, e.direction));
            CHECK(along >= p.corridorLength * .5f - 1e-3f && along <= p.corridorLength * .5f + p.wallThickness + 1e-3f);
        }
    }
    CHECK(pairs.size() == d.portals.size()); // one portal per room pair
    CHECK(d.portals.size() >= d.rooms.size() - 1);
    // Meshes inside the bounds; floors at y <= 0 except stairs.
    CHECK(!d.floors.indices.empty() && !d.walls.indices.empty());
    for (const MeshData* m : {&d.floors, &d.walls, &d.trim, &d.ceilings}) CHECK(validMesh(*m, d.bounds));
    CHECK(d.bounds.minimum.y >= -3.5f && d.bounds.maximum.y <= p.wallHeight + (p.ceilings ? .25f : .01f));
    CHECK(p.ceilings == !d.ceilings.indices.empty());
    // Passages are clear of walls and trims from room to room.
    for (const auto& e : d.portals) {
        const float half = e.door >= 0 ? .3f : e.width * .5f - .12f;
        const Vec3 lat{std::fabs(e.direction.z), 0, std::fabs(e.direction.x)};
        const Vec3 start = e.position - e.direction * (e.length * .5f + .5f);
        for (float y : {.3f, 1.f, 1.9f}) for (float off : {-half, 0.f, half}) {
            const Vec3 s = start + lat * off + Vec3{0, y, 0};
            CHECK(!hits(d.walls, s, e.direction, e.length + 1.f));
            if (deep) CHECK(!hits(d.trim, s, e.direction, e.length + 1.f));
        }
    }
    // Sockets.
    CHECK(socket(d, "entrance") && socket(d, "exit"));
    for (const auto& r : d.rooms) {
        const std::string key = "room/" + std::to_string(r.id);
        CHECK(socket(d, key + "/center"));
        CHECK(socket(d, key + "/spawn_0"));
    }
    for (const auto& e : d.portals) CHECK(socket(d, "portal/" + std::to_string(e.id)));
    for (const auto& s : d.sockets) {
        if (s.name.find("/spawn_") == std::string::npos) continue;
        for (const auto& pl : d.props) {
            if (pl.support >= 0) continue;
            const bool inside = s.position.x > pl.footprint.minimum.x && s.position.x < pl.footprint.maximum.x &&
                                s.position.z > pl.footprint.minimum.z && s.position.z < pl.footprint.maximum.z &&
                                pl.footprint.minimum.y < 1.8f;
            CHECK(!inside);
        }
    }
    // Props: in their room, apart from each other, off the passages; supports valid.
    for (std::size_t i = 0; i < d.props.size(); ++i) {
        const auto& pl = d.props[i];
        CHECK(pl.room < d.rooms.size());
        CHECK(pl.era == p.era);
        CHECK(pl.assetId.rfind(std::string(eraName(p.era)) + "/" + propFamilyName(pl.family) + "/", 0) == 0);
        if (pl.family == PropFamily::Door && pl.portal >= 0) {
            CHECK(d.portals[static_cast<std::size_t>(pl.portal)].door == static_cast<int>(i));
            continue;
        }
        const auto& r = d.rooms[pl.room];
        const float eps = .011f;
        CHECK(pl.footprint.minimum.x >= r.center.x - r.halfInterior.x - eps && pl.footprint.maximum.x <= r.center.x + r.halfInterior.x + eps);
        CHECK(pl.footprint.minimum.z >= r.center.z - r.halfInterior.z - eps && pl.footprint.maximum.z <= r.center.z + r.halfInterior.z + eps);
        CHECK(pl.footprint.minimum.y >= -1e-3f && pl.footprint.maximum.y <= p.wallHeight);
        if (pl.support >= 0) {
            CHECK(static_cast<std::size_t>(pl.support) < d.props.size());
            const auto& t = d.props[static_cast<std::size_t>(pl.support)];
            CHECK(t.support < 0 && t.room == pl.room && t.family == PropFamily::Furniture);
            CHECK(pl.position.y > .3f && pl.position.y <= t.footprint.maximum.y + 1e-3f);
            continue;
        }
        for (std::size_t j = i + 1; j < d.props.size(); ++j) {
            const auto& q = d.props[j];
            if (q.support >= 0 || q.room != pl.room || (q.family == PropFamily::Door && q.portal >= 0)) continue;
            CHECK(!overlap(pl.footprint, q.footprint, .005f));
        }
        for (const auto& e : d.portals) {
            if (e.roomA != pl.room && e.roomB != pl.room) continue;
            const Vec3 dir = e.roomA == pl.room ? e.direction : e.direction * -1.f;
            const Vec3 face = e.position - dir * (e.length * .5f);
            const Vec3 lat{std::fabs(dir.z), 0, std::fabs(dir.x)};
            // A door narrows its wall's opening to the door frame (at least 1 m clear).
            const bool doorHere = e.door >= 0 && d.props[static_cast<std::size_t>(e.door)].room == pl.room;
            const float half = doorHere ? .5f : e.width * .5f;
            const Vec3 a = face - lat * half, b = face + lat * half - dir * 1.f;
            AssetBounds lane{{std::min(a.x, b.x), 0, std::min(a.z, b.z)}, {std::max(a.x, b.x), 2.f, std::max(a.z, b.z)}};
            CHECK(!overlap(pl.footprint, lane, .005f));
        }
    }
    if (p.furnish) {
        for (const auto& r : d.rooms) {
            const bool lit = std::any_of(d.lights.begin(), d.lights.end(), [&](const DungeonLevelLight& l) { return l.room == r.id; });
            CHECK(lit);
        }
        for (const auto& l : d.lights) {
            CHECK(l.position.y > 0 && l.position.y < p.wallHeight && l.intensity > 0 && l.radius > 0);
            CHECK(l.position.x >= d.bounds.minimum.x && l.position.x <= d.bounds.maximum.x);
        }
    } else {
        CHECK(d.props.empty() && d.lights.empty());
    }
    if (deep) {
        for (const auto& pl : d.props) {
            PropAsset a;
            std::string error;
            CHECK(generatePlacedProp(pl, a, 1, &error));
            CHECK(a.id == pl.assetId && a.era == pl.era && a.family == pl.family);
        }
    }
}

void levels() {
    std::set<std::uint64_t> hashes;
    int stairsUp = 0, stairsDown = 0, total = 0, doors = 0, large = 0;
    for (Era era : kEras) {
        for (unsigned seed = 1; seed <= 12; ++seed) {
            DungeonLevelParams p;
            p.era = era;
            p.seed = seed;
            p.roomCount = 8 + static_cast<int>(seed % 5);
            DungeonLevel d;
            std::string error;
            CHECK(generateDungeonLevel(p, d, &error));
            CHECK(error.empty());
            checkLevel(p, d, seed <= 2);
            DungeonLevel again;
            CHECK(generateDungeonLevel(p, again));
            CHECK(again.contentHash == d.contentHash && again.topologyHash == d.topologyHash);
            CHECK(again.props.size() == d.props.size() && again.walls.vertices == d.walls.vertices);
            hashes.insert(d.contentHash);
            const Vec3 c0 = d.rooms[d.entrance].center, c1 = d.rooms[d.exit].center;
            stairsUp += fuhgl::math::length(socket(d, "entrance")->position - c0) > .1f;
            stairsDown += fuhgl::math::length(socket(d, "exit")->position - c1) > .1f;
            for (const auto& e : d.portals) doors += e.door >= 0;
            for (const auto& r : d.rooms) large += r.cellsX * r.cellsZ > 1;
            ++total;
            CHECK(triangles(d) < 400000);
            CHECK(d.props.size() >= d.rooms.size() * 3);
        }
    }
    CHECK(hashes.size() == static_cast<std::size_t>(total));
    CHECK(stairsUp * 10 >= total * 8);
    CHECK(stairsDown * 10 >= total * 8);
    CHECK(doors > total);
    CHECK(large > total);
    std::printf("levels: %d, entrance stairs %d, exit stairwells %d, doors %d, large rooms %d\n", total, stairsUp, stairsDown, doors, large);
}

void eraIsASkin() {
    // The room graph depends on the seed only; the era changes looks and props.
    DungeonLevelParams p;
    p.seed = 77;
    std::uint64_t topology = 0;
    std::set<std::uint64_t> content;
    for (Era era : kEras) {
        p.era = era;
        DungeonLevel d;
        CHECK(generateDungeonLevel(p, d));
        if (!topology) topology = d.topologyHash;
        CHECK(d.topologyHash == topology);
        content.insert(d.contentHash);
    }
    CHECK(content.size() == 3);
}

void options() {
    for (Era era : kEras) {
        DungeonLevelParams p;
        p.era = era;
        p.seed = 5;
        DungeonLevel ornate, plain, empty, roofed;
        CHECK(generateDungeonLevel(p, ornate));
        p.ornate = false;
        CHECK(generateDungeonLevel(p, plain));
        CHECK(triangles(plain) < triangles(ornate));
        checkLevel(p, plain, false);
        p.ornate = true;
        p.furnish = false;
        CHECK(generateDungeonLevel(p, empty));
        checkLevel(p, empty, false);
        for (const auto& e : empty.portals) CHECK(e.door < 0);
        p.furnish = true;
        p.ceilings = true;
        CHECK(generateDungeonLevel(p, roofed));
        checkLevel(p, roofed, false);
        CHECK(roofed.bounds.maximum.y > p.wallHeight);
        // Taller walls admit the grand doors (portcullis / temple doors).
        p.ceilings = false;
        p.wallHeight = 6.f;
        p.portalHeight = 3.f;
        p.doorChance = 1.f;
        DungeonLevel tall;
        CHECK(generateDungeonLevel(p, tall));
        checkLevel(p, tall, false);
        int withDoor = 0;
        for (const auto& e : tall.portals) withDoor += e.door >= 0;
        CHECK(withDoor * 2 >= static_cast<int>(tall.portals.size()));
    }
    // Large grids, full grids and minimal levels stay valid and bounded.
    DungeonLevelParams big;
    big.gridWidth = 24; big.gridDepth = 24; big.roomCount = 64; big.loops = 12;
    DungeonLevel d;
    CHECK(generateDungeonLevel(big, d));
    checkLevel(big, d, false);
    DungeonLevelParams full;
    full.gridWidth = 4; full.gridDepth = 4; full.roomCount = 16; full.largeRoomChance = 1.f;
    CHECK(generateDungeonLevel(full, d));
    checkLevel(full, d, false);
    DungeonLevelParams tiny;
    tiny.gridWidth = 2; tiny.gridDepth = 2; tiny.roomCount = 2;
    CHECK(generateDungeonLevel(tiny, d));
    checkLevel(tiny, d, false);
}

void roomTypeOverrides() {
    DungeonLevelParams p;
    p.seed = 7;
    DungeonLevel base;
    CHECK(generateDungeonLevel(p, base));
    unsigned target = 0;
    while (target == base.entrance || target == base.exit || base.rooms[target].type == DungeonRoomType::Vault) ++target;
    const auto before = base.rooms[target].type;
    p.roomTypes = {{target, DungeonRoomType::Vault}};
    DungeonLevel d;
    std::string error;
    CHECK(generateDungeonLevel(p, d, &error));
    checkLevel(p, d, true);
    CHECK(d.topologyHash == base.topologyHash && d.contentHash != base.contentHash);
    CHECK(d.rooms[target].type == DungeonRoomType::Vault && d.rooms[target].generatedType == before);
    for (const auto& r : d.rooms)
        if (r.id != target) CHECK(r.type == base.rooms[r.id].type && r.generatedType == r.type);
    // A vault's entry portals (from shallower rooms) always get a door.
    for (unsigned e : d.rooms[target].portals) {
        const auto& portal = d.portals[e];
        const unsigned other = portal.roomA == target ? portal.roomB : portal.roomA;
        if (d.rooms[other].depth < d.rooms[target].depth) CHECK(portal.door >= 0);
    }
    // Furnishing follows the new role: the room's props change.
    std::size_t baseProps = 0, newProps = 0;
    for (const auto& pl : base.props) baseProps += pl.room == target;
    for (const auto& pl : d.props) newProps += pl.room == target;
    bool changed = baseProps != newProps;
    for (std::size_t i = 0, j = 0; !changed && i < base.props.size() && j < d.props.size(); ++i, ++j)
        changed = base.props[i].assetId != d.props[j].assetId;
    CHECK(changed);
    // Rejected: entrance or exit as target or type, unknown or repeated rooms.
    const auto rejected = [&](std::vector<DungeonRoomTypeOverride> overrides) {
        auto q = p; q.roomTypes = std::move(overrides);
        DungeonLevel out;
        std::string message;
        CHECK(!generateDungeonLevel(q, out, &message) && !message.empty());
    };
    rejected({{base.entrance, DungeonRoomType::Hall}});
    rejected({{base.exit, DungeonRoomType::Hall}});
    rejected({{target, DungeonRoomType::Exit}});
    rejected({{target, DungeonRoomType::Entrance}});
    rejected({{static_cast<unsigned>(base.rooms.size()), DungeonRoomType::Hall}});
    rejected({{target, DungeonRoomType::Hall}, {target, DungeonRoomType::Storage}});
    rejected({{target, static_cast<DungeonRoomType>(42)}});
}

std::size_t countOf(const DungeonLevel& d, DungeonRoomType t) {
    return static_cast<std::size_t>(std::count_if(d.rooms.begin(), d.rooms.end(), [&](const DungeonLevelRoom& r) { return r.type == t; }));
}
std::size_t propsIn(const DungeonLevel& d, unsigned room, const std::string& id) {
    return static_cast<std::size_t>(std::count_if(d.props.begin(), d.props.end(),
                                                  [&](const DungeonPropPlacement& pl) { return pl.room == room && pl.assetId == id; }));
}

/// Great halls, the roles of version 2+, decay and bent levels.
void hallsAndDecay() {
    int sanctuaries = 0, refectories = 0, altars = 0, tables = 0, racks = 0, books = 0, tombs = 0;
    for (Era era : kEras)
        for (unsigned seed = 1; seed <= 8; ++seed) {
            DungeonLevelParams p;
            p.era = era; p.seed = seed; p.roomCount = 11; p.cellSize = 11; p.grandRooms = 2;
            p.roomMix.armory = p.roomMix.library = p.roomMix.crypt = .2f;
            DungeonLevel d;
            CHECK(generateDungeonLevel(p, d));
            CHECK(d.rooms.size() == 11u);
            CHECK(countOf(d, DungeonRoomType::Armory) >= 1 && countOf(d, DungeonRoomType::Library) >= 1 && countOf(d, DungeonRoomType::Crypt) >= 1);
            CHECK(std::count_if(d.rooms.begin(), d.rooms.end(), [](const DungeonLevelRoom& r) { return r.cellsX * r.cellsZ >= 6; }) >= 1);
            for (const auto& r : d.rooms) {
                const bool great = r.cellsX * r.cellsZ >= 6;
                if (great && r.type == DungeonRoomType::Chapel) { ++sanctuaries; altars += propsIn(d, r.id, "medieval/furniture/altar") > 0; }
                if (great && r.type == DungeonRoomType::Refectory) { ++refectories; tables += static_cast<int>(propsIn(d, r.id, "medieval/furniture/trestle_table")); }
                racks += static_cast<int>(propsIn(d, r.id, "medieval/tool/weapon_rack"));
                books += static_cast<int>(propsIn(d, r.id, "medieval/furniture/bookcase"));
                tombs += static_cast<int>(propsIn(d, r.id, "medieval/furniture/sarcophagus"));
            }
            for (std::size_t i = 0; i < d.props.size(); ++i) // solid things do not stand in each other
                for (std::size_t j = i + 1; j < d.props.size(); ++j)
                    if (d.props[i].support < 0 && d.props[j].support < 0) CHECK(!overlap(d.props[i].footprint, d.props[j].footprint, .02f));
            // Decay is for the eye only: the solid parts and the furniture count stay as they are.
            auto old = p; old.decay = 1; old.furnish = false;
            auto bare = p; bare.furnish = false;
            DungeonLevel dusty, clean;
            CHECK(generateDungeonLevel(old, dusty) && generateDungeonLevel(bare, clean));
            CHECK(!dusty.decor.indices.empty() && validMesh(dusty.decor, dusty.bounds));
            CHECK(dusty.walls.vertices == clean.walls.vertices && dusty.trim.vertices == clean.trim.vertices && dusty.topologyHash == clean.topologyHash);
            // Bent: the same graph, passages still open along the bent line between the portal's ends.
            auto bent = bare; bent.crooked = 1;
            DungeonLevel askew;
            CHECK(generateDungeonLevel(bent, askew) && validMesh(askew.walls, askew.bounds));
            CHECK(askew.topologyHash == clean.topologyHash && askew.contentHash != clean.contentHash);
            float most = 0;
            for (std::size_t i = 0; i < askew.sockets.size(); ++i) {
                const Vec3 by = askew.sockets[i].position - clean.sockets[i].position;
                most = std::max(most, fuhgl::math::length(by));
                CHECK(by.y == 0.f && fuhgl::math::length(by) < 1.6f);
            }
            CHECK(most > .2f);
            for (const auto& s : askew.sockets) {
                if (s.name.rfind("portal/", 0) != 0) continue;
                for (float y : {.4f, 1.6f}) for (float way : {-1.f, 1.f})
                    CHECK(!hits(askew.walls, s.position + Vec3{0, y, 0}, s.forward * way, p.corridorLength * .5f + p.wallThickness));
            }
        }
    CHECK(sanctuaries >= 6 && refectories >= 6 && altars >= 2 && tables >= 8 && racks >= 8 && books >= 16 && tombs >= 8);
    DungeonLevelParams p;
    DungeonLevel d;
    p.grandRooms = 9; CHECK(!generateDungeonLevel(p, d));
    p.grandRooms = 0; p.decay = 1.1f; CHECK(!generateDungeonLevel(p, d));
    p.decay = 0; p.crooked = -.1f; CHECK(!generateDungeonLevel(p, d));
}

void roomMixes() {
    // Default: no chapels, prisons or kitchens, and the level does not depend on the mix fields.
    for (unsigned seed = 1; seed <= 6; ++seed) {
        DungeonLevelParams p;
        p.seed = seed; p.roomCount = 12;
        DungeonLevel d;
        CHECK(generateDungeonLevel(p, d));
        for (DungeonRoomType t : {DungeonRoomType::Chapel, DungeonRoomType::Prison, DungeonRoomType::Kitchen}) CHECK(countOf(d, t) == 0);
    }
    int chapels = 0, prisons = 0, kitchens = 0, altars = 0, pews = 0, bars = 0, shackles = 0, hearths = 0, blocks = 0;
    for (Era era : kEras) {
        for (unsigned seed = 1; seed <= 8; ++seed) {
            DungeonLevelParams p;
            p.era = era; p.seed = seed; p.roomCount = 14; p.gridWidth = 6; p.gridDepth = 6;
            p.roomMix = {1.f, 1.f, 1.f};
            p.maxPerType = 2;
            DungeonLevel d;
            std::string error;
            CHECK(generateDungeonLevel(p, d, &error));
            checkLevel(p, d, seed <= 2);
            // Each role: at most maxPerType rooms, never the entrance or exit.
            for (DungeonRoomType t : {DungeonRoomType::Chapel, DungeonRoomType::Prison, DungeonRoomType::Kitchen}) {
                CHECK(countOf(d, t) <= 2u);
                CHECK(countOf(d, t) >= 1u);
                for (const auto& r : d.rooms) if (r.type == t) CHECK(r.id != d.entrance && r.id != d.exit && r.generatedType == t);
            }
            chapels += static_cast<int>(countOf(d, DungeonRoomType::Chapel));
            prisons += static_cast<int>(countOf(d, DungeonRoomType::Prison));
            kitchens += static_cast<int>(countOf(d, DungeonRoomType::Kitchen));
            DungeonLevel again;
            CHECK(generateDungeonLevel(p, again) && again.contentHash == d.contentHash && again.topologyHash == d.topologyHash);
            // Furnishing follows the roles (medieval specials; other eras use their own props).
            if (era != Era::Medieval) continue;
            for (const auto& r : d.rooms) {
                if (r.type == DungeonRoomType::Chapel) {
                    altars += static_cast<int>(propsIn(d, r.id, "medieval/furniture/altar"));
                    pews += static_cast<int>(propsIn(d, r.id, "medieval/furniture/bench"));
                }
                if (r.type == DungeonRoomType::Prison) {
                    bars += static_cast<int>(propsIn(d, r.id, "medieval/furniture/cell_grille"));
                    shackles += static_cast<int>(propsIn(d, r.id, "medieval/tool/shackles"));
                }
                if (r.type == DungeonRoomType::Kitchen) {
                    hearths += static_cast<int>(propsIn(d, r.id, "medieval/lighting/hearth"));
                    blocks += static_cast<int>(propsIn(d, r.id, "medieval/furniture/chopping_block"));
                }
            }
        }
    }
    CHECK(chapels >= 24 && prisons >= 24 && kitchens >= 24);
    CHECK(altars >= 8 && pews >= 16);
    CHECK(bars >= 6 && shackles >= 6);
    CHECK(hearths >= 8 && blocks >= 4);
    std::printf("room mix: chapels %d (altars %d, pews %d), prisons %d (bars %d, shackles %d), kitchens %d (hearths %d, blocks %d)\n",
                chapels, altars, pews, prisons, bars, shackles, kitchens, hearths, blocks);

    // The share and the cap: a small share rounds down, maxPerType limits the count.
    DungeonLevelParams p;
    p.seed = 3; p.roomCount = 16; p.gridWidth = 6; p.gridDepth = 6;
    DungeonLevel base;
    CHECK(generateDungeonLevel(p, base));
    p.roomMix.chapel = .03f;
    DungeonLevel none;
    CHECK(generateDungeonLevel(p, none) && countOf(none, DungeonRoomType::Chapel) == 0 && none.contentHash == base.contentHash);
    p.roomMix.chapel = 1.f; p.maxPerType = 1;
    DungeonLevel one;
    CHECK(generateDungeonLevel(p, one) && countOf(one, DungeonRoomType::Chapel) == 1 && one.topologyHash != base.topologyHash);
    p.maxPerType = 5;
    DungeonLevel five;
    CHECK(generateDungeonLevel(p, five) && countOf(five, DungeonRoomType::Chapel) == 5);
    // An explicit override beats the mix.
    unsigned chapel = 0;
    for (const auto& r : five.rooms) if (r.type == DungeonRoomType::Chapel) { chapel = r.id; break; }
    p.roomTypes = {{chapel, DungeonRoomType::Vault}};
    DungeonLevel over;
    CHECK(generateDungeonLevel(p, over) && over.rooms[chapel].type == DungeonRoomType::Vault &&
          over.rooms[chapel].generatedType == DungeonRoomType::Chapel && countOf(over, DungeonRoomType::Chapel) == 4);
    checkLevel(p, over, false);
    // The new roles are valid override targets too.
    p.roomMix = {};
    p.roomTypes = {{chapel, DungeonRoomType::Prison}};
    DungeonLevel viaOverride;
    CHECK(generateDungeonLevel(p, viaOverride) && viaOverride.rooms[chapel].type == DungeonRoomType::Prison);
    checkLevel(p, viaOverride, false);
    // Invalid mixes are rejected.
    DungeonLevelParams ok;
    DungeonLevel d;
    auto rejects = [&](DungeonLevelParams q) {
        std::string message;
        CHECK(!generateDungeonLevel(q, d, &message) && !message.empty());
    };
    DungeonLevelParams q;
    q = ok; q.roomMix.chapel = 1.5f; rejects(q);
    q = ok; q.roomMix.prison = -.1f; rejects(q);
    q = ok; q.roomMix.kitchen = std::numeric_limits<float>::quiet_NaN(); rejects(q);
    q = ok; q.maxPerType = 0; rejects(q);
    q = ok; q.maxPerType = 17; rejects(q);
}
void invalid() {
    DungeonLevelParams ok;
    DungeonLevel d;
    CHECK(generateDungeonLevel(ok, d));
    const auto hash = d.contentHash;
    auto rejects = [&](DungeonLevelParams p) {
        std::string error;
        const bool r = !generateDungeonLevel(p, d, &error) && !error.empty() && d.contentHash == hash;
        CHECK(r);
    };
    DungeonLevelParams p;
    p = ok; p.era = static_cast<Era>(9); rejects(p);
    p = ok; p.gridWidth = 1; rejects(p);
    p = ok; p.gridDepth = 25; rejects(p);
    p = ok; p.roomCount = 1; rejects(p);
    p = ok; p.roomCount = 65; rejects(p);
    p = ok; p.gridWidth = 2; p.gridDepth = 2; p.roomCount = 5; rejects(p);
    p = ok; p.loops = -1; rejects(p);
    p = ok; p.largeRoomChance = std::numeric_limits<float>::quiet_NaN(); rejects(p);
    p = ok; p.cellSize = 5.f; rejects(p);
    p = ok; p.corridorLength = .5f; rejects(p);
    p = ok; p.corridorWidth = 4.f; rejects(p);
    p = ok; p.wallHeight = 2.5f; rejects(p);
    p = ok; p.wallThickness = 1.5f; rejects(p);
    p = ok; p.portalHeight = ok.wallHeight; rejects(p);
    p = ok; p.doorChance = 1.5f; rejects(p);
    p = ok; p.cellSize = 6.f; p.corridorLength = 1.5f; p.wallThickness = .4f; rejects(p); // interior < 4 m

    DungeonPropPlacement bad;
    PropAsset a;
    CHECK(!generatePlacedProp(bad, a, 0));
    bad.kind = 99;
    CHECK(!generatePlacedProp(bad, a));
    bad.kind = 0; bad.era = static_cast<Era>(9);
    CHECK(!generatePlacedProp(bad, a));
}
} // namespace

int main() {
    names();
    levels();
    eraIsASkin();
    options();
    roomTypeOverrides();
    hallsAndDecay();
    roomMixes();
    invalid();
    std::printf("dungeon_level: %d checks, %d failures\n", fuhglgraphicstest::checks(), fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures() ? 1 : 0;
}
