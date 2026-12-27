// PA-1c: grown cave levels (generateCaveLevel).
#include "test_framework.hpp"
#include <fuhglgraphics/particles/particle_system.hpp>
#include <fuhglgraphics/world/cave_atmosphere.hpp>
#include <fuhglgraphics/procedural/cave_level.hpp>
#include <fuhglgraphics/scene/picking.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <queue>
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
    const float e = 1e-3f;
    for (unsigned i = 0; i < m.vertexCount(); ++i) {
        const Vec3 v = position(m, i);
        if (v.x < b.minimum.x - e || v.x > b.maximum.x + e || v.y < b.minimum.y - e || v.y > b.maximum.y + e ||
            v.z < b.minimum.z - e || v.z > b.maximum.z + e) return false;
    }
    return true;
}
/// Nearest hit distance along the ray (or a large value).
float cast(const MeshData& m, Vec3 start, Vec3 dir) {
    const scene::Ray ray{start, dir};
    float best = 1e9f;
    for (std::size_t i = 0; i < m.indices.size(); i += 3) {
        const Vec3 a = position(m, m.indices[i]), b = position(m, m.indices[i + 1]), c = position(m, m.indices[i + 2]);
        // Cheap reject: the ray only runs along an axis or a short segment in these tests.
        const float lo = std::min({a.x, b.x, c.x}), hi = std::max({a.x, b.x, c.x});
        const float lz = std::min({a.z, b.z, c.z}), hz = std::max({a.z, b.z, c.z});
        if (dir.x == 0 && dir.z == 0 && (start.x < lo || start.x > hi || start.z < lz || start.z > hz)) continue;
        float t, u, v;
        if (scene::rayIntersectTriangle(ray, a, b, c, t, u, v) && t >= 0) best = std::min(best, t);
    }
    return best;
}
float castCave(const CaveLevel& d, Vec3 start, Vec3 dir) {
    return std::min(cast(d.rock, start, dir), cast(d.floor, start, dir));
}
const AssetSocket* socket(const CaveLevel& d, const std::string& name) {
    for (const auto& s : d.sockets) if (s.name == name) return &s;
    return nullptr;
}
bool generate(const CaveLevelParams& p, CaveLevel& d) {
    std::string error;
    const bool ok = generateCaveLevel(p, d, &error);
    if (!ok) std::printf("  generateCaveLevel failed: %s\n", error.c_str());
    return ok;
}

void names() {
    std::set<std::string> seen;
    for (int t = 0; t < kCaveChamberTypeCount; ++t) {
        const char* n = caveChamberTypeName(static_cast<CaveChamberType>(t));
        CHECK(n != nullptr);
        if (n) seen.insert(n);
    }
    CHECK((seen.size()) == (static_cast<std::size_t>(kCaveChamberTypeCount)));
}

void structure(const CaveLevelParams& p, const CaveLevel& d) {
    CHECK((d.chambers.size()) == (static_cast<std::size_t>(p.chamberCount)));
    CHECK(d.tunnels.size() >= d.chambers.size() - 1);
    CHECK(d.entrance != d.exit);
    CHECK(d.chambers[d.entrance].type == CaveChamberType::Entrance);
    CHECK(d.chambers[d.exit].type == CaveChamberType::Exit);
    // Connected graph; depth is the BFS distance; the exit is the deepest chamber.
    std::vector<int> dist(d.chambers.size(), -1);
    std::queue<unsigned> q;
    dist[d.entrance] = 0;
    q.push(d.entrance);
    while (!q.empty()) {
        const unsigned c = q.front();
        q.pop();
        for (unsigned t : d.chambers[c].tunnels) {
            const auto& T = d.tunnels[t];
            CHECK(T.chamberA == c || T.chamberB == c);
            const unsigned o = T.chamberA == c ? T.chamberB : T.chamberA;
            if (dist[o] < 0) { dist[o] = dist[c] + 1; q.push(o); }
        }
    }
    int deepest = 0;
    for (const auto& c : d.chambers) {
        CHECK(dist[c.id] >= 0);
        CHECK((c.depth) == (dist[c.id]));
        deepest = std::max(deepest, c.depth);
        CHECK(c.radius >= p.minRadius - 1e-4f && c.radius <= p.maxRadius + 1e-4f);
    }
    CHECK((d.chambers[d.exit].depth) == (deepest));
    for (const auto& T : d.tunnels) {
        CHECK(T.chamberA != T.chamberB);
        CHECK(T.path.size() >= 2);
        CHECK(T.width > 1.5f);
        CHECK(T.grade <= .5f);
        const float step = std::fabs(d.chambers[T.chamberA].floorHeight - d.chambers[T.chamberB].floorHeight);
        CHECK(step <= p.heightVariation + 1e-4f);
    }
}

/// Floor under every tunnel path point, and head room above it.
void passable(const CaveLevel& d, float cutaway) {
    for (const auto& T : d.tunnels) {
        for (std::size_t i = 1; i + 1 < T.path.size(); ++i) {
            const Vec3 at = T.path[i];
            const float down = castCave(d, at + Vec3{0, 1.2f, 0}, {0, -1, 0});
            CHECK(down > .6f && down < 2.4f);
            const float up = castCave(d, at + Vec3{0, .8f, 0}, {0, 1, 0});
            CHECK(up > (cutaway > 0 ? std::min(1.f, cutaway - 1.f) : 1.f));
        }
    }
}

void puddles(const CaveLevel& d) {
    for (const auto& pd : d.puddles) {
        CHECK(pd.chamber < d.chambers.size());
        CHECK(pd.depth > .03f && pd.depth < 1.5f);
        CHECK(pd.radius > .5f);
        // Ground lies below the water surface at the center.
        const float down = castCave(d, pd.center + Vec3{0, .02f, 0}, {0, -1, 0});
        CHECK(down > .02f && down < pd.depth + .4f);
    }
}

void props(const CaveLevel& d) {
    for (std::size_t i = 0; i < d.props.size(); ++i) {
        const auto& a = d.props[i];
        CHECK(a.room >= 0 && a.room < static_cast<int>(d.chambers.size()));
        const float down = castCave(d, a.position + Vec3{0, .5f, 0}, {0, -1, 0});
        CHECK(down > .25f && down < .9f);
        for (const auto& pd : d.puddles)
            CHECK(std::hypot(a.position.x - pd.center.x, a.position.z - pd.center.z) > pd.radius * .8f);
        for (std::size_t j = i + 1; j < d.props.size(); ++j) {
            const auto& b = d.props[j];
            CHECK(std::hypot(a.position.x - b.position.x, a.position.z - b.position.z) > .3f);
        }
    }
    // Every chamber is lit.
    for (const auto& c : d.chambers) {
        bool lit = false;
        for (const auto& l : d.lights)
            lit = lit || std::hypot(l.position.x - c.center.x, l.position.z - c.center.z) < c.radius * 1.6f;
        CHECK(lit);
    }
}

void outputs(const CaveLevel& d) {
    CHECK((d.materials.size()) == (static_cast<std::size_t>(10)));
    const MeshData* meshes[] = {&d.rock, &d.floor, &d.stones, &d.formations, &d.water, &d.flow, &d.crystals, &d.fungi, &d.timber, &d.iron};
    for (const MeshData* m : meshes) CHECK(validMesh(*m, d.bounds));
    CHECK(d.rock.indices.size() > 3000);
    CHECK(d.floor.indices.size() > 3000);
    CHECK(d.stones.indices.size() > 0);
    CHECK((d.water.indices.empty()) == (d.puddles.empty()));
    // Wet surfaces are glossier than the dry rock.
    CHECK(d.materials[1].roughness < d.materials[0].roughness);
    CHECK(d.materials[2].roughness < d.materials[1].roughness);
    CHECK(d.materials[4].roughness < d.materials[2].roughness);
    CHECK(socket(d, "entrance") != nullptr);
    CHECK(socket(d, "exit") != nullptr);
    for (const auto& c : d.chambers) CHECK(socket(d, "chamber/" + std::to_string(c.id) + "/center") != nullptr);
    for (const auto& t : d.tunnels) CHECK(socket(d, "tunnel/" + std::to_string(t.id)) != nullptr);
}

void level() {
    for (Era era : kEras) {
        for (unsigned seed : {7u, 21u}) {
            CaveLevelParams p;
            p.era = era;
            p.seed = seed;
            CaveLevel d;
            CHECK(generate(p, d));
            structure(p, d);
            outputs(d);
            passable(d, p.cutawayHeight);
            puddles(d);
            props(d);
            CHECK(!d.props.empty());
            CHECK(!d.puddles.empty());
            // Height differences between the chambers.
            float lo = 1e9f, hi = -1e9f;
            for (const auto& c : d.chambers) { lo = std::min(lo, c.floorHeight); hi = std::max(hi, c.floorHeight); }
            CHECK(hi - lo >= 1.f);
        }
    }
}

void determinism() {
    CaveLevelParams p;
    CaveLevel a, b, c;
    CHECK(generate(p, a));
    CHECK(generate(p, b));
    CHECK((a.topologyHash) == (b.topologyHash));
    CHECK((a.contentHash) == (b.contentHash));
    CHECK((a.rock.vertices.size()) == (b.rock.vertices.size()));
    p.seed = 8;
    CHECK(generate(p, c));
    CHECK(a.topologyHash != c.topologyHash);
    CHECK(a.contentHash != c.contentHash);
    // The era changes only the furnishing, not the rock.
    CaveLevelParams q;
    q.era = Era::Modern;
    CaveLevel m;
    CHECK(generate(q, m));
    CHECK((a.topologyHash) == (m.topologyHash));
    CHECK(a.contentHash != m.contentHash);
}

void variants() {
    {   // Flat cave: no height variation.
        CaveLevelParams p;
        p.heightVariation = 0;
        p.terraceChance = 0;
        CaveLevel d;
        CHECK(generate(p, d));
        for (const auto& c : d.chambers) CHECK(std::fabs(c.floorHeight - d.chambers[0].floorHeight) < 1e-4f);
        for (const auto& t : d.tunnels) CHECK(t.grade < 1e-3f);
    }
    {   // Dry and bare.
        CaveLevelParams p;
        p.wetness = 0;
        p.stoneDensity = 0;
        p.formations = false;
        p.furnish = false;
        CaveLevel d;
        CHECK(generate(p, d));
        CHECK(d.puddles.empty());
        CHECK(d.water.indices.empty());
        CHECK(d.formations.indices.empty());
        CHECK(d.props.empty());
        CHECK(d.lights.empty());
    }
    {   // Closed ceilings: a roof above the tunnels, stalactites allowed.
        CaveLevelParams p;
        p.cutawayHeight = 0;
        p.chamberCount = 4;
        CaveLevel d;
        CHECK(generate(p, d));
        passable(d, 0);
        for (const auto& t : d.tunnels) {
            const float up = castCave(d, t.path[t.path.size() / 2] + Vec3{0, .8f, 0}, {0, 1, 0});
            CHECK(up < 6.f);
        }
    }
    {   // Small and large.
        CaveLevelParams p;
        p.chamberCount = 2;
        p.loops = 0;
        CaveLevel d;
        CHECK(generate(p, d));
        structure(p, d);
        p.chamberCount = 14;
        p.loops = 4;
        p.voxelSize = .45f;
        CHECK(generate(p, d));
        structure(p, d);
    }
}

/// PA-3d: stream, crystals, fungi, drips and fog.
void features() {
    for (unsigned seed : {7u, 21u, 3u}) {
        CaveLevelParams p;
        p.seed = seed;
        p.river = true;
        p.crystals = .6f;
        p.mushrooms = .6f;
        p.drips = 1;
        p.fog = 1;
        CaveLevel d;
        CHECK(generate(p, d));
        structure(p, d);
        outputs(d);
        passable(d, p.cutawayHeight);
        props(d);
        CHECK(d.streams.size() == 1);
        if (d.streams.empty()) continue;
        const CaveStream& st = d.streams.front();
        CHECK(st.path.size() > 10);
        CHECK(st.path.size() == st.width.size());
        CHECK(st.chambers.size() >= 2);
        // Water never flows uphill; it runs below the surrounding floor.
        for (std::size_t i = 1; i < st.path.size(); ++i) CHECK(st.path[i].y <= st.path[i - 1].y + 1e-4f);
        for (std::size_t i = 0; i < st.path.size(); i += 5) {
            const Vec3 q = st.path[i];
            const float down = castCave(d, q + Vec3{0, .05f, 0}, {0, -1, 0});
            CHECK(down > .05f && down < 1.5f);  // channel bed below the water
        }
        CHECK(st.fallHeight > 1.5f);
        CHECK(st.springTop.y > st.springFoot.y + 1.5f);
        CHECK(!d.flow.indices.empty());
        CHECK(socket(d, "spring") != nullptr && socket(d, "river_mouth") != nullptr);
        // Plunge pool and end pool exist as water surfaces.
        bool springPool = false, endPool = false;
        for (const auto& pd : d.puddles) {
            springPool = springPool || std::hypot(pd.center.x - st.springFoot.x, pd.center.z - st.springFoot.z) < .5f;
            endPool = endPool || std::hypot(pd.center.x - st.mouth.x, pd.center.z - st.mouth.z) < .5f;
        }
        CHECK(springPool && endPool);
        // Props, stalagmites and spawns stay out of the stream.
        for (const auto& pl : d.props)
            for (std::size_t i = 0; i < st.path.size(); ++i)
                CHECK(std::hypot(pl.position.x - st.path[i].x, pl.position.z - st.path[i].z) > st.width[i] * .5f);
        CHECK(!d.crystalChambers.empty());
        CHECK(!d.fungalChambers.empty());
        CHECK(!d.crystals.indices.empty());
        CHECK(!d.fungi.indices.empty());
        CHECK(d.materials[6].emissive.x > 0 && d.materials[7].emissive.x > 0);
        for (unsigned id : d.crystalChambers)
            for (unsigned f : d.fungalChambers) CHECK(id != f);
        CHECK(!d.drips.empty());
        for (const auto& dp : d.drips) {
            CHECK(dp.source.y > dp.impact.y + .5f);
            CHECK(dp.interval > 0);
            CHECK(dp.chamber < d.chambers.size());
        }
        CHECK(!d.fog.empty());
        for (const auto& fg : d.fog) CHECK(fg.radius > 0 && fg.density > 0 && fg.density <= 1);
    }
    // Defaults: no stream, no crystals, no fungi; drips/fog off when 0.
    CaveLevelParams q;
    q.drips = 0;
    q.fog = 0;
    CaveLevel d;
    CHECK(generate(q, d));
    CHECK(d.streams.empty() && d.flow.indices.empty() && d.crystals.indices.empty() && d.fungi.indices.empty());
    CHECK(d.drips.empty() && d.fog.empty());
}

float totalFogDensity(const CaveLevel& d) {
    float sum = 0;
    for (const auto& f : d.fog) sum += f.density;
    return sum;
}

/// Atmosphere: skylight shafts, dust and spores, caustics, columns and scree, the master dial.
void atmosphereData() {
    int caustics = 0, causticsOnWall = 0;
    for (unsigned seed : {7u, 21u, 3u}) {
        CaveLevelParams base;
        base.seed = seed;
        base.cutawayHeight = 0;     // closed ceiling: only then a hole means a skylight
        base.chamberCount = 6;
        base.river = true;
        base.mushrooms = .6f;
        base.voxelSize = .4f;
        CaveLevel b;
        CHECK(generate(base, b));
        // Defaults: nothing of the new data.
        CHECK(b.shafts.empty() && b.dust.empty() && b.caustics.empty());

        CaveLevelParams p = base;
        p.lightShafts = 1;
        p.dust = 1;
        CaveLevel d;
        CHECK(generate(p, d));
        structure(p, d);
        outputs(d);
        passable(d, 0);
        CHECK(!d.shafts.empty());
        CHECK(d.shafts.size() * 2 >= d.chambers.size());
        CHECK((d.lights.size()) == (b.lights.size() + d.shafts.size()));
        int spores = 0, dustInBeams = 0;
        for (const auto& du : d.dust) {
            CHECK(du.chamber < d.chambers.size());
            CHECK(du.radius > 0 && du.height > 0 && du.density > 0);
            (du.spores ? spores : dustInBeams)++;
        }
        CHECK(spores == static_cast<int>(d.fungalChambers.size()));
        CHECK(dustInBeams >= static_cast<int>(d.shafts.size()));
        for (const auto& sh : d.shafts) {
            CHECK(sh.chamber < d.chambers.size());
            CHECK(sh.radius >= .6f && sh.radius <= 1.1f + 1e-4f);
            CHECK(sh.intensity >= .7f - 1e-4f && sh.intensity <= 1.f + 1e-4f);
            CHECK(sh.foot.y < sh.ceilingY && sh.ceilingY < sh.top.y);
            CHECK(std::fabs(sh.direction.y + 1.f) < 1e-4f);
            // The beam path is open: nothing blocks a ray from the floor up through the hole ...
            const Vec3 from = sh.foot + Vec3{0, .4f, 0};
            CHECK(castCave(d, from, {0, 1, 0}) > 1e8f);
            // ... while the same spot is closed rock without the hole.
            CHECK(castCave(b, from, {0, 1, 0}) < 1e8f);
        }
        // An open view (cutaway) has no need for holes: no shafts, same cave.
        CaveLevelParams open = p;
        open.cutawayHeight = 2.8f;
        CaveLevel o, o0;
        CHECK(generate(open, o));
        open.lightShafts = 0;
        open.dust = 0;
        CHECK(generate(open, o0));
        CHECK(o.shafts.empty());
        CHECK(o.rock.vertices.size() == o0.rock.vertices.size());

        // Master dial: raises the single settings and keeps the cave valid.
        CaveLevelParams a = base;
        a.atmosphere = 1;
        a.detail = 0;
        CaveLevel at;
        CHECK(generate(a, at));
        structure(a, at);
        outputs(at);
        passable(at, 0);
        CHECK(!at.shafts.empty() && !at.dust.empty());
        CHECK(totalFogDensity(at) > totalFogDensity(b));
        CHECK(at.contentHash != b.contentHash);
        CaveLevel at2;
        CHECK(generate(a, at2));
        CHECK(at.contentHash == at2.contentHash && at.shafts.size() == at2.shafts.size());

        // Caustics sit on the wall near water and face into the cave.
        CaveLevelParams cp = base;
        cp.caustics = 1;
        CaveLevel c;
        CHECK(generate(cp, c));
        CHECK(!c.caustics.empty());
        for (const auto& ca : c.caustics) {
            CHECK(ca.chamber < c.chambers.size());
            CHECK(ca.radius >= .8f && ca.intensity > 0 && ca.intensity <= 1.f);
            CHECK(std::fabs(std::sqrt(ca.normal.x * ca.normal.x + ca.normal.y * ca.normal.y + ca.normal.z * ca.normal.z) - 1.f) < 1e-3f);
            ++caustics;
            const float into = castCave(c, ca.position + ca.normal * .5f, ca.normal * -1.f);
            if (into < 1.2f) ++causticsOnWall;
        }

        // Detail: extra columns and scree; the cave stays walkable.
        CaveLevelParams dp = base;
        dp.detail = 1;
        CaveLevel dd;
        CHECK(generate(dp, dd));
        structure(dp, dd);
        outputs(dd);
        passable(dd, 0);
        CHECK(dd.stones.indices.size() > b.stones.indices.size());
        CHECK(dd.contentHash != b.contentHash);
    }
    CHECK(caustics > 0);
    CHECK(causticsOnWall * 10 >= caustics * 7);   // at least 70 % really lie on the rock
    std::printf("atmosphere: caustics %d (on rock %d)\n", caustics, causticsOnWall);

    // Each setting changes the content hash on its own; the dials are validated.
    CaveLevelParams p0;
    CaveLevel h0;
    CHECK(generate(p0, h0));
    for (int which = 0; which < 5; ++which) {
        CaveLevelParams p = p0;
        p.cutawayHeight = 0;
        CaveLevelParams q = p;
        (which == 0 ? q.lightShafts : which == 1 ? q.dust : which == 2 ? q.caustics : which == 3 ? q.detail : q.atmosphere) = .8f;
        CaveLevel x, y;
        CHECK(generate(p, x));
        CHECK(generate(q, y));
        CHECK(x.contentHash != y.contentHash || which == 1 || which == 2);  // dust and caustics need fungi / water to show
    }
    for (int which = 0; which < 5; ++which) {
        for (float bad : {-.1f, 1.1f}) {
            CaveLevelParams p;
            (which == 0 ? p.lightShafts : which == 1 ? p.dust : which == 2 ? p.caustics : which == 3 ? p.detail : p.atmosphere) = bad;
            CaveLevel x;
            CHECK(!generate(p, x));
        }
    }
}

/// Atmosphere: caveAtmosphere() turns the effect data into particle emitters.
void atmosphereEmitters() {
    namespace pt = fuhglgraphics::world;
    namespace pp = fuhglgraphics::particles;
    CaveLevelParams p;
    p.cutawayHeight = 0;
    p.chamberCount = 6;
    p.river = true;
    p.mushrooms = .6f;
    p.atmosphere = 1;
    p.voxelSize = .4f;
    CaveLevel d;
    CHECK(generate(p, d));

    const pt::CaveAtmosphere a = pt::caveAtmosphere(d);
    int kinds[6] = {};
    for (const auto& e : a.emitters) {
        ++kinds[static_cast<int>(e.kind)];
        CHECK(std::isfinite(e.config.position.x) && std::isfinite(e.config.position.y) && std::isfinite(e.config.position.z));
        CHECK(e.config.position.y > d.bounds.minimum.y - 1.f && e.config.position.y < d.bounds.maximum.y + 1.f);
        CHECK(e.config.rate > 0 && e.config.lifetime > 0 && e.config.size > 0);
        CHECK(e.config.alpha > 0 && e.config.alpha <= 1.f);
        CHECK(e.maxParticles >= 8);
        CHECK(pt::caveEffectKindName(e.kind) != nullptr);
    }
    const auto count = [&](pt::CaveEffectKind k) { return kinds[static_cast<int>(k)]; };
    CHECK(count(pt::CaveEffectKind::Drip) > 0 && count(pt::CaveEffectKind::Drip) == count(pt::CaveEffectKind::Splash));
    CHECK(count(pt::CaveEffectKind::Fog) > 0);
    CHECK(count(pt::CaveEffectKind::Dust) > 0);
    CHECK(count(pt::CaveEffectKind::Spores) > 0);
    CHECK(count(pt::CaveEffectKind::ShaftHaze) == static_cast<int>(d.shafts.size()));
    CHECK(a.look.volumetricAnisotropy > pt::CaveAtmosphereLook{}.volumetricAnisotropy - 1e-4f);

    // A drop falls from the ceiling spot to the floor: the longest-lived one lands at the floor.
    for (const auto& e : a.emitters) {
        if (e.kind != pt::CaveEffectKind::Drip) continue;
        const float fall = e.config.lifetime * 1.5f;
        const float dropped = .5f * 9.81f * fall * fall;
        bool matched = false;
        for (const auto& dp : d.drips)
            if (std::fabs(dp.source.x - e.config.position.x) < 1e-4f && std::fabs(dp.source.y - e.config.position.y) < 1e-4f &&
                std::fabs((dp.source.y - dp.impact.y) - dropped) < .05f) matched = true;
        CHECK(matched);
    }
    // The drops really run in the CPU simulation.
    for (const auto& e : a.emitters) {
        if (e.kind != pt::CaveEffectKind::Drip) continue;
        pp::CpuSim sim(e.config.seed);
        int peak = 0;
        for (int i = 0; i < 1200; ++i) {
            sim.emit(e.config, 1.f / 60.f);
            sim.integrate(e.config, 1.f / 60.f);
            peak = std::max(peak, sim.alive());
        }
        CHECK(peak > 0 && peak <= e.maxParticles);   // drops are rare: look at the peak, not the last frame
        break;
    }

    // Caps and switches.
    pt::CaveAtmosphereOptions few;
    few.maxDrips = 3;
    few.maxFog = 2;
    few.maxDust = 1;
    const pt::CaveAtmosphere f = pt::caveAtmosphere(d, few);
    int drips = 0, fog = 0, dust = 0;
    for (const auto& e : f.emitters) {
        drips += e.kind == pt::CaveEffectKind::Drip;
        fog += e.kind == pt::CaveEffectKind::Fog;
        dust += e.kind == pt::CaveEffectKind::Dust || e.kind == pt::CaveEffectKind::Spores;
    }
    CHECK(drips == 3 && fog <= 2 && dust == 1);
    pt::CaveAtmosphereOptions none;
    none.drips = none.fog = none.dust = none.shafts = false;
    CHECK(pt::caveAtmosphere(d, none).emitters.empty());
    pt::CaveAtmosphereOptions off;
    off.intensity = 0;
    CHECK(pt::caveAtmosphere(d, off).emitters.empty());
    CHECK(pt::caveAtmosphere(CaveLevel{}).emitters.empty());
    // Deterministic, and a stronger intensity emits more.
    const pt::CaveAtmosphere a2 = pt::caveAtmosphere(d);
    CHECK(a.emitters.size() == a2.emitters.size());
    for (std::size_t i = 0; i < a.emitters.size() && i < a2.emitters.size(); ++i)
        CHECK(a.emitters[i].config.seed == a2.emitters[i].config.seed && a.emitters[i].config.rate == a2.emitters[i].config.rate);
    pt::CaveAtmosphereOptions strong;
    strong.intensity = 2;
    const pt::CaveAtmosphere s2 = pt::caveAtmosphere(d, strong);
    CHECK(s2.emitters.size() == a.emitters.size() && s2.emitters[0].config.rate > a.emitters[0].config.rate);
}

float distToPath(Vec3 q, const CaveTunnel& t) {
    float best = 1e9f;
    for (const Vec3& a : t.path) best = std::min(best, std::hypot(a.x - q.x, a.z - q.z));
    return best;
}
/// Phase 3: mine galleries (timber frames, rails, carts, storage niches, cave-ins).
void mines() {
    // Default: no mines, nothing of the new data, no new meshes.
    {
        CaveLevelParams p;
        p.chamberCount = 6;
        CaveLevel d;
        CHECK(generate(p, d));
        for (const auto& t : d.tunnels) CHECK(!t.mine);
        CHECK(d.rails.empty() && d.frames.empty() && d.carts.empty() && d.niches.empty() && d.collapses.empty());
        CHECK(d.timber.indices.empty() && d.iron.indices.empty());
    }
    for (unsigned seed : {7u, 21u}) {
        CaveLevelParams p;
        p.seed = seed;
        p.chamberCount = 6;
        p.mineShare = 1.f;
        p.carts = 1.f;
        p.mineStorage = 1.f;
        p.collapse = .8f;
        p.furnish = true;
        CaveLevel d;
        CHECK(generate(p, d));
        std::size_t mineTunnels = 0;
        for (const auto& t : d.tunnels) mineTunnels += t.mine ? 1 : 0;
        CHECK(mineTunnels >= 1);
        CHECK(!d.frames.empty() && !d.rails.empty());
        CHECK(!d.timber.indices.empty() && !d.iron.indices.empty());
        CHECK(validMesh(d.timber, d.bounds) && validMesh(d.iron, d.bounds));
        passable(d, p.cutawayHeight);
        // Rails lie on the floor of a mine gallery.
        for (const auto& r : d.rails) {
            CHECK(r.tunnel < d.tunnels.size() && d.tunnels[r.tunnel].mine);
            CHECK(r.path.size() >= 3);
            for (std::size_t i = 0; i < r.path.size(); i += 3) {
                const float down = castCave(d, r.path[i] + Vec3{0, .5f, 0}, {0, -1, 0});
                CHECK(std::fabs(down - .5f) < .2f);
            }
        }
        // Frames: in mine galleries only, evenly spaced, standing on the floor, never inside a cave-in.
        for (std::size_t i = 0; i < d.frames.size(); ++i) {
            const auto& f = d.frames[i];
            CHECK(f.tunnel < d.tunnels.size() && d.tunnels[f.tunnel].mine);
            CHECK(distToPath(f.position, d.tunnels[f.tunnel]) < 1.5f);
            for (std::size_t j = i + 1; j < d.frames.size(); ++j) {
                if (d.frames[j].tunnel != f.tunnel) continue;
                const Vec3 q = d.frames[j].position;
                CHECK(std::hypot(q.x - f.position.x, q.z - f.position.z) > p.timberSpacing * .6f);
            }
            for (const auto& c : d.collapses)
                if (c.tunnel == f.tunnel) CHECK(std::hypot(c.center.x - f.position.x, c.center.z - f.position.z) > 1.f);
        }
        // Carts stand on the rails, apart from each other.
        for (std::size_t i = 0; i < d.carts.size(); ++i) {
            CHECK(d.tunnels[d.carts[i].tunnel].mine);
            float rd = 1e9f;
            for (const auto& r : d.rails)
                if (r.tunnel == d.carts[i].tunnel) {
                    for (std::size_t k = 0; k + 1 < r.path.size(); ++k) {
                        // distance to the segment (xz)
                        const Vec3 a = r.path[k], b = r.path[k + 1], c = d.carts[i].position;
                        const float vx = b.x - a.x, vz = b.z - a.z, l2 = vx * vx + vz * vz;
                        const float t = l2 > 0 ? std::clamp(((c.x - a.x) * vx + (c.z - a.z) * vz) / l2, 0.f, 1.f) : 0.f;
                        rd = std::min(rd, std::hypot(c.x - (a.x + vx * t), c.z - (a.z + vz * t)));
                    }
                }
            CHECK(rd < .15f);
            for (std::size_t j = i + 1; j < d.carts.size(); ++j)
                CHECK(std::hypot(d.carts[i].position.x - d.carts[j].position.x, d.carts[i].position.z - d.carts[j].position.z) > 1.5f);
        }
        // Storage niches are open pockets next to the gallery; cave-ins sit beside the walkway.
        for (const auto& n : d.niches) {
            CHECK(d.tunnels[n.tunnel].mine);
            const float down = castCave(d, n.center + Vec3{0, 1.f, 0}, {0, -1, 0});
            CHECK(down > .6f && down < 1.6f);
            CHECK(castCave(d, n.center + Vec3{0, .8f, 0}, {0, 1, 0}) > 1.f);
            CHECK(distToPath(n.center, d.tunnels[n.tunnel]) > .5f);
        }
        for (const auto& c : d.collapses) {
            CHECK(d.tunnels[c.tunnel].mine);
            CHECK(c.radius > .5f);
            CHECK(distToPath(c.center, d.tunnels[c.tunnel]) > .5f);
        }
        // Same input, same level.
        CaveLevel again;
        CHECK(generate(p, again));
        CHECK(again.contentHash == d.contentHash);
        CHECK(again.frames.size() == d.frames.size() && again.carts.size() == d.carts.size() && again.niches.size() == d.niches.size());
    }
    // Switches: no rails / carts / niches / cave-ins; timber spacing changes the frame count; the share changes the level.
    CaveLevelParams p;
    p.chamberCount = 6;
    p.mineShare = 1.f;
    CaveLevel base, off, dense, sparse, half;
    CHECK(generate(p, base));
    CaveLevelParams q = p;
    q.rails = false; q.carts = 0; q.mineStorage = 0; q.collapse = 0;
    CHECK(generate(q, off));
    CHECK(off.rails.empty() && off.carts.empty() && off.niches.empty() && off.collapses.empty() && !off.frames.empty());
    q = p; q.timberSpacing = 1.5f; q.collapse = 0;
    CHECK(generate(q, dense));
    q.timberSpacing = 4.f;
    CHECK(generate(q, sparse));
    CHECK(dense.frames.size() > sparse.frames.size());
    q = p; q.mineShare = .4f;
    CHECK(generate(q, half));
    CHECK(half.contentHash != base.contentHash);
}

/// Phase 4: several streams, lakes, flooded galleries and wooden walkways.
void water() {
    {   // Default: none of it.
        CaveLevelParams p;
        p.chamberCount = 6;
        CaveLevel d;
        CHECK(generate(p, d));
        CHECK(d.floods.empty() && d.bridges.empty() && d.streams.empty());
        for (const auto& pd : d.puddles) CHECK(!pd.lake);
    }
    for (unsigned seed : {7u, 21u}) {   // streams
        CaveLevelParams p;
        p.seed = seed;
        p.chamberCount = 12;
        p.streamCount = 3;
        p.bridges = 1.f;
        CaveLevel d;
        CHECK(generate(p, d));
        CHECK(d.streams.size() >= 2 && d.streams.size() <= 3);
        std::vector<char> used(d.chambers.size(), 0);
        for (std::size_t i = 0; i < d.streams.size(); ++i) {
            const auto& st = d.streams[i];
            CHECK(st.path.size() >= 4 && st.path.size() == st.width.size());
            for (std::size_t k = 1; k < st.path.size(); ++k) CHECK(st.path[k].y <= st.path[k - 1].y + 1e-4f);   // never uphill
            for (unsigned c : st.chambers) { CHECK(!used[c]); used[c] = 1; }   // every stream has its own chambers
            CHECK(st.fallHeight > 1.f);
            const std::string suffix = i ? "_" + std::to_string(i) : "";
            bool spring = false, mouth = false;
            for (const auto& so : d.sockets) { spring = spring || so.name == "spring" + suffix; mouth = mouth || so.name == "river_mouth" + suffix; }
            CHECK(spring && mouth);
        }
        passable(d, p.cutawayHeight);
        puddles(d);
        for (const auto& b : d.bridges) {
            if (b.kind != CaveBridgeKind::Footbridge) continue;
            CHECK(b.chamber < d.chambers.size());
            const float len = std::hypot(b.end.x - b.start.x, b.end.z - b.start.z);
            CHECK(len > 1.5f && len < 4.f);
            // Deck stands just above the banks.
            CHECK(std::fabs(b.start.y - b.end.y) < .01f);
            CHECK(castCave(d, b.start + Vec3{0, .3f, 0}, {0, -1, 0}) < .9f);
        }
        CHECK(!d.timber.indices.empty());
    }
    {   // river = true still means exactly one stream, and streamCount raises it.
        CaveLevelParams p;
        p.chamberCount = 12;
        p.river = true;
        CaveLevel one, two;
        CHECK(generate(p, one));
        CHECK(one.streams.size() == 1);
        p.streamCount = 2;
        CHECK(generate(p, two));
        CHECK(two.streams.size() >= 1 && two.streams.size() <= 2);
        CHECK(two.contentHash != one.contentHash || two.streams.size() == 1);
    }
    for (unsigned seed : {7u, 21u}) {   // lakes
        CaveLevelParams p;
        p.seed = seed;
        p.chamberCount = 10;
        p.lakes = 1.f;
        p.bridges = 1.f;
        CaveLevel d;
        CHECK(generate(p, d));
        std::size_t lakes = 0;
        for (const auto& pd : d.puddles) {
            if (!pd.lake) continue;
            ++lakes;
            CHECK(pd.radius >= 2.2f && pd.radius <= 6.f);
            CHECK(pd.depth > .4f);
        }
        CHECK(lakes >= 1);
        passable(d, p.cutawayHeight);
        puddles(d);
        for (const auto& b : d.bridges) {
            if (b.kind != CaveBridgeKind::Jetty) continue;
            // The jetty reaches out over a lake: its tip is above water, its start on land.
            bool over = false;
            for (const auto& pd : d.puddles)
                over = over || (pd.lake && std::hypot(b.end.x - pd.center.x, b.end.z - pd.center.z) < pd.radius * .8f && b.end.y > pd.center.y);
            CHECK(over);
            CHECK(castCave(d, b.start + Vec3{0, .3f, 0}, {0, -1, 0}) < 1.f);
        }
        CaveLevelParams small = p, big = p;
        small.lakeSize = .5f;
        big.lakeSize = 2.f;
        CaveLevel smaller, bigger;
        CHECK(generate(small, smaller));
        CHECK(generate(big, bigger));
        float rBig = 0;
        for (const auto& pd : smaller.puddles) if (pd.lake) CHECK(std::fabs(pd.radius - 2.2f) < 1e-3f);   // .5 * .5 * R stays under the 2.2 m floor
        for (const auto& pd : bigger.puddles) if (pd.lake) rBig = std::max(rBig, pd.radius);
        CHECK(rBig > 2.6f);
    }
    for (unsigned seed : {7u, 21u}) {   // flooded galleries
        CaveLevelParams p;
        p.seed = seed;
        p.chamberCount = 6;
        p.mineShare = 1.f;
        p.flooded = 1.f;
        p.bridges = 1.f;
        CaveLevel d;
        CHECK(generate(p, d));
        CHECK(!d.floods.empty());
        std::size_t boardwalks = 0;
        for (const auto& b : d.bridges) boardwalks += b.kind == CaveBridgeKind::Boardwalk ? 1 : 0;
        CHECK(boardwalks >= 1);
        for (const auto& f : d.floods) {
            CHECK(d.tunnels[f.tunnel].mine);
            CHECK(f.s1 - f.s0 >= 3.f && f.depth >= .35f && f.depth <= .5f && f.path.size() >= 3);
            const Vec3 m = f.path[f.path.size() / 2];
            // The floor lies below the water surface, wading depth.
            const float down = castCave(d, m + Vec3{0, .5f, 0}, {0, -1, 0});
            CHECK(down > .5f + .12f && down < .5f + .6f);
            CHECK(castCave(d, m + Vec3{0, .3f, 0}, {0, 1, 0}) > 1.f);
        }
        CHECK(!d.water.indices.empty());
        CHECK(validMesh(d.water, d.bounds) && validMesh(d.timber, d.bounds));
        passable(d, p.cutawayHeight);
        CaveLevel again;
        CHECK(generate(p, again));
        CHECK(again.contentHash == d.contentHash);
        // Without bridges there is no boardwalk and no extra timber.
        CaveLevelParams q = p;
        q.bridges = 0;
        CaveLevel nb;
        CHECK(generate(q, nb));
        CHECK(nb.bridges.empty() && !nb.floods.empty() && nb.timber.indices.size() < d.timber.indices.size());
    }
}

void invalid() {
    std::string error;
    CaveLevel d;
    auto rejects = [&](CaveLevelParams p) {
        error.clear();
        const bool ok = generateCaveLevel(p, d, &error);
        CHECK(!ok);
        CHECK(!error.empty());
    };
    CaveLevelParams p;
    p.chamberCount = 1; rejects(p);
    p = {}; p.chamberCount = 33; rejects(p);
    p = {}; p.minRadius = 2; rejects(p);
    p = {}; p.maxRadius = p.minRadius - 1; rejects(p);
    p = {}; p.spacing = 10; p.maxRadius = 9; rejects(p);
    p = {}; p.voxelSize = .1f; rejects(p);
    p = {}; p.cutawayHeight = 1; rejects(p);
    p = {}; p.wetness = 1.5f; rejects(p);
    p = {}; p.heightVariation = -1; rejects(p);
    p = {}; p.shellThickness = 5; rejects(p);
    p = {}; p.crystals = 2; rejects(p);
    p = {}; p.fog = -1; rejects(p);
    p = {}; p.mineShare = 1.5f; rejects(p);
    p = {}; p.timberSpacing = 1.f; rejects(p);
    p = {}; p.timberSpacing = 5.f; rejects(p);
    p = {}; p.carts = -.1f; rejects(p);
    p = {}; p.mineStorage = 2.f; rejects(p);
    p = {}; p.collapse = -1.f; rejects(p);
    p = {}; p.streamCount = 5; rejects(p);
    p = {}; p.streamCount = -1; rejects(p);
    p = {}; p.rugged = 2.f; rejects(p);
    p = {}; p.greatHalls = 5; rejects(p);
    p = {}; p.greatHalls = 1; p.greatRadius = 30.f; rejects(p);
    { // vast halls: as many as asked for, one with a big lake
        CaveLevelParams wide;
        wide.greatHalls = 2; wide.chamberCount = 6; wide.lakes = 1.f; wide.voxelSize = .5f; wide.rugged = 1.f;
        CaveLevel hall;
        CHECK(generateCaveLevel(wide, hall));
        int vast = 0;
        float lake = 0;
        for (const auto& c : hall.chambers) vast += c.radius >= wide.greatRadius * .85f - .01f;
        for (const auto& w : hall.puddles) if (w.lake) lake = std::max(lake, w.radius);
        CHECK(vast == 2 && lake > 6.f);
    }
    p = {}; p.lakes = 1.5f; rejects(p);
    p = {}; p.lakeSize = .2f; rejects(p);
    p = {}; p.lakeSize = 3.f; rejects(p);
    p = {}; p.flooded = -.1f; rejects(p);
    p = {}; p.bridges = 2.f; rejects(p);
}
}  // namespace

int main() {
    names();
    determinism();
    level();
    variants();
    features();
    atmosphereData();
    atmosphereEmitters();
    mines();
    water();
    invalid();
    std::printf("cave_level: %d checks, %d failures\n", fuhglgraphicstest::checks(), fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures() ? 1 : 0;
}
