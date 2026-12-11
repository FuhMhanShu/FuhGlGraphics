// PA-3: grown world (weathering, overgrowth, ruins, cave fauna).
#include "test_framework.hpp"
#include <fuhglgraphics/procedural/cave_fauna.hpp>
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/overgrowth.hpp>
#include <fuhglgraphics/procedural/ruin_level.hpp>
#include <fuhglgraphics/procedural/village.hpp>
#include <fuhglgraphics/procedural/weathering.hpp>

#include <cmath>
#include <cstdio>
#include <set>
#include <string>

using namespace fuhglgraphics::procedural;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

namespace {
Vec3 position(const MeshData& m, std::size_t i) {
    const auto o = i * MeshData::kFloatsPerVertex;
    return {m.vertices[o], m.vertices[o + 1], m.vertices[o + 2]};
}
Vec3 color(const MeshData& m, std::size_t i) {
    const auto o = i * MeshData::kFloatsPerVertex + 6;
    return {m.vertices[o], m.vertices[o + 1], m.vertices[o + 2]};
}
bool validMesh(const MeshData& m) {
    if (m.vertices.size() % MeshData::kFloatsPerVertex || m.indices.size() % 3) return false;
    for (float v : m.vertices) if (!std::isfinite(v)) return false;
    for (auto i : m.indices) if (i >= m.vertexCount()) return false;
    for (std::size_t i = 0; i < m.vertexCount(); ++i) {
        const Vec3 c = color(m, i);
        if (c.x < 0 || c.x > 1 || c.y < 0 || c.y > 1 || c.z < 0 || c.z > 1) return false;
    }
    return true;
}
/// A wall: refined vertical quad grid 4 m wide, 3 m high at z = 0, plus a floor.
void wallScene(MeshData& wall, MeshData& floor) {
    auto grid = [](MeshData& m, Vec3 o, Vec3 u, Vec3 v, int nu, int nv, Vec3 n, Vec3 c) {
        const auto base = static_cast<unsigned>(m.vertexCount());
        for (int j = 0; j <= nv; ++j)
            for (int i = 0; i <= nu; ++i) {
                const Vec3 p = o + u * (static_cast<float>(i) / nu) + v * (static_cast<float>(j) / nv);
                m.vertices.insert(m.vertices.end(), {p.x, p.y, p.z, n.x, n.y, n.z, c.x, c.y, c.z, 0, 0});
            }
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                const unsigned a = base + static_cast<unsigned>(j * (nu + 1) + i), b = a + 1, d = a + static_cast<unsigned>(nu + 1), e = d + 1;
                m.indices.insert(m.indices.end(), {a, b, e, a, e, d});
            }
    };
    const Vec3 stone{.55f, .52f, .48f};
    grid(wall, {-2, 0, 0}, {4, 0, 0}, {0, 3, 0}, 20, 15, {0, 0, 1}, stone);           // front face (+z)
    grid(wall, {2, 0, -.4f}, {-4, 0, 0}, {0, 3, 0}, 20, 15, {0, 0, -1}, stone);       // back face
    grid(wall, {-2, 3, 0}, {4, 0, 0}, {0, 0, -.4f}, 20, 2, {0, 1, 0}, stone);          // top
    grid(floor, {-4, 0, 3}, {8, 0, 0}, {0, 0, -6}, 16, 12, {0, 1, 0}, stone * .8f);   // floor
}

void weathering() {
    std::set<std::string> names;
    for (int s = 0; s < kWeatherSurfaceCount; ++s) names.insert(weatherSurfaceName(static_cast<WeatherSurface>(s)));
    CHECK(names.size() == static_cast<std::size_t>(kWeatherSurfaceCount));
    CHECK(weatherSurfaceOf(PropMaterial::Iron) == WeatherSurface::Metal);
    CHECK(weatherSurfaceOf(PropMaterial::Wood) == WeatherSurface::Wood);
    CHECK(weatherSurfaceOf(PropMaterial::Stone) == WeatherSurface::Stone);

    MeshData wall, floor;
    wallScene(wall, floor);
    const MeshData clean = wall;
    WeatheringParams p;
    p.age = 1;
    p.soot.push_back({{0, .5f, .4f}, 2.f});
    WeatheringStats st;
    CHECK(weatherMesh(wall, p, WeatherSurface::Stone, {}, &st));
    CHECK(validMesh(wall));
    // Topology and geometry untouched without refine.
    CHECK(wall.indices == clean.indices);
    bool samePos = true, changed = false;
    for (std::size_t i = 0; i < wall.vertexCount(); ++i) {
        const Vec3 a = position(wall, i), b = position(clean, i);
        samePos = samePos && a.x == b.x && a.y == b.y && a.z == b.z;
        const Vec3 ca = color(wall, i), cb = color(clean, i);
        changed = changed || ca.x != cb.x || ca.y != cb.y || ca.z != cb.z;
    }
    CHECK(samePos);
    CHECK(changed);
    CHECK(st.vertices == wall.vertexCount());
    CHECK(st.worn > 0);     // top edges
    CHECK(st.mossy > 0);    // top face
    CHECK(st.sooty > 0);    // above the fire
    CHECK(st.damp > 0);
    CHECK(st.grimy > 0);    // foot of the wall
    CHECK(st.rusty == 0);   // stone does not rust
    // Soot darkens the wall straight above the fire.
    float darkAbove = 0, darkAside = 0;
    for (std::size_t i = 0; i < wall.vertexCount(); ++i) {
        const Vec3 q = position(wall, i);
        if (q.z < -.01f || q.y < 1.f || q.y > 1.6f) continue;
        const float l = color(wall, i).x + color(wall, i).y + color(wall, i).z;
        if (std::fabs(q.x) < .2f) darkAbove = std::max(darkAbove, 3.f - l);
        if (std::fabs(q.x) > 1.6f) darkAside = std::max(darkAside, 3.f - l);
    }
    CHECK(darkAbove > darkAside);
    // Deterministic; age 0 is a no-op; metal rusts.
    MeshData again = clean;
    CHECK(weatherMesh(again, p, WeatherSurface::Stone));
    CHECK(again.vertices == wall.vertices);
    MeshData none = clean;
    WeatheringParams zero;
    zero.age = 0;
    CHECK(weatherMesh(none, zero, WeatherSurface::Stone));
    CHECK(none.vertices == clean.vertices);
    MeshData metal = clean;
    CHECK(weatherMesh(metal, p, WeatherSurface::Metal, {}, &st));
    CHECK(st.rusty > 0 && st.mossy == 0);
    // Refine splits big faces (same bounds).
    MeshData coarse = floor;
    WeatheringParams r = p;
    r.refine = .2f;
    CHECK(weatherMesh(coarse, r, WeatherSurface::Stone));
    CHECK(coarse.indices.size() > floor.indices.size());
    CHECK(validMesh(coarse));
    // Invalid parameters change nothing.
    MeshData bad = clean;
    WeatheringParams b = p;
    b.age = 2;
    CHECK(!weatherMesh(bad, b));
    b = p; b.refine = .001f;
    CHECK(!weatherMesh(bad, b));
    CHECK(bad.vertices == clean.vertices);

    // Props: emissive slots stay clean, hash changes, wood greys.
    MedievalPropParams mp;
    mp.kind = MedievalPropKind::Brazier;
    mp.wear = 0;
    MedievalPropData brazier, old;
    CHECK(generateMedievalProp(mp, brazier));
    CHECK(generateMedievalProp(mp, old));
    CHECK(weatherProp(old, p, {}, &st));
    CHECK(old.contentHash != brazier.contentHash);
    for (std::size_t s = 0; s < old.materials.size(); ++s) {
        if (old.materials[s].material != PropMaterial::Flame) continue;
        CHECK(old.parts[0].lods[0].slots[s].vertices == brazier.parts[0].lods[0].slots[s].vertices);
    }
}

void overgrowth() {
    MeshData wall, floor;
    wallScene(wall, floor);
    OvergrowthParams p;
    p.ivyStrands = 12;
    p.rootStrands = 4;
    p.hangingVines = 6;
    OvergrowthMesh a, b;
    CHECK(growOvergrowth({&wall, &floor}, p, a));
    CHECK(growOvergrowth({&wall, &floor}, p, b));
    CHECK(a.contentHash == b.contentHash);
    CHECK(validMesh(a.stems) && validMesh(a.leaves) && validMesh(a.roots));
    CHECK(!a.stems.indices.empty());
    CHECK(a.leafCount > 50);
    CHECK(a.leaves.indices.size() >= a.leafCount * 2 * 3);
    int ivy = 0, roots = 0, vines = 0;
    float ivyTop = 0;
    for (const auto& s : a.strands) {
        CHECK(s.path.size() >= 3);
        CHECK(s.parent < static_cast<int>(a.strands.size()));
        if (s.kind == OvergrowthStrand::Kind::Ivy) {
            ++ivy;
            for (const Vec3& q : s.path) ivyTop = std::max(ivyTop, q.y);
            // Ivy hugs the wall/floor: every point is near a host surface (wall slab or floor).
            for (const Vec3& q : s.path) {
                const bool onWall = q.x > -2.1f && q.x < 2.1f && q.z > -.5f && q.z < .1f && q.y < 3.1f;
                const bool onFloor = q.y < .1f;
                CHECK(onWall || onFloor);
            }
        }
        if (s.kind == OvergrowthStrand::Kind::Root) ++roots;
        if (s.kind == OvergrowthStrand::Kind::Vine) {
            ++vines;
            CHECK(s.path.back().y < s.path.front().y);  // hangs down
        }
    }
    CHECK(ivy >= 12);
    CHECK(ivyTop > 1.5f);   // climbs
    CHECK(roots >= 1);
    CHECK(vines >= 1);
    // Seeds, season, invalid input.
    OvergrowthParams q = p;
    q.ivySeeds = {{0, .2f, .1f}};
    q.ivyStrands = 0;
    q.season = 1;
    OvergrowthMesh c;
    CHECK(growOvergrowth({&wall, &floor}, q, c));
    CHECK(c.contentHash != a.contentHash);
    OvergrowthParams bad = p;
    bad.leafSize = 2;
    CHECK(!growOvergrowth({&wall}, bad, c));
    MeshData empty;
    CHECK(!growOvergrowth({&empty}, p, c));
}

void ruins() {
    RuinLevelParams p;
    p.level.seed = 5;
    p.level.gridWidth = 4; p.level.gridDepth = 3; p.level.roomCount = 6;
    RuinLevel a, b;
    std::string error;
    CHECK(generateRuinLevel(p, a, &error));
    CHECK(generateRuinLevel(p, b));
    CHECK(a.contentHash == b.contentHash);
    for (const MeshData* m : {&a.level.floors, &a.level.walls, &a.level.trim, &a.rubble, &a.ground, &a.terrain, &a.treeBark,
                              &a.treeLeaves, &a.plants.stems, &a.plants.leaves, &a.plants.roots})
        CHECK(validMesh(*m));
    // Walls broke down but stand at least .35 m.
    CHECK(a.maxWallHeight <= p.level.wallHeight + .3f);
    CHECK(a.minWallHeight >= .3f);
    CHECK(a.minWallHeight < p.level.wallHeight * .8f);
    CHECK(!a.rubble.indices.empty());
    CHECK(!a.terrain.indices.empty());
    CHECK(!a.plants.leaves.indices.empty());
    CHECK(!a.trees.empty());
    CHECK(!a.treeBark.indices.empty());
    // Props decayed; indices stay consistent.
    DungeonLevel intact;
    DungeonLevelParams lp = p.level;
    CHECK(generateDungeonLevel(lp, intact));
    CHECK(a.level.props.size() < intact.props.size());
    for (const auto& pr : a.level.props) CHECK(pr.support < static_cast<int>(a.level.props.size()));
    for (const auto& po : a.level.portals) {
        CHECK(po.door < static_cast<int>(a.level.props.size()));
        if (po.door >= 0) CHECK(a.level.props[static_cast<std::size_t>(po.door)].family == PropFamily::Door);
    }
    for (const auto& t : a.trees)
        for (const auto& pr : a.level.props) CHECK(std::hypot(pr.position.x - t.position.x, pr.position.z - t.position.z) >= 1.5f);
    // No decay: walls stay at full height; no overgrowth: no plants.
    RuinLevelParams q = p;
    q.decay = 0; q.overgrowth = 0; q.trees = 0; q.weathering = 0; q.terrainMargin = 0;
    RuinLevel c;
    CHECK(generateRuinLevel(q, c));
    CHECK(c.maxWallHeight >= p.level.wallHeight - .01f);
    CHECK(c.plants.strands.empty());
    CHECK(c.trees.empty());
    CHECK(c.terrain.indices.empty());
    CHECK(c.level.props.size() == intact.props.size());
    // Invalid.
    q = p; q.decay = -1;
    CHECK(!generateRuinLevel(q, c));
    q = p; q.terrainMargin = 1;
    CHECK(!generateRuinLevel(q, c));
}

void fauna() {
    // Every kind and pose: a closed, finite, colored mesh with its origin where it touches the world.
    const struct { CaveCreatureKind kind; CaveCreaturePose pose; } cases[] = {
        {CaveCreatureKind::Bat, CaveCreaturePose::Flying},   {CaveCreatureKind::Bat, CaveCreaturePose::Roosting},
        {CaveCreatureKind::Spider, CaveCreaturePose::Default}, {CaveCreatureKind::Olm, CaveCreaturePose::Default},
        {CaveCreatureKind::CaveFish, CaveCreaturePose::Default}};
    for (const auto& cs : cases) {
        CaveCreatureParams p;
        p.kind = cs.kind;
        p.pose = cs.pose;
        p.seed = 5;
        p.resolution = 64;
        CaveCreature c;
        std::string err;
        CHECK(generateCaveCreature(p, c, &err));
        CHECK(err.empty());
        CHECK(c.mesh.indices.size() > 300);
        CHECK(validMesh(c.mesh));
        CHECK(c.skeleton.finalized());
        CHECK(c.contentHash != 0);
        const Vec3 size = c.boundsMax - c.boundsMin;
        const float longest = std::max(size.x, std::max(size.y, size.z));
        switch (cs.kind) {
        case CaveCreatureKind::Bat:
            if (cs.pose == CaveCreaturePose::Flying) {
                CHECK(size.x > .25f && size.x < .5f); // wing span
                CHECK(c.skeleton.membranes.size() == 3);
            } else {
                CHECK(c.boundsMax.y < .03f && c.boundsMax.y > -.03f); // hangs from its feet at the origin
                CHECK(size.y > size.x);                               // wings folded, head down
            }
            break;
        case CaveCreatureKind::Spider:
            CHECK(std::fabs(c.boundsMin.y) < .01f);  // stands on y = 0
            CHECK(longest > .1f && longest < .25f);
            break;
        case CaveCreatureKind::Olm:
            CHECK(size.z > .2f && size.z < .36f);
            CHECK(c.boundsMin.y > -.02f);
            break;
        case CaveCreatureKind::CaveFish:
            CHECK(size.z > .08f && size.z < .18f);
            break;
        }
        // Colors: the olm has red gills, the bat dark membranes.
        float maxRed = 0, minLum = 1;
        for (std::size_t i = 0; i < c.mesh.vertexCount(); ++i) {
            const Vec3 col = color(c.mesh, i);
            maxRed = std::max(maxRed, col.x - .5f * (col.y + col.z));
            minLum = std::min(minLum, (col.x + col.y + col.z) / 3.f);
        }
        if (cs.kind == CaveCreatureKind::Olm) CHECK(maxRed > .35f);
        if (cs.kind == CaveCreatureKind::Bat) CHECK(minLum < .1f);
        // Determinism, seed variation, scale.
        CaveCreature again;
        CHECK(generateCaveCreature(p, again));
        CHECK(again.contentHash == c.contentHash);
        p.seed = 6;
        CHECK(generateCaveCreature(p, again));
        CHECK(again.contentHash != c.contentHash);
        p.seed = 5;
        p.scale = 2;
        CHECK(generateCaveCreature(p, again));
        CHECK_NEAR(again.boundsMax.x - again.boundsMin.x, 2.f * size.x, .1f * size.x + .01f);
    }
    // Invalid parameters.
    CaveCreatureParams bad;
    CaveCreature c;
    bad.scale = 0;
    CHECK(!generateCaveCreature(bad, c));
    bad = {};
    bad.resolution = 8;
    CHECK(!generateCaveCreature(bad, c));
    bad = {};
    bad.kind = static_cast<CaveCreatureKind>(9);
    CHECK(!generateCaveCreature(bad, c));

    // Placement in a closed cave with a stream: roosting bats under the ceiling,
    // spiders on dry floor, fish in the water, all clear of props.
    CaveLevelParams lp;
    lp.seed = 21;
    lp.chamberCount = 6;
    lp.cutawayHeight = 0;
    lp.river = true;
    lp.voxelSize = .4f;
    CaveLevel level;
    CHECK(generateCaveLevel(lp, level));
    CaveFaunaParams fp;
    fp.density = 1;
    fp.fish = 2;
    std::vector<CaveCreaturePlacement> pl;
    std::string err;
    CHECK(populateCave(level, fp, pl, &err));
    int count[kCaveCreatureKindCount] = {};
    for (const auto& c2 : pl) {
        ++count[static_cast<int>(c2.kind)];
        CHECK(std::isfinite(c2.position.x) && std::isfinite(c2.position.y) && std::isfinite(c2.position.z));
        CHECK(c2.chamber < level.chambers.size());
        for (const auto& pr : level.props) {
            const float dx = pr.position.x - c2.position.x, dz = pr.position.z - c2.position.z;
            if (std::fabs(pr.position.y - c2.position.y) < 2.5f) CHECK(dx * dx + dz * dz >= .25f);
        }
        if (c2.kind == CaveCreatureKind::Bat && c2.pose == CaveCreaturePose::Roosting)
            CHECK(c2.position.y > level.chambers[c2.chamber].center.y + .8f);
        if (c2.kind == CaveCreatureKind::CaveFish) {
            float best = 1e9f;
            for (const auto& st : level.streams)
                for (const auto& q : st.path) best = std::min(best, fuhgl::math::length(q - c2.position));
            CHECK(best < 1.5f);
        }
    }
    CHECK(count[static_cast<int>(CaveCreatureKind::Bat)] > 0);
    CHECK(count[static_cast<int>(CaveCreatureKind::Spider)] > 0);
    CHECK(count[static_cast<int>(CaveCreatureKind::CaveFish)] > 0);
    std::vector<CaveCreaturePlacement> pl2;
    CHECK(populateCave(level, fp, pl2));
    CHECK(pl2.size() == pl.size());
    for (std::size_t i = 0; i < std::min(pl.size(), pl2.size()); ++i) CHECK(pl2[i].seed == pl[i].seed && pl2[i].position.x == pl[i].position.x);
    fp.density = 0;
    CHECK(populateCave(level, fp, pl2));
    CHECK(pl2.empty());
    fp.density = 2;
    CHECK(!populateCave(level, fp, pl2));
    // One placed creature generates.
    if (!pl.empty()) {
        CaveCreature placed;
        CHECK(generatePlacedCreature(pl.front(), 48, placed));
        CHECK(!placed.mesh.indices.empty());
    }
}
void village() {
    VillageParams p;
    p.seed = 4;
    p.houses = 12;
    Village v;
    std::string err;
    CHECK(generateVillage(p, v, &err));
    CHECK(err.empty());
    CHECK(v.roads.size() >= 3);
    CHECK(v.houses.size() >= 6);
    CHECK(static_cast<int>(v.houses.size()) <= p.houses);
    CHECK(validMesh(v.terrain));
    CHECK(validMesh(v.roadSurface));
    CHECK(validMesh(v.square));
    CHECK(validMesh(v.well));
    CHECK(!v.well.indices.empty());
    CHECK(!v.treeBark.indices.empty());
    CHECK(v.squareRadius > 4);
    CHECK(v.contentHash != 0);
    // Houses: oldest first, outside the square, off the roads, not overlapping, on the terrain.
    for (std::size_t i = 0; i < v.houses.size(); ++i) {
        const auto& h = v.houses[i];
        CHECK(!h.mesh.walls.indices.empty() && !h.mesh.roof.indices.empty());
        if (i) CHECK(h.age < v.houses[i - 1].age);
        const float r = std::sqrt(h.position.x * h.position.x + h.position.z * h.position.z);
        CHECK(r > v.squareRadius);
        CHECK(r < p.radius + 1);
        for (const auto& road : v.roads)
            for (const auto& q : road.path) {
                const float dx = q.x - h.position.x, dz = q.z - h.position.z;
                CHECK(dx * dx + dz * dz > .25f * h.params.depth * h.params.depth);
            }
        for (std::size_t j = 0; j < i; ++j) {
            const auto& o = v.houses[j];
            const float d = std::hypot(o.position.x - h.position.x, o.position.z - h.position.z);
            CHECK(d > .5f * (std::min(h.params.width, h.params.depth) + std::min(o.params.width, o.params.depth)));
        }
        // the door faces its road (or the square)
        const Vec3 fwd{std::sin(h.yaw), 0, std::cos(h.yaw)};
        Vec3 target{0, 0, 0};
        if (h.road >= 0) {
            float best = 1e9f;
            for (const auto& q : v.roads[static_cast<std::size_t>(h.road)].path) {
                const float d = std::hypot(q.x - h.position.x, q.z - h.position.z);
                if (d < best) { best = d; target = q; }
            }
        }
        const Vec3 to = target - h.position;
        CHECK(fwd.x * to.x + fwd.z * to.z > 0);
    }
    // Roads start at the square and follow the terrain.
    for (const auto& road : v.roads) {
        CHECK(road.path.size() >= 3);
        for (std::size_t i = 1; i < road.path.size(); ++i)
            CHECK(std::fabs(road.path[i].y - road.path[i - 1].y) < 1.2f);
        if (road.parent < 0) CHECK(std::hypot(road.path.front().x, road.path.front().z) < v.squareRadius);
    }
    int doors = 0;
    for (const auto& s : v.sockets) doors += s.name.find("/door") != std::string::npos;
    CHECK(doors == static_cast<int>(v.houses.size()));
    // Old houses age: ivy grows on them.
    CHECK(v.ivy.leafCount > 0);
    // Determinism and variation.
    Village again;
    CHECK(generateVillage(p, again));
    CHECK(again.contentHash == v.contentHash);
    p.seed = 5;
    CHECK(generateVillage(p, again));
    CHECK(again.contentHash != v.contentHash);
    // Eras, no terrain, young village (no ivy).
    for (Era e : {Era::Antique, Era::Modern}) {
        VillageParams q = p;
        q.era = e;
        q.houses = 5;
        q.terrainMargin = 0;
        q.age = 0;
        q.trees = 0;
        Village w;
        CHECK(generateVillage(q, w));
        CHECK(w.terrain.indices.empty());
        CHECK(w.ground.indices.empty());
        CHECK(w.ivy.leafCount == 0);
        CHECK(w.treeBark.indices.empty());
        CHECK(!w.houses.empty());
        for (const auto& h : w.houses) CHECK(h.params.context.era == e);
    }
    // Invalid.
    VillageParams bad;
    bad.houses = 2;
    CHECK(!generateVillage(bad, v));
    bad = {};
    bad.terrainMargin = 3;
    CHECK(!generateVillage(bad, v));
    bad = {};
    bad.radius = 200;
    CHECK(!generateVillage(bad, v));
}
}  // namespace

int main() {
    weathering();
    overgrowth();
    ruins();
    fauna();
    village();
    std::printf("grown_world: %d checks, %d failures\n", fuhglgraphicstest::checks(), fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures() ? 1 : 0;
}
