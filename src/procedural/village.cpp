// PA-3f: grown village (see village.hpp).
//
// Order: base terrain (noise) -> square -> main roads wind outward (heading
// noise + slope preference), lanes branch off -> house candidates on both sides
// of every road and around the square, accepted oldest-first (square, then by
// distance along the roads) when they clear the roads, the square and the other
// houses -> leveling pads -> road / square / terrain meshes -> paddocks, trees,
// grass -> props and lights -> weathering and ivy on the old houses.
#include "fuhglgraphics/procedural/village.hpp"
#include "grown_detail.hpp"
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/period_props.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>
#include <fuhglgraphics/procedural/weathering.hpp>

namespace fuhglgraphics::procedural {
namespace {
using namespace grown;
using fuhgl::math::Mat4;
using fuhgl::math::cross;
using fuhgl::math::dot;
using fuhgl::math::length;

bool validParams(const VillageParams& p) {
    return static_cast<int>(p.era) >= 0 && static_cast<int>(p.era) <= 2 && p.houses >= 3 && p.houses <= 48 &&
           inRange(p.radius, 16, 90) && (p.terrainMargin == 0.f || inRange(p.terrainMargin, 6, 80)) &&
           inRange(p.hilliness, 0, 1) && inRange(p.wealth, 0, 1) && inRange(p.age, 0, 1) && inRange(p.trees, 0, 1) &&
           inRange(p.fences, 0, 1) && inRange(p.props, 0, 1) && inRange(p.season, 0, 1);
}

/// Oriented 2D box (x/z) for overlap and clearance tests.
struct Obb {
    float cx = 0, cz = 0, ux = 1, uz = 0, hx = 1, hz = 1; // center, local x axis (unit), half sizes
    void corners(float out[8]) const {
        const float vx = -uz, vz = ux; // local z axis
        const float s[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (int k = 0; k < 4; ++k) {
            out[2 * k] = cx + ux * hx * s[k][0] + vx * hz * s[k][1];
            out[2 * k + 1] = cz + uz * hx * s[k][0] + vz * hz * s[k][1];
        }
    }
    /// Signed distance of a point to the box (2D, negative inside).
    float distance(float x, float z) const {
        const float dx = x - cx, dz = z - cz;
        const float lx = std::fabs(dx * ux + dz * uz) - hx, lz = std::fabs(-dx * uz + dz * ux) - hz;
        const float ox = std::max(lx, 0.f), oz = std::max(lz, 0.f);
        return std::sqrt(ox * ox + oz * oz) + std::min(std::max(lx, lz), 0.f);
    }
};

bool overlap(const Obb& a, const Obb& b, float gap) {
    // separating axis test on the four box axes
    const Obb* box[2] = {&a, &b};
    float ca[8], cb[8];
    a.corners(ca);
    b.corners(cb);
    for (const Obb* o : box)
        for (int ax = 0; ax < 2; ++ax) {
            const float nx = ax == 0 ? o->ux : -o->uz, nz = ax == 0 ? o->uz : o->ux;
            float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
            for (int k = 0; k < 4; ++k) {
                const float pa = ca[2 * k] * nx + ca[2 * k + 1] * nz, pb = cb[2 * k] * nx + cb[2 * k + 1] * nz;
                a0 = std::min(a0, pa); a1 = std::max(a1, pa);
                b0 = std::min(b0, pb); b1 = std::max(b1, pb);
            }
            if (a1 + gap < b0 || b1 + gap < a0) return false;
        }
    return true;
}

float segDistance2D(float px, float pz, Vec3 a, Vec3 b, float& t) {
    const float abx = b.x - a.x, abz = b.z - a.z;
    t = clampf(((px - a.x) * abx + (pz - a.z) * abz) / std::max(1e-9f, abx * abx + abz * abz), 0, 1);
    const float dx = px - (a.x + abx * t), dz = pz - (a.z + abz * t);
    return std::sqrt(dx * dx + dz * dz);
}

/// Leveled area: inside the box the terrain sits at `height`, blending to the
/// natural terrain over `blend` meters.
struct Pad { Obb box; float height = 0, blend = 3; };

struct Terrain {
    const math::Noise* noise = nullptr;
    float hilliness = 0;
    std::vector<Pad> pads;
    const std::vector<VillageRoad>* roads = nullptr;
    std::vector<std::vector<float>> roadBase; // natural (smoothed) height along each road
    float squareR = 6, squareH = 0;

    float base(float x, float z) const {
        if (hilliness <= 0) return 0;
        const float big = noise->fbm2(x * .022f + 3.1f, z * .022f - 1.7f, 3);
        const float small = noise->perlin2(x * .07f - 9.f, z * .07f + 4.f);
        return hilliness * (4.2f * big + .6f * small);
    }
    /// Road influence: weight and road height at (x, z).
    float roadPull(float x, float z, float& h) const {
        float bestW = 0;
        h = 0;
        if (!roads) return 0;
        for (std::size_t r = 0; r < roads->size(); ++r) {
            const auto& path = (*roads)[r].path;
            const float half = (*roads)[r].width * .5f;
            for (std::size_t i = 0; i + 1 < path.size(); ++i) {
                float t;
                const float d = segDistance2D(x, z, path[i], path[i + 1], t);
                if (d > half + 2.5f) continue;
                const float w = 1.f - smooth01(half + .3f, half + 2.5f, d);
                if (w > bestW) {
                    bestW = w;
                    h = roadBase[r][i] + (roadBase[r][i + 1] - roadBase[r][i]) * t;
                }
            }
        }
        return bestW;
    }
    float height(float x, float z) const {
        float h = base(x, z);
        float rh;
        const float rw = roadPull(x, z, rh);
        if (rw > 0) h += (rh - h) * rw;
        const float ds = std::sqrt(x * x + z * z);
        h += (squareH - h) * (1.f - smooth01(squareR + .5f, squareR + 4.f, ds));
        for (const Pad& p : pads) {
            const float d = p.box.distance(x, z);
            if (d > p.blend) continue;
            h += (p.height - h) * (1.f - smooth01(0, p.blend, d));
        }
        return h;
    }
};

struct EraLook { Vec3 road, roadEdge, square, squareJoint; float mainWidth, laneWidth; };
EraLook lookFor(Era e) {
    switch (e) {
    case Era::Antique: return {{.6f, .57f, .51f}, {.5f, .46f, .38f}, {.68f, .65f, .58f}, {.44f, .42f, .38f}, 4.f, 2.8f};
    case Era::Modern: return {{.2f, .2f, .21f}, {.34f, .33f, .31f}, {.55f, .53f, .5f}, {.38f, .37f, .35f}, 5.f, 3.4f};
    case Era::Medieval: default: return {{.43f, .35f, .25f}, {.36f, .33f, .22f}, {.46f, .43f, .4f}, {.28f, .26f, .23f}, 3.4f, 2.4f};
    }
}

std::vector<int> propKinds(Era era, int role) {
    // role 0: square lights, 1: containers at doors / the square, 2: square furniture
    using MK = MedievalPropKind;
    using AK = AntiquePropKind;
    using OK = ModernPropKind;
    auto I = [](auto k) { return static_cast<int>(k); };
    if (era == Era::Antique) {
        if (role == 0) return {I(AK::TripodBrazier)};
        if (role == 1) return {I(AK::Amphora), I(AK::Pithos), I(AK::Basket), I(AK::Hydria), I(AK::Krater)};
        return {I(AK::Klismos), I(AK::TripodTable), I(AK::Cartibulum), I(AK::Ara)};
    }
    if (era == Era::Modern) {
        if (role == 0) return {I(OK::StreetLight)};
        if (role == 1) return {I(OK::WheelieBin), I(OK::OilDrum), I(OK::CardboardBox), I(OK::PlasticCrate)};
        return {I(OK::BarStool)};
    }
    if (role == 0) return {I(MK::Brazier)};
    if (role == 1) return {I(MK::Barrel), I(MK::Crate), I(MK::Sack), I(MK::Bucket), I(MK::Cauldron)};
    return {I(MK::Bench), I(MK::TrestleTable), I(MK::Grindstone)};
}

WeatherSurface facadeSurface(FacadeMaterial f) {
    switch (f) {
    case FacadeMaterial::Brick: case FacadeMaterial::Stone: case FacadeMaterial::Concrete: return WeatherSurface::Stone;
    case FacadeMaterial::Plaster: case FacadeMaterial::Adobe: return WeatherSurface::Plaster;
    case FacadeMaterial::Wood: return WeatherSurface::Wood;
    }
    return WeatherSurface::Generic;
}

/// Local footprint (x/z bounds) of a house mesh, without the slab overhangs.
void houseBounds(const HouseMesh& m, Vec3& lo, Vec3& hi) {
    lo = {1e9f, 1e9f, 1e9f};
    hi = {-1e9f, -1e9f, -1e9f};
    for (const MeshData* part : {&m.walls, &m.details, &m.roof, &m.doors, &m.glass})
        for (std::size_t i = 0; i < part->vertexCount(); ++i) {
            const Vec3 q = vpos(*part, i);
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
        }
}

MeshData transformed(const MeshData& src, const Mat4& m) {
    MeshData t = src;
    for (std::size_t i = 0; i < t.vertexCount(); ++i) {
        float* v = &t.vertices[i * MeshData::kFloatsPerVertex];
        const fuhgl::math::Vec4 p = m * fuhgl::math::Vec4{v[0], v[1], v[2], 1.f};
        const fuhgl::math::Vec4 n = m * fuhgl::math::Vec4{v[3], v[4], v[5], 0.f};
        v[0] = p.x; v[1] = p.y; v[2] = p.z;
        v[3] = n.x; v[4] = n.y; v[5] = n.z;
    }
    return t;
}

/// Base colors for untextured rendering: facade, roof (with tile rows from the
/// metric uvs), timber / frames, doors, glass.
void paintHouse(HouseMesh& m, const HouseGenerator::Params& params, Rng& rng) {
    Vec3 facade;
    switch (m.spec.facade) {
    case FacadeMaterial::Brick: facade = {.56f, .28f, .2f}; break;
    case FacadeMaterial::Stone: facade = {.6f, .58f, .53f}; break;
    case FacadeMaterial::Wood: facade = {.5f, .36f, .24f}; break;
    case FacadeMaterial::Adobe: facade = {.74f, .58f, .42f}; break;
    case FacadeMaterial::Concrete: facade = {.62f, .62f, .6f}; break;
    case FacadeMaterial::Plaster: default: {
        const Vec3 pastel[5] = {{.88f, .82f, .7f}, {.84f, .7f, .5f}, {.9f, .88f, .84f}, {.84f, .69f, .62f}, {.74f, .78f, .7f}};
        facade = pastel[rng.index(5)];
        break;
    }
    }
    Vec3 roof;
    switch (m.spec.roofMaterial) {
    case RoofMaterial::ClayTiles: roof = {.55f, .27f, .19f}; break;
    case RoofMaterial::Slate: roof = {.3f, .32f, .36f}; break;
    case RoofMaterial::WoodShingles: roof = {.44f, .33f, .23f}; break;
    case RoofMaterial::Thatch: roof = {.6f, .5f, .3f}; break;
    case RoofMaterial::Metal: roof = {.45f, .47f, .5f}; break;
    case RoofMaterial::Membrane: default: roof = {.3f, .3f, .3f}; break;
    }
    roof = roof * rng.range(.88f, 1.1f);
    facade = facade * rng.range(.92f, 1.06f);
    const fuhgl::math::Vec2 tile = roofTileMeters(m.spec.roofMaterial);
    auto tint = [](MeshData& mesh, auto&& colorOf) {
        for (std::size_t i = 0; i < mesh.vertexCount(); ++i) setCol(mesh, i, clamp3(mul(vcol(mesh, i), colorOf(i))));
    };
    tint(m.walls, [&](std::size_t) { return facade; });
    tint(m.roof, [&](std::size_t i) {
        const float vMeters = m.roof.vertices[i * MeshData::kFloatsPerVertex + 10] * tile.y;
        const float row = vMeters / .34f - std::floor(vMeters / .34f);
        return roof * (1.f - .16f * smooth01(.7f, .95f, row));
    });
    const Vec3 timber = params.facade == FacadeMaterial::Wood ? Vec3{.3f, .21f, .15f} : Vec3{.34f, .25f, .18f};
    tint(m.details, [&](std::size_t) { return timber; });
    tint(m.doors, [&](std::size_t) { return Vec3{.42f, .28f, .17f}; });
    tint(m.glass, [&](std::size_t) { return Vec3{.18f, .22f, .27f}; });
    tint(m.interior, [&](std::size_t) { return Vec3{.75f, .7f, .62f}; });
}

} // namespace

Mat4 villageHouseTransform(const VillageHouse& h) {
    return fuhgl::math::translate(h.position) * fuhgl::math::rotate(h.yaw, Vec3{0, 1, 0});
}

bool generateVillage(const VillageParams& p, Village& out, std::string* error) {
    if (!validParams(p)) return fail(error, "invalid village parameters");
    Village v;
    Rng rng(p.seed * 0x632BE5ABu + 77u);
    const math::Noise noise(p.seed * 2654435761u + 9u);
    const EraLook look = lookFor(p.era);
    Terrain T;
    T.noise = &noise;
    T.hilliness = p.hilliness;
    T.squareR = clampf(p.radius * .17f, 5.f, 9.f) * rng.range(.9f, 1.1f);
    T.squareH = T.base(0, 0);
    v.squareRadius = T.squareR;
    v.squareCenter = {0, T.squareH, 0};

    // ---- roads: main roads out of the square, lanes branching off
    const int mains = 3 + (rng.unit() < .5f ? 1 : 0) + (p.radius > 55 ? 1 : 0);
    const float a0 = rng.range(0, kTwoPi);
    const float reach = p.radius + (p.terrainMargin > 0 ? p.terrainMargin * .85f : 0.f);
    auto grow = [&](Vec3 start, float heading, float length, float width, int parent) {
        VillageRoad r;
        r.width = width;
        r.parent = parent;
        Vec3 q = start;
        r.path.push_back(q);
        const float step = 2.f;
        const float salt = rng.range(0, 100);
        for (float s = 0; s < length; s += step) {
            // wander + prefer the gentler slope (roads follow the terrain)
            float best = heading, bestCost = 1e9f;
            for (int k = -2; k <= 2; ++k) {
                const float h = heading + .12f * static_cast<float>(k);
                const Vec3 n{q.x + dm::sin(h) * step, 0, q.z + dm::cos(h) * step};
                const float cost = std::fabs(T.base(n.x, n.z) - T.base(q.x, q.z)) + .02f * std::fabs(static_cast<float>(k));
                if (cost < bestCost) { bestCost = cost; best = h; }
            }
            heading = best + .2f * noise.perlin2(s * .045f + salt, salt * .3f);
            q = {q.x + dm::sin(heading) * step, 0, q.z + dm::cos(heading) * step};
            if (p.terrainMargin > 0 && (std::fabs(q.x) > reach || std::fabs(q.z) > reach)) break;
            r.path.push_back(q);
        }
        if (r.path.size() >= 3) v.roads.push_back(std::move(r));
    };
    for (int i = 0; i < mains; ++i) {
        const float a = a0 + kTwoPi * static_cast<float>(i) / static_cast<float>(mains) + rng.range(-.35f, .35f);
        grow({dm::sin(a) * T.squareR * .7f, 0, dm::cos(a) * T.squareR * .7f}, a, reach * rng.range(1.f, 1.2f),
             look.mainWidth, -1);
    }
    const std::size_t mainCount = v.roads.size();
    for (std::size_t r = 0; r < mainCount; ++r) {
        if (rng.unit() > .75f) continue;
        const auto& path = v.roads[r].path;
        const std::size_t at = path.size() * static_cast<std::size_t>(rng.range(30, 55)) / 100;
        if (at + 1 >= path.size()) continue;
        const Vec3 d = path[at + 1] - path[at];
        const float side = rng.unit() < .5f ? -1.f : 1.f;
        const float h = std::atan2(d.x, d.z) + side * rng.range(1.2f, 1.9f);
        grow(path[at], h, p.radius * rng.range(.35f, .6f), look.laneWidth, static_cast<int>(r));
    }
    // natural height along the roads, smoothed (roads do not follow every bump)
    T.roads = &v.roads;
    for (const auto& r : v.roads) {
        std::vector<float> h(r.path.size());
        for (std::size_t i = 0; i < h.size(); ++i) h[i] = T.base(r.path[i].x, r.path[i].z);
        for (int pass = 0; pass < 3; ++pass) {
            std::vector<float> s = h;
            for (std::size_t i = 1; i + 1 < h.size(); ++i) s[i] = .25f * h[i - 1] + .5f * h[i] + .25f * h[i + 1];
            h.swap(s);
        }
        h[0] = T.squareH + (h[0] - T.squareH) * .2f;
        T.roadBase.push_back(std::move(h));
    }

    // ---- house candidates (square first, then along the roads by distance)
    struct Cand { float order; Vec3 at; float yaw; int road; unsigned seed; };
    std::vector<Cand> cands;
    unsigned seedN = p.seed * 7919u + 1u;
    const int ring = 5 + static_cast<int>(rng.index(3));
    for (int k = 0; k < ring; ++k) {
        const float a = kTwoPi * (static_cast<float>(k) + rng.range(-.2f, .2f)) / static_cast<float>(ring) + a0 + .4f;
        const Vec3 dir{dm::sin(a), 0, dm::cos(a)};
        cands.push_back({rng.range(0, 3), dir * (T.squareR + 1.f), std::atan2(-dir.x, -dir.z), -1, seedN++});
    }
    for (std::size_t r = 0; r < v.roads.size(); ++r) {
        const auto& road = v.roads[r];
        float along = 0;
        for (std::size_t i = 1; i + 1 < road.path.size(); ++i) {
            along += length(road.path[i] - road.path[i - 1]);
            if (i % 2) continue;
            const Vec3 d = safeNormalize(road.path[i + 1] - road.path[i - 1], {0, 0, 1});
            const Vec3 n{d.z, 0, -d.x};
            for (float side : {-1.f, 1.f}) {
                const Vec3 toRoad = n * -side;
                const float dist = along + (road.parent >= 0 ? 12.f : 0.f) + T.squareR;
                if (dist > p.radius * 1.05f) continue;
                cands.push_back({5 + dist + rng.range(0, 6), road.path[i] + n * side * (road.width * .5f + .9f),
                                 std::atan2(toRoad.x, toRoad.z), static_cast<int>(r), seedN++});
            }
        }
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.order < b.order; });

    std::vector<Obb> houseBoxes;
    auto clearOfRoads = [&](const Obb& box, float gap) {
        for (const auto& r : v.roads)
            for (std::size_t i = 0; i + 1 < r.path.size(); ++i) {
                // distance from the segment to the box: sample the segment
                for (int k = 0; k <= 4; ++k) {
                    const Vec3 q = r.path[i] + (r.path[i + 1] - r.path[i]) * (static_cast<float>(k) * .25f);
                    if (box.distance(q.x, q.z) < r.width * .5f + gap) return false;
                }
            }
        return true;
    };
    auto clearOfSquare = [&](const Obb& box) {
        float c[8];
        box.corners(c);
        for (int k = 0; k < 4; ++k)
            if (std::sqrt(c[2 * k] * c[2 * k] + c[2 * k + 1] * c[2 * k + 1]) < T.squareR + .4f) return false;
        return box.distance(0, 0) > T.squareR + .4f;
    };
    HouseGenerator gen;
    for (const Cand& c : cands) {
        if (static_cast<int>(v.houses.size()) >= p.houses) break;
        BuildingContext ctx;
        ctx.era = p.era;
        ctx.wealth = clampf(p.wealth + rng.range(-.2f, .2f), 0, 1);
        ctx.density = .2f;
        ctx.humidity = .55f;
        ctx.temperature = .45f;
        VillageHouse h;
        h.params = HouseGenerator::randomParams(HouseStyle::Village, 11.f, c.seed, ctx);
        h.params.interior = p.interiors;
        h.params.ivy = false; // grown by the overgrowth pass instead
        h.mesh = gen.generate(h.params);
        if (p.paintHouses) paintHouse(h.mesh, h.params, rng);
        Vec3 lo, hi;
        houseBounds(h.mesh, lo, hi);
        if (hi.x <= lo.x) continue;
        // push the house back from the road so its front (max z) keeps a small yard
        const Vec3 fwd{dm::sin(c.yaw), 0, dm::cos(c.yaw)};
        const Vec3 center = c.at - fwd * (hi.z + .6f);
        const Vec3 localC{(lo.x + hi.x) * .5f, 0, (lo.z + hi.z) * .5f};
        Obb ob;
        const Vec3 wc = center + rotYaw(localC, c.yaw);
        ob.cx = wc.x; ob.cz = wc.z;
        ob.ux = dm::cos(c.yaw); ob.uz = -dm::sin(c.yaw);
        ob.hx = (hi.x - lo.x) * .5f; ob.hz = (hi.z - lo.z) * .5f;
        if (std::sqrt(wc.x * wc.x + wc.z * wc.z) > p.radius) continue;
        if (!clearOfRoads(ob, .35f) || !clearOfSquare(ob)) continue;
        bool free = true;
        for (const Obb& o : houseBoxes) if (overlap(ob, o, .7f)) { free = false; break; }
        if (!free) continue;
        // base height: the highest natural terrain under the footprint (no buried walls)
        float corners[8], top = -1e9f;
        ob.corners(corners);
        for (int k = 0; k < 4; ++k) top = std::max(top, T.base(corners[2 * k], corners[2 * k + 1]));
        top = std::max(top, T.base(ob.cx, ob.cz));
        h.position = {center.x, top, center.z};
        h.yaw = c.yaw;
        h.road = c.road;
        houseBoxes.push_back(ob);
        Pad pad;
        pad.box = ob;
        pad.box.hx += .4f; pad.box.hz += .4f;
        pad.height = top - .02f;
        pad.blend = 3.5f;
        T.pads.push_back(pad);
        v.houses.push_back(std::move(h));
    }
    const std::size_t nh = v.houses.size();
    for (std::size_t i = 0; i < nh; ++i)
        v.houses[i].age = nh > 1 ? 1.f - static_cast<float>(i) / static_cast<float>(nh - 1) : 1.f;
    // road heights follow the final terrain
    for (auto& r : v.roads)
        for (auto& q : r.path) q.y = T.height(q.x, q.z);

    // ---- paddocks (fenced fields) on the outskirts
    std::vector<Obb> paddocks;
    {
        const int want = static_cast<int>(std::floor(p.fences * (2.f + p.radius / 14.f) + .5f));
        for (int k = 0, tries = 0; k < want && tries < want * 25; ++tries) {
            const float a = rng.range(0, kTwoPi), r = p.radius * rng.range(.65f, 1.05f);
            Obb ob;
            ob.cx = dm::sin(a) * r; ob.cz = dm::cos(a) * r;
            const float yaw = rng.range(0, kTwoPi);
            ob.ux = dm::cos(yaw); ob.uz = -dm::sin(yaw);
            ob.hx = rng.range(4.f, 8.f); ob.hz = rng.range(3.f, 6.f);
            if (!clearOfRoads(ob, 1.f) || !clearOfSquare(ob)) continue;
            bool free = true;
            for (const Obb& o : houseBoxes) if (overlap(ob, o, 1.5f)) free = false;
            for (const Obb& o : paddocks) if (overlap(ob, o, 2.f)) free = false;
            if (!free) continue;
            paddocks.push_back(ob);
            ++k;
            float c[8];
            ob.corners(c);
            const Vec3 wood = mix3(Vec3{.38f, .3f, .21f}, Vec3{.5f, .47f, .42f}, p.age * .6f); // silvering with age
            const int gateSide = static_cast<int>(rng.index(4));
            for (int e = 0; e < 4; ++e) {
                const Vec3 A{c[2 * e], 0, c[2 * e + 1]}, B{c[(2 * e + 2) % 8], 0, c[(2 * e + 3) % 8]};
                const float len = length(B - A);
                const int posts = std::max(2, static_cast<int>(len / 2.2f) + 1);
                const float yawE = std::atan2(B.x - A.x, B.z - A.z);
                Vec3 prev{};
                for (int s = 0; s < posts; ++s) {
                    Vec3 q = A + (B - A) * (static_cast<float>(s) / static_cast<float>(posts - 1));
                    q.y = T.height(q.x, q.z);
                    const float lean = rng.range(-.06f, .06f);
                    box(v.fences, q + Vec3{0, .5f, 0}, {.06f, .55f, .06f}, yawE, lean, rng.range(-.05f, .05f),
                        wood * rng.range(.85f, 1.1f));
                    const bool gate = e == gateSide && s == posts / 2;
                    if (s > 0 && !gate) {
                        for (float hgt : {.45f, .85f}) {
                            const Vec3 m = (prev + q) * .5f + Vec3{0, hgt, 0};
                            const float l = length(q - prev);
                            const float tilt = std::atan2(q.y - prev.y, l);
                            box(v.fences, m, {.035f, .045f, l * .5f}, yawE, -tilt, 0, wood * rng.range(.9f, 1.05f));
                        }
                    }
                    prev = q;
                }
            }
        }
    }

    // ---- terrain mesh (grid), roads, square
    const float half = p.terrainMargin > 0 ? p.radius + p.terrainMargin : 0.f;
    const Vec3 grassSummer{.3f, .42f, .15f}, grassAutumn{.48f, .42f, .2f};
    const Vec3 grass = mix3(grassSummer, grassAutumn, p.season * .7f);
    auto roadDistance = [&](float x, float z, float& width) {
        float best = 1e9f;
        width = 3;
        for (const auto& r : v.roads)
            for (std::size_t i = 0; i + 1 < r.path.size(); ++i) {
                float t;
                const float d = segDistance2D(x, z, r.path[i], r.path[i + 1], t);
                if (d - r.width * .5f < best) { best = d - r.width * .5f; width = r.width; }
            }
        return best; // distance from the road edge (negative on the road)
    };
    if (half > 0) {
        const float cell = 1.f;
        const int n = static_cast<int>(std::ceil(2 * half / cell));
        MeshOut o{&v.terrain};
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) {
                const float x = -half + static_cast<float>(i) * cell, z = -half + static_cast<float>(j) * cell;
                const float y = T.height(x, z);
                const float e = .5f;
                const Vec3 nrm = safeNormalize({T.height(x - e, z) - T.height(x + e, z), 2 * e, T.height(x, z - e) - T.height(x, z + e)});
                float w;
                const float rd = roadDistance(x, z, w);
                const float n1 = noise.fbm2(x * .15f, z * .15f, 3), n2 = noise.perlin2(x * .6f + 30, z * .6f);
                Vec3 col = grass * (.82f + .3f * smooth01(-.6f, .6f, n1)) * (.95f + .1f * n2);
                col = mix3(col, Vec3{.4f, .38f, .2f}, .3f * smooth01(.2f, .6f, n2)); // dry patches
                col = mix3(col, look.roadEdge * .9f, 1.f - smooth01(-.2f, 1.6f, rd));   // trampled verges
                const float ds = std::sqrt(x * x + z * z) - T.squareR;
                col = mix3(col, look.roadEdge, 1.f - smooth01(-.3f, 1.5f, ds));
                for (const Obb& b : houseBoxes) col = mix3(col, Vec3{.32f, .27f, .19f}, (1.f - smooth01(-.2f, .9f, b.distance(x, z))) * .7f);
                o.vertex({x, y, z}, nrm, clamp3(col));
            }
        const auto id = [&](int i, int j) { return static_cast<unsigned>(j * (n + 1) + i); };
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) o.quad(id(i, j), id(i, j + 1), id(i + 1, j + 1), id(i + 1, j));
    }
    // road ribbons: dirt with ruts (medieval), slabs (antique), asphalt with a crown (modern)
    for (const auto& r : v.roads) {
        MeshOut o{&v.roadSurface};
        const int across = 6;
        float along = 0;
        const auto base = static_cast<unsigned>(v.roadSurface.vertexCount());
        for (std::size_t i = 0; i < r.path.size(); ++i) {
            if (i) along += length(r.path[i] - r.path[i - 1]);
            const Vec3 d = safeNormalize(r.path[std::min(i + 1, r.path.size() - 1)] - r.path[i ? i - 1 : 0], {0, 0, 1});
            const Vec3 side = safeNormalize(Vec3{d.z, 0, -d.x}, {1, 0, 0});
            for (int k = 0; k <= across; ++k) {
                const float u = static_cast<float>(k) / across * 2.f - 1.f; // -1..1
                const float edge = std::fabs(u);
                const float wob = .18f * noise.perlin2(along * .3f + static_cast<float>(k), u * 3.f) * smooth01(.6f, 1.f, edge);
                Vec3 q = r.path[i] + side * ((u * .5f) * r.width + wob);
                q.y = T.height(q.x, q.z) + .035f - .02f * smooth01(.7f, 1.f, edge);
                Vec3 col = look.road;
                const float grain = noise.perlin2(q.x * 1.7f, q.z * 1.7f);
                switch (p.era) {
                case Era::Medieval: {
                    const float rut = std::exp(-std::pow((edge - .45f) / .09f, 2.f)); // wheel ruts
                    col = col * (1.f - .25f * rut) * (.9f + .2f * grain);
                    col = mix3(col, Vec3{.34f, .4f, .18f}, .45f * smooth01(.05f, .0f, edge) * smooth01(-.2f, .3f, grain)); // grass on the crown
                    break;
                }
                case Era::Antique: {
                    const float slab = hash01(static_cast<std::uint32_t>(std::floor(along / .9f)) * 73u + static_cast<std::uint32_t>(std::floor((u + 1.f) * 2.f)));
                    col = col * (.85f + .25f * slab);
                    break;
                }
                case Era::Modern:
                    col = col * (.92f + .12f * grain);
                    if (edge < .03f && std::fmod(along, 4.f) < 2.f && r.parent < 0) col = Vec3{.8f, .78f, .7f}; // center dashes
                    break;
                }
                col = mix3(col, look.roadEdge, smooth01(.75f, 1.f, edge));
                o.vertex(q, {0, 1, 0}, clamp3(col), u, along);
            }
        }
        for (std::size_t i = 0; i + 1 < r.path.size(); ++i)
            for (int k = 0; k < across; ++k) {
                const unsigned a = base + static_cast<unsigned>(i * (across + 1) + static_cast<std::size_t>(k));
                const unsigned b = a + static_cast<unsigned>(across + 1);
                o.quad(a, b, b + 1, a + 1);
            }
    }
    // smooth the road normals: recompute from the triangles
    {
        MeshData& m = v.roadSurface;
        std::vector<Vec3> nrm(m.vertexCount(), Vec3{0, 0, 0});
        for (std::size_t t = 0; t < m.indices.size(); t += 3) {
            const Vec3 a = vpos(m, m.indices[t]), b = vpos(m, m.indices[t + 1]), c = vpos(m, m.indices[t + 2]);
            const Vec3 n = cross(b - a, c - a);
            for (int k = 0; k < 3; ++k) nrm[m.indices[t + static_cast<std::size_t>(k)]] = nrm[m.indices[t + static_cast<std::size_t>(k)]] + n;
        }
        for (std::size_t i = 0; i < m.vertexCount(); ++i) {
            Vec3 n = safeNormalize(nrm[i]);
            if (n.y < 0) n = n * -1.f;
            float* q = &m.vertices[i * MeshData::kFloatsPerVertex + 3];
            q[0] = n.x; q[1] = n.y; q[2] = n.z;
        }
        // CCW from above
        for (std::size_t t = 0; t < m.indices.size(); t += 3) {
            const Vec3 a = vpos(m, m.indices[t]), b = vpos(m, m.indices[t + 1]), c = vpos(m, m.indices[t + 2]);
            if (cross(b - a, c - a).y < 0) std::swap(m.indices[t + 1], m.indices[t + 2]);
        }
    }
    // the square: rings of setts / slabs around the well
    {
        MeshOut o{&v.square};
        const int rings = 14, segs = 64;
        const unsigned c0 = o.vertex({0, T.squareH + .05f, 0}, {0, 1, 0}, look.square);
        for (int rI = 1; rI <= rings; ++rI)
            for (int s = 0; s < segs; ++s) {
                const float a = kTwoPi * static_cast<float>(s) / segs;
                const float rr = T.squareR * static_cast<float>(rI) / rings * (1.f + .04f * noise.perlin2(dm::cos(a) * 2.f, dm::sin(a) * 2.f) * static_cast<float>(rI == rings));
                const float x = dm::sin(a) * rr, z = dm::cos(a) * rr;
                const float cellA = std::floor(a / kTwoPi * static_cast<float>(segs / 2) * (static_cast<float>(rI) / rings + .3f));
                const float stone = hash01(static_cast<std::uint32_t>(rI) * 977u + static_cast<std::uint32_t>(cellA) * 131u);
                Vec3 col = look.square * (.8f + .35f * stone);
                const float joint = std::fabs(std::fmod(rr * 2.2f, 1.f) - .5f);
                col = mix3(col, look.squareJoint, smooth01(.4f, .5f, joint) * .6f);
                col = mix3(col, look.roadEdge, smooth01(.85f, 1.f, static_cast<float>(rI) / rings) * .5f);
                o.vertex({x, T.height(x, z) + .05f - .03f * static_cast<float>(rI == rings), z}, {0, 1, 0}, clamp3(col));
            }
        for (int s = 0; s < segs; ++s) o.tri(c0, c0 + 1 + static_cast<unsigned>(s), c0 + 1 + static_cast<unsigned>((s + 1) % segs));
        for (int rI = 1; rI < rings; ++rI)
            for (int s = 0; s < segs; ++s) {
                const unsigned a = c0 + 1 + static_cast<unsigned>((rI - 1) * segs + s), b = c0 + 1 + static_cast<unsigned>((rI - 1) * segs + (s + 1) % segs);
                o.quad(a, a + segs, b + segs, b);
            }
        for (std::size_t t = 0; t < v.square.indices.size(); t += 3) {
            const Vec3 a = vpos(v.square, v.square.indices[t]), b = vpos(v.square, v.square.indices[t + 1]), c = vpos(v.square, v.square.indices[t + 2]);
            if (cross(b - a, c - a).y < 0) std::swap(v.square.indices[t + 1], v.square.indices[t + 2]);
        }
    }
    // the well: a ring of stones, two posts, a crossbeam, a small gable roof
    {
        const Vec3 c{0, T.squareH + .04f, 0};
        const Vec3 stone = look.square * .9f;
        const int blocks = 14;
        for (int layer = 0; layer < 3; ++layer)
            for (int k = 0; k < blocks; ++k) {
                const float a = kTwoPi * (static_cast<float>(k) + .5f * static_cast<float>(layer & 1)) / blocks;
                box(v.well, c + Vec3{dm::sin(a) * .78f, .14f + .27f * static_cast<float>(layer), dm::cos(a) * .78f},
                    {.19f, .13f, .14f}, a, 0, 0, stone * rng.range(.8f, 1.1f));
            }
        // dark water inside
        box(v.well, c + Vec3{0, .5f, 0}, {.62f, .02f, .62f}, 0, 0, 0, {.05f, .07f, .08f});
        const Vec3 wood{.36f, .27f, .18f};
        for (float s : {-1.f, 1.f}) box(v.well, c + Vec3{s * .82f, 1.15f, 0}, {.07f, 1.1f, .07f}, 0, 0, 0, wood);
        box(v.well, c + Vec3{0, 1.75f, 0}, {.9f, .05f, .05f}, 0, 0, 0, wood * .9f);
        for (float s : {-1.f, 1.f})
            box(v.well, c + Vec3{0, 2.12f, s * .42f}, {1.05f, .035f, .52f}, 0, s * .62f, 0, Vec3{.4f, .26f, .18f});
        box(v.well, c + Vec3{.2f, 1.25f, 0}, {.11f, .12f, .11f}, 0, 0, 0, wood * 1.1f); // bucket
    }
    v.sockets.push_back({"square", v.squareCenter, {0, 0, 1}});
    v.sockets.push_back({"well", v.squareCenter + Vec3{0, .9f, 0}, {0, 0, 1}});

    // ---- props: lights and furniture on the square, containers at the doors
    unsigned propSeed = p.seed * 104729u + 3u;
    auto place = [&](int role, Vec3 at, float yaw) {
        const auto kinds = propKinds(p.era, role);
        DungeonPropPlacement pl = placementOf(p.era, kinds[rng.index(kinds.size())], propSeed++);
        PropAsset asset;
        if (!generatePlacedProp(pl, asset, 1)) return;
        pl.position = {at.x, T.height(at.x, at.z) - .01f, at.z};
        pl.yaw = yaw;
        pl.room = 0;
        Vec3 blo{1e9f, asset.bounds.minimum.y + pl.position.y, 1e9f}, bhi{-1e9f, asset.bounds.maximum.y + pl.position.y, -1e9f};
        for (float bx : {asset.bounds.minimum.x, asset.bounds.maximum.x})
            for (float bz : {asset.bounds.minimum.z, asset.bounds.maximum.z}) {
                const Vec3 w = rotYaw({bx, 0, bz}, yaw) + pl.position;
                blo.x = std::min(blo.x, w.x); bhi.x = std::max(bhi.x, w.x);
                blo.z = std::min(blo.z, w.z); bhi.z = std::max(bhi.z, w.z);
            }
        pl.footprint = {blo, bhi};
        for (const auto& h : asset.lights) {
            DungeonLevelLight l;
            l.position = rotYaw(h.position, yaw) + pl.position;
            l.color = h.color; l.intensity = h.intensity; l.radius = h.radius * 1.5f; l.flicker = h.flicker;
            v.lights.push_back(l);
        }
        v.props.push_back(pl);
    };
    if (p.props > 0) {
        const int lights = 2 + static_cast<int>(rng.index(2));
        for (int k = 0; k < lights; ++k) {
            const float a = a0 + kTwoPi * (static_cast<float>(k) + .5f) / static_cast<float>(lights);
            place(0, Vec3{dm::sin(a), 0, dm::cos(a)} * (T.squareR * .62f), a);
        }
        const int furniture = static_cast<int>(std::floor(p.props * 3.f + .5f));
        for (int k = 0; k < furniture; ++k) {
            const float a = rng.range(0, kTwoPi);
            place(2, Vec3{dm::sin(a), 0, dm::cos(a)} * (T.squareR * rng.range(.35f, .5f)), a + kPi * .5f);
        }
        for (std::size_t i = 0; i < v.houses.size(); ++i) {
            const VillageHouse& h = v.houses[i];
            const float halfW = h.params.width * .5f, halfD = h.params.depth * .5f;
            const Vec3 door = h.position + rotYaw({0, 0, halfD + .4f}, h.yaw);
            v.sockets.push_back({"house/" + std::to_string(i) + "/door", door, rotYaw({0, 0, 1}, h.yaw)});
            if (rng.unit() > p.props * .8f) continue;
            const int n = 1 + static_cast<int>(rng.unit() < .5f);
            for (int k = 0; k < n; ++k) {
                const float sx = (rng.unit() < .5f ? -1.f : 1.f) * std::min(halfW - .4f, rng.range(1.f, 1.8f));
                place(1, h.position + rotYaw({sx, 0, halfD + .45f + .3f * static_cast<float>(k)}, h.yaw), h.yaw + rng.range(-.5f, .5f));
            }
        }
    }
    for (std::size_t r = 0; r < v.roads.size(); ++r)
        v.sockets.push_back({"road/" + std::to_string(r) + "/end", v.roads[r].path.back(),
                             safeNormalize(v.roads[r].path.back() - v.roads[r].path[v.roads[r].path.size() - 2], {0, 0, 1})});

    // ---- trees: outskirts and between the gardens
    auto freeSpot = [&](float x, float z, float gap) {
        if (std::sqrt(x * x + z * z) < T.squareR + gap) return false;
        float w;
        if (roadDistance(x, z, w) < gap) return false;
        for (const Obb& b : houseBoxes) if (b.distance(x, z) < gap) return false;
        for (const Obb& b : paddocks) if (b.distance(x, z) < gap * .5f) return false;
        for (const auto& pr : v.props) {
            const float dx = pr.position.x - x, dz = pr.position.z - z;
            if (dx * dx + dz * dz < gap * gap) return false;
        }
        return true;
    };
    {
        const int want = std::min(36, static_cast<int>(std::floor(p.trees * (6.f + static_cast<float>(nh) * 1.1f + p.terrainMargin * .3f) + .5f)));
        VegetationGenerator veg;
        const float outer = half > 0 ? half - 3.f : p.radius * 1.1f;
        std::vector<Vec3> placed;
        for (int k = 0, tries = 0; k < want && tries < want * 40; ++tries) {
            const float a = rng.range(0, kTwoPi), r = std::sqrt(rng.range(.12f, 1.f)) * outer;
            const float x = dm::sin(a) * r, z = dm::cos(a) * r;
            if (std::fabs(x) > outer || std::fabs(z) > outer || !freeSpot(x, z, 3.f)) continue;
            bool near = false;
            for (const Vec3& q : placed) if ((q.x - x) * (q.x - x) + (q.z - z) * (q.z - z) < 25.f) near = true;
            if (near) continue;
            EcoEnvironment eco;
            eco.temperature = .55f; eco.humidity = .6f; eco.season = p.season;
            eco.seed = p.seed * 31u + static_cast<unsigned>(k) * 7u + 1u;
            const VegetationMesh tree = veg.generate(VegetationGenerator::randomParams(eco, eco.seed, PlantHabit::Tree));
            float top = 0;
            for (std::size_t i = 0; i < tree.branches.vertexCount(); ++i) top = std::max(top, vpos(tree.branches, i).y);
            for (std::size_t i = 0; i < tree.leaves.vertexCount(); ++i) top = std::max(top, vpos(tree.leaves, i).y);
            if (top <= 0) continue;
            const float s = rng.range(6.f, 11.f) / top;
            const Mat4 m = fuhgl::math::translate(Vec3{x, T.height(x, z) - .05f, z}) *
                           fuhgl::math::rotate(rng.range(0, kTwoPi), Vec3{0, 1, 0}) * fuhgl::math::scale(Vec3{s, s, s});
            append(v.treeBark, transformed(tree.branches, m));
            MeshData leaves = transformed(tree.leaves, m);
            for (std::size_t i = 0; i < leaves.vertexCount(); ++i) {
                float* q = &leaves.vertices[i * MeshData::kFloatsPerVertex + 3];
                const Vec3 n = safeNormalize({q[0], q[1], q[2]});
                q[0] = n.x; q[1] = n.y; q[2] = n.z;
            }
            append(v.treeLeaves, leaves);
            placed.push_back({x, 0, z});
            ++k;
        }
        for (std::size_t i = 0; i < v.treeBark.vertexCount(); ++i) {
            float* q = &v.treeBark.vertices[i * MeshData::kFloatsPerVertex + 3];
            const Vec3 n = safeNormalize({q[0], q[1], q[2]});
            q[0] = n.x; q[1] = n.y; q[2] = n.z;
        }
    }
    // ---- grass tufts on the meadow (not on roads, the square or under houses)
    if (half > 0) {
        const int want = std::min(6000, static_cast<int>(half * half * .5f));
        for (int k = 0; k < want; ++k) {
            const float x = rng.range(-half, half), z = rng.range(-half, half);
            if (!freeSpot(x, z, .6f)) continue;
            const float n = noise.fbm2(x * .08f, z * .08f, 2);
            if (n < -.15f && rng.unit() < .7f) continue; // clumped
            tuft(v.ground, rng, {x, T.height(x, z) - .01f, z}, rng.range(.18f, .45f), grass * 1.1f);
        }
    }

    // ---- age: weathering and ivy on the old houses
    {
        std::vector<MeshData> walls;
        std::vector<Vec3> seeds;
        for (std::size_t i = 0; i < v.houses.size(); ++i) {
            VillageHouse& h = v.houses[i];
            const float age = h.age * p.age;
            const Mat4 toWorld = villageHouseTransform(h);
            if (age > .05f) {
                WeatheringParams wp;
                wp.seed = p.seed * 13u + static_cast<unsigned>(i);
                wp.age = age;
                wp.groundY = h.position.y;
                wp.refine = .35f;
                wp.moss = .5f + .3f * age;
                weatherMesh(h.mesh.walls, wp, facadeSurface(h.params.facade), toWorld);
                weatherMesh(h.mesh.details, wp, WeatherSurface::Wood, toWorld);
                wp.refine = 0;
                weatherMesh(h.mesh.roof, wp, WeatherSurface::Generic, toWorld);
            }
            if (age > .45f) {
                walls.push_back(transformed(h.mesh.walls, toWorld));
                Vec3 lo, hi;
                houseBounds(h.mesh, lo, hi);
                const int n = 2 + static_cast<int>(age * 4.f);
                for (int k = 0; k < n; ++k) {
                    // seeds along the side and back walls (the front stays clear of the door)
                    const int side = static_cast<int>(rng.index(3));
                    const float hw = h.params.width * .5f, hd = h.params.depth * .5f;
                    const Vec3 local = side == 0 ? Vec3{-hw - .05f, .05f, rng.range(-hd, hd) * .8f}
                                     : side == 1 ? Vec3{hw + .05f, .05f, rng.range(-hd, hd) * .8f}
                                                 : Vec3{rng.range(-hw, hw) * .8f, .05f, -hd - .05f};
                    seeds.push_back(rotYaw(local, h.yaw) + h.position);
                }
            }
        }
        if (!walls.empty()) {
            std::vector<const MeshData*> hosts;
            for (const auto& w : walls) hosts.push_back(&w);
            OvergrowthParams op;
            op.seed = p.seed * 5u + 3u;
            op.ivyStrands = static_cast<int>(seeds.size());
            op.ivySeeds = seeds;
            op.ivyLength = 3.5f + 3.f * p.age;
            op.rootStrands = 0;
            op.hangingVines = 0;
            op.season = p.season;
            op.stepLength = .08f;
            growOvergrowth(hosts, op, v.ivy);
        }
    }

    // ---- bounds and hash
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    auto grow3 = [&](const MeshData& m, const Mat4* t) {
        for (std::size_t i = 0; i < m.vertexCount(); ++i) {
            Vec3 q = vpos(m, i);
            if (t) {
                const fuhgl::math::Vec4 w = *t * fuhgl::math::Vec4{q.x, q.y, q.z, 1.f};
                q = {w.x, w.y, w.z};
            }
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
        }
    };
    for (const MeshData* m : {&v.terrain, &v.roadSurface, &v.square, &v.well, &v.fences, &v.ground, &v.treeBark,
                              &v.treeLeaves, &v.ivy.stems, &v.ivy.leaves})
        grow3(*m, nullptr);
    std::uint64_t h = kFnvBasis;
    h = fnvU(h, kVillageGeneratorVersion);
    for (const auto& house : v.houses) {
        const Mat4 t = villageHouseTransform(house);
        for (const MeshData* m : {&house.mesh.walls, &house.mesh.roof, &house.mesh.details}) {
            grow3(*m, &t);
            h = fnvMesh(h, *m);
        }
        h = fnvF(fnvF(fnvF(h, house.position.x), house.position.z), house.yaw);
    }
    v.bounds = {lo, hi};
    for (const MeshData* m : {&v.terrain, &v.roadSurface, &v.square, &v.well, &v.fences, &v.ground, &v.treeBark,
                              &v.treeLeaves, &v.ivy.stems, &v.ivy.leaves})
        h = fnvMesh(h, *m);
    for (const auto& pr : v.props) h = fnvF(fnvF(fnvU(h, static_cast<std::uint32_t>(pr.kind)), pr.position.x), pr.position.z);
    v.contentHash = h;
    out = std::move(v);
    return true;
}

} // namespace fuhglgraphics::procedural
